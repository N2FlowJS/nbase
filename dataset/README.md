# `nbase` Multilingual Hugging Face Datasets

Real Wikipedia samples fetched directly from Hugging Face (`wikimedia/wikipedia`, `20231101.<lang>`) for offline testing and multilingual BM25 / Vector / Hybrid RRF benchmarks.

## Contents

- `wiki_vi.jsonl` — Tiếng Việt
- `wiki_en.jsonl` — English
- `wiki_fr.jsonl` — Français
- `wiki_de.jsonl` — Deutsch
- `wiki_es.jsonl` — Español
- `wiki_ru.jsonl` — Русский (Cyrillic)
- `wiki_el.jsonl` — Ελληνικά (Greek)
- `wiki_ja.jsonl` — 日本語 (Japanese)
- `wiki_zh.jsonl` — 中文 (Chinese)
- `wiki_ko.jsonl` — 한국어 (Korean)
- `wiki_th.jsonl` — ภาษาไทย (Thai)
- `wiki_ar.jsonl` — العربية (Arabic)
- `manifest.json` — Dataset metadata (row counts, byte sizes, source configs)

Each JSONL line contains `{id, lang, title, url, source, config, text}`.

## Refresh / Expand from Hugging Face

```bash
python3 - <<'PY'
import json, urllib.request, urllib.parse, os
langs = ["vi","en","fr","de","es","ru","el","ja","zh","ko","th","ar"]
for lang in langs:
    cfg = f"20231101.{lang}"
    url = "https://datasets-server.huggingface.co/rows?" + urllib.parse.urlencode({
        "dataset": "wikimedia/wikipedia", "config": cfg, "split": "train", "offset": 0, "length": 10
    })
    data = json.loads(urllib.request.urlopen(url, timeout=20).read().decode("utf-8"))
    with open(f"dataset/wiki_{lang}.jsonl", "w", encoding="utf-8") as f:
        for r in data["rows"]:
            row = r["row"]
            f.write(json.dumps({"id": row["id"], "lang": lang, "title": row["title"], "url": row["url"],
                                "source": "huggingface:wikimedia/wikipedia", "config": cfg,
                                "text": row["text"].replace("\n"," ")[:400].strip()}, ensure_ascii=False) + "\n")
PY
```

## Live Test with `nbased`

Tests load these `.jsonl` files directly from `dataset/` (no hardcoded test strings required).
