#!/usr/bin/env python3
"""Dependency-free integration tests for the nbase-cli binary."""

from __future__ import annotations

import http.client
import json
import os
from pathlib import Path
import re
import signal
import subprocess
import sys
import tempfile
import threading
import unittest


def find_cli_binary() -> str:
    env_bin = os.environ.get("NBASE_CLI_BIN")
    if env_bin:
        return env_bin
    repo_root = Path(__file__).resolve().parent.parent
    candidates = [
        Path("/tmp/nbase-auto/nbase-cli"),
        Path("/tmp/nbase-release/nbase-cli"),
        repo_root / "build" / "nbase-cli",
    ]
    for cand in candidates:
        if cand.is_file() and os.access(cand, os.X_OK):
            return str(cand)
    raise RuntimeError(
        "nbase-cli binary not found; set NBASE_CLI_BIN or build nbase_cli first"
    )


class NBaseCliTests(unittest.TestCase):
    cli_bin: str = ""

    @classmethod
    def setUpClass(cls) -> None:
        cls.cli_bin = find_cli_binary()

    def run_cli(
        self,
        *args: str,
        stdin_text: str | None = None,
        expect_ok: bool = True,
    ) -> subprocess.CompletedProcess[str]:
        proc = subprocess.run(
            [self.cli_bin, *args],
            input=stdin_text,
            text=True,
            capture_output=True,
            check=False,
        )
        if expect_ok and proc.returncode != 0:
            self.fail(
                f"nbase-cli {' '.join(args)} failed (rc={proc.returncode})\n"
                f"stdout:\n{proc.stdout}\nstderr:\n{proc.stderr}"
            )
        return proc

    def run_json(self, *args: str, stdin_text: str | None = None) -> dict:
        proc = self.run_cli(*args, stdin_text=stdin_text, expect_ok=True)
        try:
            return json.loads(proc.stdout)
        except json.JSONDecodeError as exc:
            self.fail(f"Expected JSON output from {args}, got:\n{proc.stdout}\n({exc})")

    def test_version_and_usage_errors(self) -> None:
        res = self.run_cli("version")
        self.assertIn("nbase-cli ", res.stdout)
        self.assertIn("simd:", res.stdout)

        bad_invocations = [
            (),
            ("unknown-command",),
            ("init",),
            ("init", "/tmp/unused", "--dim", "0"),
            ("init", "/tmp/unused", "--dim"),
            ("init", "/tmp/unused", "--metric"),
            ("init", "/tmp/unused", "--metric", "bogus"),
            ("init", "/tmp/unused"),
            ("info",),
            ("count",),
            ("list",),
            ("search",),
            ("search-meta",),
            ("find-similar",),
            ("relationships",),
            ("communities",),
            ("import",),
            ("export",),
            ("distance", "cosine", "1,0"),
        ]
        for argv in bad_invocations:
            proc = self.run_cli(*argv, expect_ok=False)
            self.assertEqual(proc.returncode, 1, msg=f"args={argv}")
            self.assertTrue(proc.stderr.strip(), msg=f"empty stderr for {argv}")

        with tempfile.TemporaryDirectory(prefix="nbase-cli-init-") as tmp:
            nohnsw_dir = str(Path(tmp) / "nohnsw")
            self.run_cli("init", nohnsw_dir, "--dim", "4", "--metric", "cosine", "--no-hnsw")
            info = self.run_json("info", nohnsw_dir)
            self.assertEqual(info["dim"], 4)
            self.assertEqual(info["metric"], "cosine")
            self.assertFalse(info["hnsw_enabled"])
            self.assertEqual(self.run_json("communities", nohnsw_dir)["community_count"], 0)
            self.assertEqual(self.run_json("relationships", nohnsw_dir)["count"], 0)

    def test_crud_meta_text_and_search_lifecycle(self) -> None:
        with tempfile.TemporaryDirectory(prefix="nbase-cli-crud-") as tmp:
            db_dir = str(Path(tmp) / "db")

            self.run_cli("init", db_dir, "--dim", "3", "--metric", "euclidean")
            info = self.run_json("info", db_dir)
            self.assertEqual(info["dim"], 3)
            self.assertEqual(info["metric"], "euclidean")
            self.assertEqual(info["active_vectors"], 0)

            # Single add, upsert, get, delete
            self.run_cli("add", db_dir, "1", "1,0,0")
            self.run_cli("upsert", db_dir, "1", "1,0,0")
            self.run_cli("add", db_dir, "2", "0,1,0")
            self.run_cli("add", db_dir, "3", "0,0,1")

            rec = self.run_cli("get", db_dir, "1").stdout.strip()
            self.assertEqual(rec, "1,0,0")

            # Invalid add duplicate fails with exit 1
            dup = self.run_cli("add", db_dir, "1", "1,0,0", expect_ok=False)
            self.assertEqual(dup.returncode, 1)

            # Metadata single + merge + batch + delete
            self.run_cli("set-meta", db_dir, "1", '{"category":"books","score":10}')
            self.run_cli("set-meta", db_dir, "1", '{"verified":true}', "--update")
            meta1 = self.run_json("get-meta", db_dir, "1")
            self.assertEqual(
                meta1,
                {"category": "books", "score": 10, "verified": True},
            )

            self.run_cli(
                "set-meta-batch",
                db_dir,
                "-",
                "--update",
                stdin_text='{"id":2,"metadata":{"category":"music","score":20}}\n'
                '{"id":3,"metadata":{"category":"books","score":5}}\n',
            )
            mbatch = self.run_json("get-meta-batch", db_dir, "1,2,99")
            self.assertEqual(len(mbatch), 3)
            self.assertTrue(mbatch[0]["found"])
            self.assertFalse(mbatch[2]["found"])

            # Text single + batch
            self.run_cli("set-text", db_dir, "1", "vector database guide")
            self.run_cli(
                "set-text-batch",
                db_dir,
                "-",
                stdin_text='{"id":2,"text":"audio retrieval handbook"}\n'
                '{"id":3,"text":"graph database notes"}\n',
            )
            txt1 = self.run_cli("get-text", db_dir, "1").stdout.strip()
            self.assertEqual(txt1, "vector database guide")

            tbatch = self.run_json("get-text-batch", db_dir, "1,3,99")
            self.assertTrue(tbatch[0]["found"])
            self.assertEqual(tbatch[1]["text"], "graph database notes")
            self.assertFalse(tbatch[2]["found"])

            # Exists, list, get-batch, count
            ex = self.run_json("exists", db_dir, "1,2,999")
            self.assertEqual(ex["existingCount"], 2)

            listed = self.run_json(
                "list",
                db_dir,
                "--offset",
                "1",
                "--limit",
                "2",
                "--include-vectors",
                "--include-meta",
                "--include-text",
            )
            self.assertEqual(listed["total"], 3)
            self.assertEqual(listed["count"], 2)
            self.assertIn("vector", listed["results"][0])
            self.assertIn("metadata", listed["results"][0])
            listed_empty = self.run_json("list", db_dir, "--offset", "99", "--limit", "5")
            self.assertEqual(listed_empty["count"], 0)
            self.assertEqual(listed_empty["ids"], [])
            self.assertNotIn("results", listed_empty)
            listed_empty_inc = self.run_json(
                "list", db_dir, "--offset", "99", "--limit", "5", "--include-meta"
            )
            self.assertEqual(listed_empty_inc["results"], [])

            gb = self.run_json(
                "get-batch", db_dir, "1,99", "--no-vectors", "--include-meta", "--include-text"
            )
            self.assertTrue(gb["results"][0]["found"])
            self.assertFalse(gb["results"][1]["found"])
            self.assertNotIn("vector", gb["results"][0])
            self.assertEqual(gb["results"][0]["text"], "vector database guide")

            cnt_all = self.run_json("count", db_dir)
            self.assertEqual(cnt_all["count"], 3)
            cnt_books = self.run_json("count", db_dir, "--filter", '{"category":"books"}')
            self.assertEqual(cnt_books["count"], 2)

            # Search: vector, batch, metadata, text, hybrid, find-similar, graph, distance, rerank
            svec = self.run_json(
                "search",
                db_dir,
                "1,0,0",
                "--k",
                "2",
                "--filter",
                '{"category":"books"}',
                "--include-meta",
                "--include-text",
            )
            self.assertEqual(svec["count"], 2)
            self.assertEqual(svec["results"][0]["id"], 1)
            self.assertEqual(svec["results"][0]["metadata"]["category"], "books")

            # Plain-text search, --max-distance (hit & zero-hit), --ef, and --metric override
            svec_plain = self.run_cli(
                "search", db_dir, "1,0,0", "--k", "1", "--ef", "32", "--exact"
            ).stdout.strip().splitlines()
            self.assertEqual(len(svec_plain), 1)
            self.assertEqual(svec_plain[0].split()[0], "1")

            svec_rad_hit = self.run_json(
                "search", db_dir, "1,0,0", "--max-distance", "0.5", "--metric", "cosine", "--json"
            )
            self.assertEqual(svec_rad_hit["count"], 1)
            self.assertEqual(svec_rad_hit["results"][0]["id"], 1)

            svec_rad_empty = self.run_json(
                "search", db_dir, "1,0,0", "--max-distance", "-0.1", "--json"
            )
            self.assertEqual(svec_rad_empty["count"], 0)
            self.assertEqual(svec_rad_empty["results"], [])

            sb = self.run_json(
                "search-batch",
                db_dir,
                "-",
                "--k",
                "1",
                "--threads",
                "2",
                stdin_text='{"query":[1,0,0]}\n{"query":[0,1,0]}\n',
            )
            self.assertEqual(sb["results"][0][0]["id"], 1)
            self.assertEqual(sb["results"][1][0]["id"], 2)

            sb_rad = self.run_json(
                "search-batch",
                db_dir,
                "-",
                "--k",
                "2",
                "--max-distance",
                "0.5",
                "--include-vectors",
                "--include-meta",
                "--include-text",
                stdin_text='{"query":[1,0,0]}\n',
            )
            self.assertEqual(len(sb_rad["results"][0]), 1)
            self.assertEqual(sb_rad["results"][0][0]["id"], 1)
            self.assertIn("vector", sb_rad["results"][0][0])
            self.assertIn("text", sb_rad["results"][0][0])

            sb_empty = self.run_json("search-batch", db_dir, "-", stdin_text="\n  \n")
            self.assertEqual(sb_empty, {"queryCount": 0, "results": []})

            smeta = self.run_json(
                "search-meta",
                db_dir,
                "--filter",
                '[{"key":"score","op":"gte","value":10}]',
                "--offset",
                "1",
                "--limit",
                "1",
                "--include-vectors",
                "--include-meta",
                "--include-text",
            )
            self.assertEqual(smeta["total"], 2)
            self.assertEqual(smeta["count"], 1)
            self.assertIn("vector", smeta["results"][0])
            self.assertIn("text", smeta["results"][0])

            smeta_tail = self.run_json("search-meta", db_dir, "--offset", "50", "--limit", "5")
            self.assertEqual(smeta_tail["results"], [])
            self.assertEqual(
                self.run_cli("search-meta", db_dir, "--limit", "0", expect_ok=False).returncode,
                1,
            )

            stext = self.run_json(
                "search-text", db_dir, "database", "--k", "3", "--include-text"
            )
            self.assertGreaterEqual(stext["count"], 2)

            stext_b = self.run_json(
                "search-text-batch",
                db_dir,
                "-",
                "--k",
                "1",
                "--threads",
                "2",
                stdin_text='{"query":"audio"}\n{"query":"graph"}\n',
            )
            self.assertEqual(stext_b["results"][0][0]["id"], 2)
            self.assertEqual(stext_b["results"][1][0]["id"], 3)
            stext_b_empty = self.run_json("search-text-batch", db_dir, "-", stdin_text="   \n")
            self.assertEqual(stext_b_empty, {"queryCount": 0, "results": []})

            shybrid = self.run_json(
                "search-hybrid",
                db_dir,
                "1,0,0",
                "database",
                "--k",
                "2",
                "--alpha",
                "0.6",
                "--rrf-k",
                "60",
                "--include-text",
            )
            self.assertEqual(shybrid["count"], 2)

            shybrid_text_only = self.run_json(
                "search-hybrid", db_dir, "-", "audio", "--k", "1", "--json"
            )
            self.assertEqual(shybrid_text_only["results"][0]["id"], 2)
            shybrid_plain = self.run_cli(
                "search-hybrid", db_dir, "1,0,0", "database", "--k", "1"
            ).stdout.strip().splitlines()
            self.assertEqual(len(shybrid_plain), 1)
            self.assertEqual(shybrid_plain[0].split()[0], "1")
            self.assertEqual(shybrid["results"][0]["id"], 1)

            shybrid_b = self.run_json(
                "search-hybrid-batch",
                db_dir,
                "-",
                "--k",
                "1",
                stdin_text='{"query":[0,1,0],"text":"audio"}\n',
            )
            self.assertEqual(shybrid_b["results"][0][0]["id"], 2)

            shybrid_b_mixed = self.run_json(
                "search-hybrid-batch",
                db_dir,
                "-",
                "--k",
                "1",
                "--include-meta",
                "--include-text",
                stdin_text='{"query":[1,0,0],"text":"vector"}\n{"text":"audio"}\n',
            )
            self.assertEqual(shybrid_b_mixed["results"][0][0]["id"], 1)
            self.assertEqual(shybrid_b_mixed["results"][1][0]["id"], 2)
            self.assertIn("metadata", shybrid_b_mixed["results"][0][0])
            self.assertIn("text", shybrid_b_mixed["results"][1][0])

            shybrid_b_empty = self.run_json("search-hybrid-batch", db_dir, "-", stdin_text="\n")
            self.assertEqual(shybrid_b_empty, {"queryCount": 0, "results": []})

            # Batch search error paths (mid-stream bad NDJSON, bad flags, missing query file)
            bad_batch_searches = [
                (("search-batch", db_dir, "-", "--k", "0"), '{"query":[1,0,0]}\n'),
                (("search-batch", db_dir, "-", "--threads", "65"), '{"query":[1,0,0]}\n'),
                (("search-batch", db_dir, "-", "--max-distance", "nan"), '{"query":[1,0,0]}\n'),
                (("search-batch", db_dir, str(Path(tmp) / "no-such.ndjson")), None),
                (("search-batch", db_dir, "-"), '{"query":[1,0,0]}\n{"query":[1,0]}\n'),
                (("search-batch", db_dir, "-"), '{"query":[1,0,0]}\n{bad\n'),
                (("search-text-batch", db_dir, "-", "--threads", "65"), '{"query":"ok"}\n'),
                (("search-text-batch", db_dir, "-"), '"ok"\n{"bad":1}\n'),
                (("search-hybrid-batch", db_dir, "-", "--alpha", "1.5"), '{"text":"ok"}\n'),
                (("search-hybrid-batch", db_dir, "-", "--rrf-k", "0"), '{"text":"ok"}\n'),
                (("search-hybrid-batch", db_dir, "-"), '{"query":[1,0,0],"text":"ok"}\n{}\n'),
                (("search-hybrid-batch", db_dir, "-"), '{"query":[1,0],"text":"ok"}\n'),
            ]
            for bad_argv, bad_stdin in bad_batch_searches:
                proc = self.run_cli(*bad_argv, stdin_text=bad_stdin, expect_ok=False)
                self.assertEqual(proc.returncode, 1, msg=f"args={bad_argv}")
                self.assertTrue(proc.stderr.strip(), msg=f"empty stderr for {bad_argv}")

            sim = self.run_json("find-similar", db_dir, "1", "--k", "2", "--exact", "--json")
            self.assertEqual(sim["count"], 2)
            sim_plain = self.run_cli(
                "find-similar", db_dir, "1", "--k", "1", "--max-distance", "2.0"
            ).stdout.strip().splitlines()
            self.assertEqual(len(sim_plain), 1)
            sim_b = self.run_json("find-similar-batch", db_dir, "1,2", "--k", "1")
            self.assertEqual(sim_b["queryCount"], 2)
            self.assertEqual(len(sim_b["results"]), 2)
            sim_b_rad = self.run_json(
                "find-similar-batch",
                db_dir,
                "1",
                "--max-distance",
                "1.5",
                "--include-meta",
                "--include-text",
            )
            self.assertEqual(sim_b_rad["queryCount"], 1)
            self.assertEqual(sim_b_rad["results"][0][0]["id"], 2)
            self.assertEqual(
                self.run_cli("find-similar-batch", db_dir, "1,999", "--k", "1", expect_ok=False).returncode,
                1,
            )

            rels = self.run_json("relationships", db_dir, "--k", "2", "--max-distance", "2.0")
            self.assertGreater(rels["count"], 0)
            rels_flt = self.run_json(
                "relationships",
                db_dir,
                "--k",
                "2",
                "--max-distance",
                "2.0",
                "--filter",
                '{"category":"books"}',
            )
            self.assertEqual(rels_flt["count"], 1)
            self.assertEqual(
                {rels_flt["edges"][0]["src"], rels_flt["edges"][0]["dst"]},
                {1, 3},
            )
            comms = self.run_json("communities", db_dir, "--k", "2", "--max-distance", "2.0")
            self.assertEqual(comms["community_count"], 1)
            comms_flt = self.run_json(
                "communities",
                db_dir,
                "--k",
                "2",
                "--max-distance",
                "2.0",
                "--filter",
                '{"category":"books"}',
            )
            self.assertEqual(comms_flt["community_count"], 1)

            dists = self.run_json("distance", "euclidean", "0,0,0", "3,4,0", "1,0,0")
            self.assertEqual(dists["distances"], [5, 1])

            for metric, expected in (
                ("squared_euclidean", 16.0),
                ("cosine", 0.4),
                ("inner_product", -9.0),
                ("dot", -9.0),
                ("manhattan", 4.0),
                ("chebyshev", 4.0),
                ("hamming", 1.0),
            ):
                dres = self.run_json("distance", metric, "3,0,0", "3,4,0")
                self.assertEqual(dres["dimension"], 3)
                self.assertAlmostEqual(dres["distances"][0], expected, places=5, msg=metric)

            rr = self.run_json("rerank", db_dir, "standard", "2:0.5,1:0.1", "--k", "2")
            self.assertEqual([r["id"] for r in rr["results"]], [1, 2])
            rr_div = self.run_json(
                "rerank", db_dir, "diversity", "1:0.1,2:0.2,3:0.3", "--k", "2", "--lambda", "0.5"
            )
            self.assertEqual(rr_div["method"], "diversity")
            self.assertEqual(rr_div["count"], 2)
            rr_w = self.run_json(
                "rerank",
                db_dir,
                "weighted",
                "1:0.2,2:0.2",
                "--k",
                "2",
                "--weights",
                '{"score":0.1}',
            )
            self.assertEqual(rr_w["method"], "weighted")
            self.assertEqual(rr_w["results"][0]["id"], 2)

            bad_rerank = [
                ("rerank", db_dir, "bogus", "1:0.1"),
                ("rerank", db_dir, "diversity", "1:0.1", "--lambda", "1.5"),
                ("rerank", db_dir, "weighted", "1:0.1", "--weights", "{bad"),
                ("rerank", db_dir, "weighted", "1:0.1", "--weights", '{"x":"nan"}'),
                ("rerank", db_dir, "standard", "1:0.1,"),
                ("rerank", db_dir, "standard", "999:0.1"),
            ]
            for argv in bad_rerank:
                proc = self.run_cli(*argv, expect_ok=False)
                self.assertEqual(proc.returncode, 1, msg=f"args={argv}")

            # Patch single & patch-batch (vector, replace-meta, clear flags, validation errors)
            patch_res = self.run_json(
                "patch",
                db_dir,
                "3",
                "--vector",
                "0,0.5,0.5",
                "--meta",
                '{"category":"articles","draft":true}',
                "--replace-meta",
                "--text",
                "patched text",
            )
            self.assertTrue(patch_res["patched"])
            self.assertEqual(self.run_cli("get", db_dir, "3").stdout.strip(), "0,0.5,0.5")

            # --replace-meta '{}' clears metadata; repeated --clear-meta / --clear-text are safe
            self.run_cli("patch", db_dir, "3", "--meta", "{}", "--replace-meta")
            self.assertEqual(self.run_json("get-meta", db_dir, "3"), {})
            self.run_cli("patch", db_dir, "3", "--clear-meta", "--clear-text")
            self.run_cli("patch", db_dir, "3", "--clear-meta", "--clear-text")
            self.assertFalse(self.run_json("get-text-batch", db_dir, "3")[0]["found"])
            self.run_cli("patch", db_dir, "3", "--text", "restored text")

            bad_patch = [
                ("patch", db_dir, "3"),
                ("patch", db_dir, "abc", "--clear-meta"),
                ("patch", db_dir, "999", "--clear-meta"),
                ("patch", db_dir, "3", "--text", "x", "--clear-text"),
                ("patch", db_dir, "3", "--meta", '{"a":1}', "--clear-meta"),
                ("patch", db_dir, "3", "--replace-meta"),
                ("patch", db_dir, "3", "--meta", "{bad"),
                ("patch", db_dir, "3", "--meta", "[]"),
                ("patch", db_dir, "3", "--vector", "1,0"),
            ]
            for argv in bad_patch:
                proc = self.run_cli(*argv, expect_ok=False)
                self.assertEqual(proc.returncode, 1, msg=f"args={argv}")

            self.run_cli(
                "patch-batch",
                db_dir,
                "-",
                stdin_text='{"id":2,"vector":[0.25,0.75,0],"metadata":{"patched":true},"text":null}\n',
            )
            self.assertEqual(self.run_cli("get", db_dir, "2").stdout.strip(), "0.25,0.75,0")
            self.assertTrue(self.run_json("get-meta", db_dir, "2")["patched"])
            self.assertFalse(self.run_json("get-text-batch", db_dir, "2")[0]["found"])

            # Invalid patch-batch records fail pre-validation without applying earlier lines
            bad_patch_batches = [
                '{"id":2,"metadata":{"partial":false}}\n{"id":999,"text":"missing"}\n',
                '{"id":2}\n',
                '{"id":2,"vector":[1,0]}\n',
                '{"id":2,"vector":[1,"nan",0]}\n',
                '{"id":2,"metadata":"not-an-object"}\n',
                '{"id":2,"text":123}\n',
            ]
            for batch_stdin in bad_patch_batches:
                proc = self.run_cli(
                    "patch-batch", db_dir, "-", stdin_text=batch_stdin, expect_ok=False
                )
                self.assertEqual(proc.returncode, 1, msg=f"stdin={batch_stdin!r}")
            self.assertNotIn("partial", self.run_json("get-meta", db_dir, "2"))

            # Delete meta/text & vectors
            self.run_cli("delete-meta", db_dir, "3")
            self.run_cli("delete-text", db_dir, "3")
            self.run_cli("delete-meta-batch", db_dir, "1,3")
            self.run_cli("delete-text-batch", db_dir, "1,3")
            self.run_cli("delete", db_dir, "2")
            self.run_cli("delete-batch", db_dir, "3")
            self.assertEqual(self.run_json("count", db_dir)["count"], 1)

            # Long (>600-byte) UTF-8 metadata and text round-trip with JSON-escaped characters
            long_text = (
                "Tìm kiếm ngữ nghĩa tiếng Việt & 日本語テキスト with \"quotes\" and \\backslash\\ "
                + ("nbase-utf8-" * 60)
            )
            long_meta = json.dumps({"note": long_text, "tag": "utf8\\edge"}, ensure_ascii=False)
            self.run_cli("set-meta", db_dir, "1", long_meta)
            self.run_cli("set-text", db_dir, "1", long_text)
            self.assertEqual(self.run_json("get-meta", db_dir, "1")["note"], long_text)
            self.assertEqual(self.run_json("get-meta-batch", db_dir, "1")[0]["metadata"]["tag"], "utf8\\edge")
            self.assertEqual(self.run_cli("get-text", db_dir, "1").stdout.rstrip("\n"), long_text)
            self.assertEqual(self.run_json("get-text-batch", db_dir, "1")[0]["text"], long_text)

            # Invalid read/exists/distance invocations exit 1 with stderr diagnostics
            bad_reads_and_dists = [
                ("get", db_dir, "999"),
                ("get", db_dir, "not-an-id"),
                ("get-batch", db_dir, "1", "--unknown-flag"),
                ("get-batch", db_dir, "1,bad"),
                ("get-meta", db_dir, "999"),
                ("get-meta", db_dir, "not-an-id"),
                ("get-meta-batch", db_dir, "1,bad"),
                ("get-text", db_dir, "999"),
                ("get-text", db_dir, "not-an-id"),
                ("get-text-batch", db_dir, "1,bad"),
                ("exists", db_dir, ""),
                ("exists", db_dir, "1,bad"),
                ("distance", "bogus", "1,0,0", "1,0,0"),
                ("distance", "euclidean", "1,nan,0", "1,0,0"),
                ("distance", "euclidean", "1,0,0", "1,inf,0"),
                ("distance", "euclidean", "1,0,0", "1,x,0"),
            ]
            for argv in bad_reads_and_dists:
                proc = self.run_cli(*argv, expect_ok=False)
                self.assertEqual(proc.returncode, 1, msg=f"args={argv}")
                self.assertTrue(proc.stderr.strip(), msg=f"empty stderr for {argv}")

    def test_import_export_filter_delete_and_maintenance(self) -> None:
        with tempfile.TemporaryDirectory(prefix="nbase-cli-io-") as tmp:
            db_dir = str(Path(tmp) / "db")
            ndjson_in = Path(tmp) / "seed.ndjson"
            ndjson_out = Path(tmp) / "export.ndjson"

            self.run_cli("init", db_dir, "--dim", "3", "--metric", "cosine")
            ndjson_in.write_text(
                "\n".join(
                    [
                        '{"id":10,"vector":[1,0,0],"metadata":{"env":"prod"},"text":"alpha"}',
                        '{"id":20,"vector":[0,1,0],"metadata":{"env":"dev"},"text":"beta"}',
                        '{"id":30,"vector":[0,0,1],"metadata":{"env":"prod"},"text":"gamma"}',
                    ]
                )
                + "\n",
                encoding="utf-8",
            )

            self.run_cli("import", db_dir, str(ndjson_in), "--threads", "2")
            # Upsert update via stdin
            self.run_cli(
                "import",
                db_dir,
                "-",
                "--upsert",
                stdin_text='{"id":20,"vector":[0,1,0],"metadata":{"env":"staging"},"text":"beta2"}\n',
            )

            # Export filtered subset to file without vectors
            self.run_cli(
                "export",
                db_dir,
                str(ndjson_out),
                "--filter",
                '{"env":"prod"}',
                "--ids",
                "10,20,30",
                "--no-vectors",
            )
            rows = [json.loads(line) for line in ndjson_out.read_text(encoding="utf-8").splitlines() if line]
            self.assertEqual({r["id"] for r in rows}, {10, 30})
            for row in rows:
                self.assertNotIn("vector", row)
                self.assertEqual(row["metadata"]["env"], "prod")

            # Delete by filter then compact, rebuild, and WAL checkpoint
            del_res = self.run_json("delete-by-filter", db_dir, "--filter", '{"env":"prod"}')
            self.assertEqual(del_res["deleted"], 2)

            # Export to stdout with --no-meta / --no-text and zero-match filter
            stdout_exp = self.run_cli(
                "export", db_dir, "-", "--no-meta", "--no-text"
            ).stdout.splitlines()
            self.assertEqual(len(stdout_exp), 1)
            only_row = json.loads(stdout_exp[0])
            self.assertEqual(only_row["id"], 20)
            self.assertIn("vector", only_row)
            self.assertNotIn("metadata", only_row)
            self.assertNotIn("text", only_row)

            zero_exp = self.run_cli(
                "export", db_dir, "-", "--filter", '{"env":"missing"}'
            ).stdout.strip()
            self.assertEqual(zero_exp, "")

            self.run_cli("compact", db_dir)
            self.run_cli("rebuild", db_dir, "--threads", "2")
            self.run_cli("checkpoint", db_dir)
            wal_path = Path(db_dir) / "wal.nbw"
            self.assertTrue(wal_path.is_file())
            self.assertEqual(wal_path.stat().st_size, 64)

            info = self.run_json("info", db_dir)
            self.assertEqual(info["active_vectors"], 1)
            self.assertEqual(info["tombstones"], 0)

            # Invalid NDJSON / duplicate import / dim mismatch / checkpoint / export / distance
            for bad_argv, bad_stdin in (
                (("import", db_dir, "-"), "{bad\n"),
                (("import", db_dir, "-"), '{"id":20,"vector":[0,1,0]}\n'),
                (("import", db_dir, "-"), '{"id":99,"vector":[1,0]}\n'),
                (("import", db_dir, "-", "--threads", "65"), ""),
                (("info", str(Path(tmp) / "missing-db")), None),
                (("checkpoint", str(Path(tmp) / "missing-db")), None),
                (("export", db_dir, "-", "--filter", "{bad"), None),
                (("export", db_dir, "-", "--ids", "bad"), None),
                (("distance", "euclidean", "1,0", "1,0,0"), None),
            ):
                bad_proc = self.run_cli(*bad_argv, stdin_text=bad_stdin, expect_ok=False)
                self.assertEqual(bad_proc.returncode, 1, msg=f"args={bad_argv}")

    def test_uncheckpointed_wal_replay_and_checkpoint(self) -> None:
        env_nbased = os.environ.get("NBASED_BIN")
        nbased_path = Path(env_nbased) if env_nbased else Path(self.cli_bin).with_name("nbased")
        if not (nbased_path.is_file() and os.access(nbased_path, os.X_OK)):
            self.skipTest("nbased binary not found alongside nbase-cli")

        listen_re = re.compile(r"listening on http://[^:]+:(\d+)\s")
        with tempfile.TemporaryDirectory(prefix="nbase-cli-wal-") as tmp:
            db_dir = str(Path(tmp) / "db")
            proc = subprocess.Popen(
                [
                    str(nbased_path),
                    "--host",
                    "127.0.0.1",
                    "--port",
                    "0",
                    "--dim",
                    "3",
                    "--metric",
                    "cosine",
                    "--workers",
                    "1",
                    "--data-dir",
                    db_dir,
                ],
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                text=True,
                bufsize=1,
            )
            port: int | None = None
            ready = threading.Event()

            def read_stdout() -> None:
                nonlocal port
                assert proc.stdout is not None
                for line in proc.stdout:
                    m = listen_re.search(line)
                    if m and port is None:
                        port = int(m.group(1))
                        ready.set()

            reader = threading.Thread(target=read_stdout, daemon=True)
            reader.start()
            try:
                self.assertTrue(ready.wait(timeout=10.0), msg="nbased did not become ready")
                assert port is not None
                conn = http.client.HTTPConnection("127.0.0.1", port, timeout=5.0)
                try:
                    payload = json.dumps(
                        {
                            "vectors": [
                                {
                                    "id": 501,
                                    "vector": [1.0, 0.0, 0.0],
                                    "metadata": {"stage": "wal"},
                                    "text": "wal replay alpha",
                                },
                                {
                                    "id": 502,
                                    "vector": [0.8, 0.6, 0.0],
                                    "metadata": {"stage": "wal"},
                                    "text": "wal replay beta",
                                },
                            ]
                        }
                    )
                    conn.request(
                        "POST",
                        "/api/vectors",
                        body=payload,
                        headers={"Content-Type": "application/json"},
                    )
                    resp = conn.getresponse()
                    _ = resp.read()
                    self.assertIn(resp.status, (200, 201))
                finally:
                    conn.close()

                # Simulate sudden crash before WAL checkpoint
                proc.send_signal(signal.SIGKILL)
                proc.wait(timeout=5.0)
            finally:
                if proc.poll() is None:
                    proc.kill()
                    proc.wait(timeout=5.0)
                if proc.stdout:
                    proc.stdout.close()
                if proc.stderr:
                    proc.stderr.close()
                reader.join(timeout=2.0)

            wal_path = Path(db_dir) / "wal.nbw"
            self.assertTrue(wal_path.is_file())
            uncheckpointed_size = wal_path.stat().st_size
            self.assertGreater(uncheckpointed_size, 64)

            # Read/query CLI commands replay uncheckpointed WAL without truncating it
            self.assertEqual(self.run_json("info", db_dir)["active_vectors"], 2)
            self.assertEqual(self.run_json("count", db_dir)["count"], 2)
            srch = self.run_json(
                "search", db_dir, "1,0,0", "--k", "2", "--include-meta", "--include-text"
            )
            self.assertEqual(srch["results"][0]["id"], 501)
            self.assertEqual(srch["results"][0]["metadata"]["stage"], "wal")
            self.assertEqual(self.run_json("get-meta", db_dir, "501")["stage"], "wal")
            self.assertEqual(self.run_cli("get-text", db_dir, "501").stdout.strip(), "wal replay alpha")
            self.assertEqual(self.run_json("relationships", db_dir, "--k", "1")["count"], 1)
            self.assertEqual(self.run_json("communities", db_dir, "--k", "1")["community_count"], 1)
            self.assertEqual(
                [r["id"] for r in self.run_json("rerank", db_dir, "standard", "502:0.5,501:0.1", "--k", "2")["results"]],
                [501, 502],
            )
            self.assertEqual(wal_path.stat().st_size, uncheckpointed_size)

            # Explicit CLI checkpoint truncates WAL to its 64-byte header and retains all data
            self.run_cli("checkpoint", db_dir)
            self.assertEqual(wal_path.stat().st_size, 64)
            self.assertEqual(self.run_json("info", db_dir)["active_vectors"], 2)
            self.assertEqual(self.run_cli("get-text", db_dir, "501").stdout.strip(), "wal replay alpha")

    def test_uint64_boundary_ids_lifecycle(self) -> None:
        u64_max = "18446744073709551615"
        u64_max_int = 18446744073709551615
        u64_overflow = "18446744073709551616"

        with tempfile.TemporaryDirectory(prefix="nbase-cli-u64-") as tmp:
            db_dir = str(Path(tmp) / "db")
            self.run_cli("init", db_dir, "--dim", "3", "--metric", "euclidean")

            self.run_cli("add", db_dir, "0", "1,0,0")
            self.run_cli("add", db_dir, u64_max, "0,1,0")
            self.assertEqual(self.run_cli("get", db_dir, "0").stdout.strip(), "1,0,0")
            self.assertEqual(self.run_cli("get", db_dir, u64_max).stdout.strip(), "0,1,0")

            # Overflow uint64 rejected across single-ID and CSV-list commands
            for bad_argv in (
                ("add", db_dir, u64_overflow, "0,0,1"),
                ("get", db_dir, u64_overflow),
                ("exists", db_dir, f"0,{u64_overflow}"),
            ):
                self.assertEqual(self.run_cli(*bad_argv, expect_ok=False).returncode, 1)

            self.run_cli("set-meta", db_dir, "0", '{"edge":"zero"}')
            self.run_cli("set-meta", db_dir, u64_max, '{"edge":"max"}')
            self.run_cli("set-text", db_dir, "0", "zero boundary text")
            self.run_cli("set-text", db_dir, u64_max, "max boundary text")

            self.assertEqual(self.run_json("get-meta", db_dir, "0")["edge"], "zero")
            self.assertEqual(self.run_json("get-meta", db_dir, u64_max)["edge"], "max")
            self.assertEqual(self.run_cli("get-text", db_dir, "0").stdout.strip(), "zero boundary text")
            self.assertEqual(self.run_cli("get-text", db_dir, u64_max).stdout.strip(), "max boundary text")

            ex = self.run_json("exists", db_dir, f"0,{u64_max},42")
            self.assertEqual(ex["existingCount"], 2)
            gb = self.run_json("get-batch", db_dir, f"0,{u64_max}", "--include-meta", "--include-text")
            self.assertEqual([r["id"] for r in gb["results"]], [0, u64_max_int])
            self.assertEqual(gb["results"][0]["metadata"]["edge"], "zero")
            self.assertEqual(gb["results"][1]["text"], "max boundary text")

            listed = self.run_json("list", db_dir, "--limit", "10")
            self.assertEqual(set(listed["ids"]), {0, u64_max_int})

            self.run_cli("patch", db_dir, u64_max, "--vector", "0,0.5,0.5", "--text", "max patched")
            self.assertEqual(self.run_cli("get", db_dir, u64_max).stdout.strip(), "0,0.5,0.5")

            srch = self.run_json("search", db_dir, "0,0.5,0.5", "--k", "2", "--include-meta")
            self.assertEqual(srch["results"][0]["id"], u64_max_int)
            sim = self.run_json("find-similar", db_dir, "0", "--k", "2", "--json")
            self.assertEqual(sim["results"][0]["id"], u64_max_int)
            sim_b = self.run_json("find-similar-batch", db_dir, f"0,{u64_max}", "--k", "1")
            self.assertEqual(sim_b["results"][0][0]["id"], u64_max_int)
            self.assertEqual(sim_b["results"][1][0]["id"], 0)

            exp_lines = self.run_cli("export", db_dir, "-", "--ids", f"0,{u64_max}").stdout.splitlines()
            exp_rows = [json.loads(line) for line in exp_lines if line.strip()]
            self.assertEqual({r["id"] for r in exp_rows}, {0, u64_max_int})

            # Import via string-encoded uint64 IDs in --upsert mode
            self.run_cli(
                "import",
                db_dir,
                "-",
                "--upsert",
                stdin_text=f'{{"id":"{u64_max}","vector":[0,1,0],"metadata":{{"edge":"reimported"}}}}\n',
            )
            self.assertEqual(self.run_json("get-meta", db_dir, u64_max)["edge"], "reimported")

            self.run_cli("delete-batch", db_dir, f"0,{u64_max}")
            self.run_cli("compact", db_dir)
            self.assertEqual(self.run_json("count", db_dir)["count"], 0)

    def test_uint64_boundary_batch_commands(self) -> None:
        u64_max = "18446744073709551615"
        u64_max_int = 18446744073709551615
        u64_overflow = "18446744073709551616"

        with tempfile.TemporaryDirectory(prefix="nbase-cli-u64b-") as tmp:
            tmp_path = Path(tmp)
            db_dir = str(tmp_path / "db")
            self.run_cli("init", db_dir, "--dim", "3", "--metric", "cosine")

            self.run_cli("add", db_dir, "0", "1,0,0")
            self.run_cli("upsert", db_dir, "0", "0.75,0.25,0")
            self.run_cli("upsert", db_dir, u64_max, "0,1,0")
            self.assertEqual(self.run_cli("get", db_dir, "0").stdout.strip(), "0.75,0.25,0")

            meta_file = tmp_path / "meta.ndjson"
            meta_file.write_text(
                f'{{"id":0,"metadata":{{"edge":"zero","v":1}}}}\n'
                f'{{"id":"{u64_max}","metadata":{{"edge":"max","v":2}}}}\n',
                encoding="utf-8",
            )
            self.assertEqual(self.run_json("set-meta-batch", db_dir, str(meta_file))["set"], 2)

            meta_upd = tmp_path / "meta_upd.ndjson"
            meta_upd.write_text(
                f'{{"id":"0","metadata":{{"extra":true}}}}\n'
                f'{{"id":{u64_max},"metadata":{{"extra":false}}}}\n',
                encoding="utf-8",
            )
            self.assertEqual(
                self.run_json("set-meta-batch", db_dir, str(meta_upd), "--update")["updated"],
                2,
            )

            text_file = tmp_path / "text.ndjson"
            text_file.write_text(
                f'{{"id":0,"text":"batch zero text"}}\n'
                f'{{"id":"{u64_max}","text":"batch max text"}}\n',
                encoding="utf-8",
            )
            self.assertEqual(self.run_json("set-text-batch", db_dir, str(text_file))["set"], 2)

            gm = self.run_json("get-meta-batch", db_dir, f"0,{u64_max},99")
            self.assertEqual([r["id"] for r in gm], [0, u64_max_int, 99])
            self.assertEqual(gm[0]["metadata"], {"edge": "zero", "v": 1, "extra": True})
            self.assertEqual(gm[1]["metadata"], {"edge": "max", "v": 2, "extra": False})
            self.assertFalse(gm[2]["found"])

            gt = self.run_json("get-text-batch", db_dir, f"0,{u64_max},99")
            self.assertEqual([r["id"] for r in gt], [0, u64_max_int, 99])
            self.assertEqual(gt[0]["text"], "batch zero text")
            self.assertEqual(gt[1]["text"], "batch max text")
            self.assertFalse(gt[2]["found"])

            patch_file = tmp_path / "patch.ndjson"
            patch_file.write_text(
                f'{{"id":0,"vector":[0.5,0.25,0],"text":"patched zero batch"}}\n'
                f'{{"id":"{u64_max}","metadata":{{"patched":1}},"text":null}}\n',
                encoding="utf-8",
            )
            self.assertEqual(self.run_json("patch-batch", db_dir, str(patch_file))["patched"], 2)
            self.assertEqual(self.run_cli("get", db_dir, "0").stdout.strip(), "0.5,0.25,0")

            gm2 = self.run_json("get-meta-batch", db_dir, f"0,{u64_max}")
            self.assertEqual(gm2[1]["metadata"]["patched"], 1)
            gt2 = self.run_json("get-text-batch", db_dir, f"0,{u64_max}")
            self.assertEqual(gt2[0]["text"], "patched zero batch")
            self.assertFalse(gt2[1]["found"])

            # Overflow rejection across NDJSON (string and bare number) and CSV batch commands
            ovf_meta = tmp_path / "ovf_meta.ndjson"
            ovf_meta.write_text(f'{{"id":"{u64_overflow}","metadata":{{"k":1}}}}\n', encoding="utf-8")
            ovf_text = tmp_path / "ovf_text.ndjson"
            ovf_text.write_text(f'{{"id":{u64_overflow},"text":"nope"}}\n', encoding="utf-8")
            ovf_patch = tmp_path / "ovf_patch.ndjson"
            ovf_patch.write_text(f'{{"id":"{u64_overflow}","text":"nope"}}\n', encoding="utf-8")

            for bad_argv in (
                ("set-meta-batch", db_dir, str(ovf_meta)),
                ("set-text-batch", db_dir, str(ovf_text)),
                ("patch-batch", db_dir, str(ovf_patch)),
                ("get-meta-batch", db_dir, f"0,{u64_overflow}"),
                ("get-text-batch", db_dir, f"0,{u64_overflow}"),
                ("delete-meta-batch", db_dir, f"0,{u64_overflow}"),
                ("delete-text-batch", db_dir, f"0,{u64_overflow}"),
            ):
                self.assertEqual(self.run_cli(*bad_argv, expect_ok=False).returncode, 1)

            self.assertEqual(
                self.run_json("delete-meta-batch", db_dir, f"0,{u64_max}")["deleted"], 2
            )
            self.assertEqual(
                self.run_json("delete-text-batch", db_dir, f"0,{u64_max}")["deleted"], 1
            )

            gm3 = self.run_json("get-meta-batch", db_dir, f"0,{u64_max}")
            self.assertEqual(gm3[0]["metadata"], {})
            self.assertEqual(gm3[1]["metadata"], {})
            gt3 = self.run_json("get-text-batch", db_dir, f"0,{u64_max}")
            self.assertFalse(gt3[0]["found"])
            self.assertFalse(gt3[1]["found"])

    def test_uint64_boundary_queries_export_import_and_graph(self) -> None:
        u64_max = "18446744073709551615"
        u64_max_int = 18446744073709551615

        with tempfile.TemporaryDirectory(prefix="nbase-cli-u64q-") as tmp:
            tmp_path = Path(tmp)
            db_dir = str(tmp_path / "db")
            self.run_cli("init", db_dir, "--dim", "3", "--metric", "cosine")

            self.run_cli("add", db_dir, "0", "1,0,0")
            self.run_cli("add", db_dir, u64_max, "0.98,0.198997,0")
            self.run_cli("add", db_dir, "42", "0,0,1")

            self.run_cli("set-meta", db_dir, "0", '{"group":"edge","boost":2.0}')
            self.run_cli("set-meta", db_dir, u64_max, '{"group":"edge","boost":1.0}')
            self.run_cli("set-meta", db_dir, "42", '{"group":"other","boost":0.5}')

            self.run_cli("set-text", db_dir, "0", "boundary zero consensus")
            self.run_cli("set-text", db_dir, u64_max, "boundary max consensus")
            self.run_cli("set-text", db_dir, "42", "outlier unrelated topic")

            cnt_edge = self.run_json(
                "count", db_dir, "--filter", '[{"key":"group","op":"eq","value":"edge"}]'
            )
            self.assertEqual(cnt_edge["count"], 2)

            smeta = self.run_json(
                "search-meta",
                db_dir,
                "--filter",
                '{"group":"edge"}',
                "--offset",
                "0",
                "--limit",
                "10",
                "--include-vectors",
                "--include-meta",
                "--include-text",
            )
            self.assertEqual(smeta["total"], 2)
            self.assertEqual({r["id"] for r in smeta["results"]}, {0, u64_max_int})

            stxt = self.run_json(
                "search-text",
                db_dir,
                "boundary consensus",
                "--k",
                "5",
                "--filter",
                '{"group":"edge"}',
                "--json",
                "--include-meta",
                "--include-text",
            )
            self.assertEqual({r["id"] for r in stxt["results"]}, {0, u64_max_int})

            shyb = self.run_json(
                "search-hybrid",
                db_dir,
                "1,0,0",
                "consensus",
                "--k",
                "5",
                "--filter",
                '{"group":"edge"}',
                "--json",
                "--include-meta",
                "--include-text",
            )
            self.assertEqual(shyb["results"][0]["id"], 0)
            self.assertEqual({r["id"] for r in shyb["results"]}, {0, u64_max_int})

            rr_div = self.run_json(
                "rerank",
                db_dir,
                "diversity",
                f"0:0.1,{u64_max}:0.2,42:0.9",
                "--k",
                "2",
                "--lambda",
                "0.7",
            )
            self.assertEqual(rr_div["results"][0]["id"], 0)
            self.assertEqual(len(rr_div["results"]), 2)

            rr_wt = self.run_json(
                "rerank",
                db_dir,
                "weighted",
                f"{u64_max}:0.2,0:0.1",
                "--k",
                "2",
                "--weights",
                '{"boost":1.0}',
            )
            self.assertEqual({r["id"] for r in rr_wt["results"]}, {0, u64_max_int})

            rels = self.run_json(
                "relationships",
                db_dir,
                "--k",
                "1",
                "--max-distance",
                "0.25",
                "--filter",
                '{"group":"edge"}',
            )
            self.assertEqual(
                {frozenset((e["src"], e["dst"])) for e in rels["edges"]},
                {frozenset((0, u64_max_int))},
            )

            comms = self.run_json(
                "communities",
                db_dir,
                "--k",
                "1",
                "--max-distance",
                "0.25",
                "--filter",
                '{"group":"edge"}',
            )
            self.assertEqual(comms["community_count"], 1)
            self.assertEqual({c["id"] for c in comms["communities"]}, {0, u64_max_int})

            # Export filtered records (with bare numeric uint64 IDs) and round-trip into fresh DB
            export_path = tmp_path / "edge_export.ndjson"
            self.run_cli("export", db_dir, str(export_path), "--filter", '{"group":"edge"}')
            exported_text = export_path.read_text(encoding="utf-8")
            self.assertIn(f'"id":{u64_max}', exported_text)
            exported_rows = [json.loads(ln) for ln in exported_text.splitlines() if ln.strip()]
            self.assertEqual({r["id"] for r in exported_rows}, {0, u64_max_int})

            db2_dir = str(tmp_path / "db2")
            self.run_cli("init", db2_dir, "--dim", "3", "--metric", "cosine")
            self.run_cli("import", db2_dir, str(export_path))
            self.assertEqual(self.run_json("count", db2_dir)["count"], 2)
            self.assertEqual(self.run_cli("get-text", db2_dir, u64_max).stdout.strip(), "boundary max consensus")
            self.assertEqual(self.run_json("get-meta", db2_dir, "0")["group"], "edge")

            del_flt = self.run_json("delete-by-filter", db_dir, "--filter", '{"group":"edge"}')
            self.assertEqual(del_flt["deleted"], 2)
            self.assertEqual(self.run_json("count", db_dir)["count"], 1)
            self.assertEqual(self.run_cli("get", db_dir, "0", expect_ok=False).returncode, 1)
            self.assertEqual(self.run_cli("get", db_dir, u64_max, expect_ok=False).returncode, 1)

    def test_uncheckpointed_wal_mutating_cli_commands(self) -> None:
        env_nbased = os.environ.get("NBASED_BIN")
        nbased_path = Path(env_nbased) if env_nbased else Path(self.cli_bin).with_name("nbased")
        if not (nbased_path.is_file() and os.access(nbased_path, os.X_OK)):
            self.skipTest("nbased binary not found alongside nbase-cli")

        listen_re = re.compile(r"listening on http://[^:]+:(\d+)\s")

        def run_nbased_and_crash(db_dir: str, vectors: list[dict[str, object]]) -> None:
            proc = subprocess.Popen(
                [
                    str(nbased_path),
                    "--host",
                    "127.0.0.1",
                    "--port",
                    "0",
                    "--dim",
                    "3",
                    "--metric",
                    "cosine",
                    "--workers",
                    "1",
                    "--data-dir",
                    db_dir,
                ],
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                text=True,
                bufsize=1,
            )
            port: int | None = None
            ready = threading.Event()

            def read_stdout() -> None:
                nonlocal port
                assert proc.stdout is not None
                for line in proc.stdout:
                    m = listen_re.search(line)
                    if m and port is None:
                        port = int(m.group(1))
                        ready.set()

            reader = threading.Thread(target=read_stdout, daemon=True)
            reader.start()
            try:
                self.assertTrue(ready.wait(timeout=10.0), msg="nbased did not become ready")
                assert port is not None
                conn = http.client.HTTPConnection("127.0.0.1", port, timeout=5.0)
                try:
                    conn.request(
                        "POST",
                        "/api/vectors",
                        body=json.dumps({"vectors": vectors}),
                        headers={"Content-Type": "application/json"},
                    )
                    resp = conn.getresponse()
                    _ = resp.read()
                    self.assertIn(resp.status, (200, 201))
                finally:
                    conn.close()

                proc.send_signal(signal.SIGKILL)
                proc.wait(timeout=5.0)
            finally:
                if proc.poll() is None:
                    proc.kill()
                    proc.wait(timeout=5.0)
                if proc.stdout:
                    proc.stdout.close()
                if proc.stderr:
                    proc.stderr.close()
                reader.join(timeout=2.0)

        with tempfile.TemporaryDirectory(prefix="nbase-cli-wal-mut-") as tmp:
            db_dir = str(Path(tmp) / "db")
            wal_path = Path(db_dir) / "wal.nbw"

            # 1. patch directly after uncheckpointed WAL from SIGKILL
            run_nbased_and_crash(
                db_dir,
                [
                    {
                        "id": 601,
                        "vector": [1.0, 0.0, 0.0],
                        "metadata": {"stage": "wal1", "keep": True},
                        "text": "wal one",
                    },
                    {
                        "id": 602,
                        "vector": [0.8, 0.6, 0.0],
                        "metadata": {"stage": "wal1", "keep": False},
                        "text": "wal two",
                    },
                ],
            )
            self.assertTrue(wal_path.is_file())
            self.assertGreater(wal_path.stat().st_size, 64)

            patch_res = self.run_json(
                "patch",
                db_dir,
                "601",
                "--meta",
                '{"patched":true}',
                "--text",
                "patched one",
            )
            self.assertTrue(patch_res["patched"])
            self.assertEqual(wal_path.stat().st_size, 64)
            self.assertEqual(self.run_json("count", db_dir)["count"], 2)
            m601 = self.run_json("get-meta", db_dir, "601")
            self.assertEqual(m601["stage"], "wal1")
            self.assertTrue(m601["keep"])
            self.assertTrue(m601["patched"])
            self.assertEqual(self.run_cli("get-text", db_dir, "601").stdout.strip(), "patched one")
            self.assertEqual(self.run_cli("get-text", db_dir, "602").stdout.strip(), "wal two")

            # 2. patch-batch after another uncheckpointed WAL crash
            run_nbased_and_crash(
                db_dir,
                [
                    {
                        "id": 603,
                        "vector": [0.0, 1.0, 0.0],
                        "metadata": {"stage": "wal2", "keep": False},
                        "text": "wal three",
                    }
                ],
            )
            self.assertGreater(wal_path.stat().st_size, 64)

            pbatch = self.run_json(
                "patch-batch",
                db_dir,
                "-",
                stdin_text='{"id":601,"vector":[0.9,0.1,0]}\n'
                '{"id":603,"metadata":{"patched_batch":true},"text":null}\n',
            )
            self.assertEqual(pbatch["patched"], 2)
            self.assertEqual(wal_path.stat().st_size, 64)
            self.assertEqual(self.run_json("count", db_dir)["count"], 3)
            v601 = [float(x) for x in self.run_cli("get", db_dir, "601").stdout.strip().split(",")]
            self.assertAlmostEqual(v601[0], 0.9, places=5)
            self.assertAlmostEqual(v601[1], 0.1, places=5)
            m603 = self.run_json("get-meta", db_dir, "603")
            self.assertEqual(m603["stage"], "wal2")
            self.assertTrue(m603["patched_batch"])
            self.assertEqual(self.run_cli("get-text", db_dir, "603", expect_ok=False).returncode, 1)

            # 3. upsert updating an uncheckpointed WAL record and adding a new one
            run_nbased_and_crash(
                db_dir,
                [
                    {
                        "id": 604,
                        "vector": [0.0, 0.0, 1.0],
                        "metadata": {"stage": "wal3"},
                        "text": "wal four",
                    }
                ],
            )
            self.assertGreater(wal_path.stat().st_size, 64)

            self.run_cli("upsert", db_dir, "604", "0,1,0")
            self.assertEqual(wal_path.stat().st_size, 64)
            self.run_cli("upsert", db_dir, "605", "0.5,0.5,0")
            self.assertEqual(self.run_json("count", db_dir)["count"], 5)
            v604 = [float(x) for x in self.run_cli("get", db_dir, "604").stdout.strip().split(",")]
            self.assertAlmostEqual(v604[1], 1.0, places=5)
            self.assertEqual(self.run_json("get-meta", db_dir, "604")["stage"], "wal3")
            self.assertEqual(self.run_cli("get-text", db_dir, "604").stdout.strip(), "wal four")

            # 4. delete-by-filter matching uncheckpointed WAL records while preserving others
            run_nbased_and_crash(
                db_dir,
                [
                    {
                        "id": 606,
                        "vector": [0.6, 0.8, 0.0],
                        "metadata": {"stage": "wal4", "purge": True},
                        "text": "wal purge me",
                    },
                    {
                        "id": 607,
                        "vector": [0.0, 0.6, 0.8],
                        "metadata": {"stage": "wal4", "purge": False},
                        "text": "wal keep me",
                    },
                ],
            )
            self.assertGreater(wal_path.stat().st_size, 64)

            del_res = self.run_json("delete-by-filter", db_dir, "--filter", '{"purge":true}')
            self.assertEqual(del_res["deleted"], 1)
            self.assertEqual(wal_path.stat().st_size, 64)
            self.assertEqual(self.run_json("count", db_dir)["count"], 6)
            self.assertEqual(self.run_cli("get", db_dir, "606", expect_ok=False).returncode, 1)
            self.assertEqual(self.run_cli("get-text", db_dir, "607").stdout.strip(), "wal keep me")
            self.assertEqual(self.run_json("get-meta", db_dir, "607")["stage"], "wal4")


if __name__ == "__main__":
    unittest.main(verbosity=2)
