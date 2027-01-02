# Changelog

All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

### Fixed
- **Overflow-Safe `.nbv` Snapshot Layout & Pre-Allocation Bounds in `nbase_store_load()` (`src/store.c`, `tests/test_store.c`)**:
  - Added overflow-checked multiplication/addition guards for `vec_bytes`, `ids_rel`, `ids_bytes`, `flags_rel`, `expected_payload`, and `map_cap`, and switched header offset / payload checks to subtraction against `file_size - sizeof(nbv_header_t)` (rejecting wrapped offsets and `expected_payload > SIZE_MAX`).
  - Added `test_store_load_rejects_overflow_headers()` in `tests/test_store.c` (`nbase_suite`) covering both buffered and `mmap` load paths.

- **Table Snapshot/WAL Pre-Allocation Bounds & `Transfer-Encoding: chunked` Token Matching (`src/rel_table.c`, `src/http_server.c`, `tests/test_rel_table.c`, `tests/test_server.c`)**:
  - Updated `rel_load_snapshot()` in `src/rel_table.c` to verify `fstat()` file size against `sizeof(rel_snap_hdr_t) + hdr.payload_bytes` before allocating the payload buffer and to reject trailing bytes after decoding `hdr.active_rows` (`NBASE_ERR_CORRUPT`).
  - Updated `rel_open_and_replay_wal()` in `src/rel_table.c` to verify `fh.payload_len` fits in the remaining file size before allocating the frame buffer, preventing up to 32 MiB pre-allocation on truncated/corrupt tail frames.
  - Updated `handle_client()` in `src/http_server.c` to match `Transfer-Encoding` with `hdr_has_token_ci(val, "chunked")` instead of exact `strcasecmp(val, "chunked")`, rejecting trailing-whitespace and multi-token headers (e.g., `gzip, chunked`) with `400 Bad Request`.
  - Added `test_rel_table_rejects_oversized_snapshot_and_wal_frame()` in `tests/test_rel_table.c` and `test_http_server_rejects_transfer_encoding_chunked_variants()` in `tests/test_server.c`.

- **Overflow-Safe `.nbi` Header & Neighbor Bounds Checks in `nbase_hnsw_load()` (`src/hnsw.c`, `tests/test_hnsw.c`)**:
  - Replaced addition-based checks (`active_nodes + deleted_nodes > node_count`, `sizeof(nbi_header_t) + payload_bytes != file_size`, and `pos + len * sizeof(uint32_t) > payload_len`) with subtraction/division-based bounds checks so crafted `.nbi` snapshots cannot wrap unsigned integers.
  - Added `test_hnsw_load_rejects_overflow_headers()` in `tests/test_hnsw.c` (`nbase_suite`).

- **WAL Batch Rollback on Mid-Batch or `fsync` Failure (`src/wal.c`, `tests/test_wal.c`)**:
  - Updated `nbase_wal_append_meta_batch()` and `nbase_wal_append_text_batch()` in `src/wal.c` to match `nbase_wal_append_vec_batch_op()` by capturing `start_offset`/`start_seq` before writing, rolling back via `nbase_rollback_fd()`, and restoring `wal->next_seq` on any frame or `nbase_fsync_fd()` error so partial batch frames cannot leak into the WAL.
  - Added `test_wal_batch_append_rollback_on_failure()` in `tests/test_wal.c` (`nbase_suite`) verifying rollback on mid-batch metadata and text failures and clean replay.

- **Standalone Win32 Build Without `NBASE_HAS_NUI` (`apps/win-studio/components/ui.hpp`)**:
  - Included `<shellapi.h>` directly after `<windows.h>` in `apps/win-studio/components/ui.hpp` so `open_url()` and `open_dir()` compile cleanly under `WIN32_LEAN_AND_MEAN` when `nui` headers are absent (`NBASE_HAS_NUI` unset).

- **Backup Record/Element Validation, Atomic NDJSON Write & Safe Manifest Escaping (`tools/nbase_backup.c`, `tests/test_backup_c.c`)**:
  - Updated `verify_ndjson_file()` in `tools/nbase_backup.c` to enforce strict `uint64` record ID validation (`is_uint64`), finite numeric vector element checks up to `NBASE_MAX_DIM`, bounded line growth (`<= SIZE_MAX / 2`), and regular-file validation when a `.manifest.json` sidecar path exists.
  - Updated `cmd_backup()` to stage NDJSON exports via `.tmp`, verify integrity, and atomically rename via `nbase_rename_replace()`, while sharing `fprint_json_escaped()` across manifest JSON generation and `--json` output.
  - Expanded `test_verify_invalid_and_legacy()` in `tests/test_backup_c.c` (`docker_backup_suite`) covering non-uint64 IDs, non-numeric vector elements, and directory-sidecar manifests.

- **Table Snapshot Consistency, `ttl_sec` Overflow & Query Param Validation (`src/rel_table.c`, `src/http_server.c`, `tests/test_rel_table.c`, `tests/test_server.c`)**:
  - Updated `rel_load_snapshot()` in `src/rel_table.c` to reject corrupted snapshot headers with `active_rows > 0 && payload_bytes == 0` (`NBASE_ERR_CORRUPT`) instead of opening an empty table, and guarded `nbase_rel_table_upsert()` against 64-bit signed integer overflow when computing `now_ms + ttl_sec * 1000` (`NBASE_ERR_INVALID_ARG`).
  - Sanitized non-finite `NBASE_META_DOUBLE` values in `meta_json_cb()` (`src/http_server.c`) and validated URL decoding + `NBASE_REL_KEY_MAX` length bounds for `sort_by`/`sort_key` query parameters in `GET /api/collections/:name/rows` (`400 Bad Request`).
  - Expanded `test_rel_table.c` and `test_server.c` regression coverage (`nbase_suite`).

- **Reliable `nbase-mcp` HTTP Transport & Top-Level JSON-RPC Parsing (`apps/nbase_mcp.c`, `tests/test_nbase_mcp.cmake`)**:
  - Replaced single-shot `send()` calls in `http_call()` with a `send_all()` loop (handling partial writes and POSIX `EINTR`), added header-length overflow checks, added `SO_SNDTIMEO` (plus Windows `SO_RCVTIMEO`/`SO_SNDTIMEO` in ms), handled `EINTR` on `recv()`, and failed explicitly instead of returning truncated JSON when responses exceed the 4 MiB cap or `realloc` fails.
  - Switched top-level JSON-RPC `method` and `id` extraction in `main()` / `extract_id_raw()` from naive `strstr()` to `json_top_str()` / `find_json_top_value()` + `skip_json_value()` so decoy `"method"`/`"id"` keys inside nested `params` or escaped string IDs cannot hijack dispatch; added regression test in `nbase_mcp_smoke`.

### Added
- **Shared `nui` `SegmentedControl` Collection Filter Switcher in `nbase-studio` (`apps/studio_cli.hpp`, `apps/linux-studio/`, `apps/win-studio/`, `tests/test_studio_cli.cpp`)**:
  - Added `collection_filter_segmented_labels()` in `apps/studio_cli.hpp` (reusing `collection_filter_chip_label()`, tested via `test_collection_filter_segmented_labels()` in `nbase_studio_cli_suite`).
  - Added `linux_studio::ui::make_segmented()` / `ui::set_segmented_active()` (`nui::gtk3::*` with GTK3 fallback) and switched the Collections filter bar (`All / Vector / Table`) in `apps/linux-studio/tabs/collections_tab.hpp` while preserving existing signals and `col_filter_tag_slot`.
  - Added `win_studio::ui::draw_segmented()` (`nui::win32::draw_segmented()` with pure-GDI fallback using `utf8_to_wide_kbd()`) and rendered the Collections filter bar in `apps/win-studio/main.hpp` while preserving `chip_rc` hit-test geometry.

- **Shared `nui` `Callout` Token Security Note in `nbase-studio` (`apps/studio_cli.hpp`, `apps/linux-studio/`, `apps/win-studio/`, `tests/test_studio_cli.cpp`)**:
  - Added `StudioCalloutCopy` and `format_token_callout()` in `apps/studio_cli.hpp` (tested via `test_format_token_callout()` in `nbase_studio_cli_suite`) returning `"ok"` guidance when an API token is configured and `"warn"` guidance when unset.
  - Added `linux_studio::ui::make_callout()` (`nui::gtk3::make_callout()` with GTK3 fallback) inside the `TOKEN & SECRET` card on the Configuration tab.
  - Added `win_studio::ui::draw_callout()` (`nui::win32::draw_callout()` with pure-GDI fallback using `utf8_to_wide_kbd()`) rendered in the open space below the Configuration tab `cURL Quickstart` section when viewport height allows without overlapping other controls.

- **Shared `nui` `Timeline` Overview Activity in `nbase-studio` (`apps/studio_cli.hpp`, `apps/linux-studio/`, `apps/win-studio/`, `tests/test_studio_cli.cpp`)**:
  - Added `StudioTimelineEntry` and `build_studio_timeline()` in `apps/studio_cli.hpp` (tested via `test_build_studio_timeline()` in `nbase_studio_cli_suite`) returning 3 concise activity milestones (`HTTP Service`, `Active Collection`, `Updater`) with semantic tones.
  - Added `linux_studio::ui::make_timeline()` / `ui::set_timeline()` (`nui::gtk3::make_timeline()` with GTK3 fallback) and a live `ov_timeline_slot` card (`RECENT ACTIVITY`) in Overview refreshed on stats update.
  - Added `win_studio::ui::draw_timeline()` (`nui::win32::draw_timeline()` with pure-GDI fallback using `utf8_to_wide_kbd()` and compact mode for short viewports) rendered cleanly below the Overview alert banner without overlapping other controls.

- **Shared `nui` `Avatar` Active Collection Indicator in `nbase-studio` (`apps/studio_cli.hpp`, `apps/linux-studio/`, `apps/win-studio/`, `tests/test_studio_cli.cpp`)**:
  - Added `CollectionAvatarCopy` and `format_collection_avatar()` in `apps/studio_cli.hpp` (tested via `test_format_collection_avatar()` in `nbase_studio_cli_suite`) producing collection label, uppercase initials, and semantic tone (`"ok"` when active else `"neutral"`).
  - Added `linux_studio::ui::make_avatar()` / `ui::set_avatar()` (`nui::gtk3::make_avatar()` with GTK3 fallback) and a live `ov_col_avatar_slot` in the Overview card header updated on refresh and collection switch.
  - Added `win_studio::ui::draw_avatar()` (`nui::win32::draw_avatar()` with pure-GDI `Ellipse` fallback using `utf8_to_wide_kbd()`) rendered cleanly beside the `SERVICE RUNNING` badge in the Win32 Studio header without overlap.

- **Shared `nui` `Tag` Collection Filter Indicator in `nbase-studio` (`apps/studio_cli.hpp`, `apps/linux-studio/`, `apps/win-studio/`, `tests/test_studio_cli.cpp`)**:
  - Added `CollectionFilterTagCopy` and `format_collection_filter_tag()` in `apps/studio_cli.hpp` (tested via `test_format_collection_filter_tag()` in `nbase_studio_cli_suite`) mapping `CollectionFilterMode` and counts to semantic labels and tones (`All: V/T`, `Vector: V/T`, `Table: V/T`).
  - Added `linux_studio::ui::make_tag()` / `ui::set_tag()` (`nui::gtk3::make_tag()` with GTK fallback) and a live `col_filter_tag_slot` inside the Collections toolbar synced in `sync_filter_chips()`.
  - Added `win_studio::ui::draw_tag()` (`nui::win32::draw_tag()` with pure-GDI `RoundRect` fallback using `utf8_to_wide_kbd()`) displaying the active filter tag pill on the Collections tab.

- **Shared `nui` `CopyButton` Integration in `nbase-studio` (`apps/studio_cli.hpp`, `apps/linux-studio/`, `apps/win-studio/`, `tests/test_studio_cli.cpp`)**:
  - Added `format_copy_button_label()` in `apps/studio_cli.hpp` (tested via `test_format_copy_button_label()` in `nbase_studio_cli_suite`) unifying idle/copied button labels across Linux and Win32 Studios.
  - Added `linux_studio::ui::make_copy_button()` and `ui::set_copy_button_text()` (`nui::gtk3::make_copy_button()` with GTK clipboard/timer fallback and destroy-time timer cleanup), wired into `show_info_dialog()` and Config tab buttons (`Copy cURL`, `Copy`, `Copy URL`) with live token/cURL text sync inside `refresh_curl_preview()`.
  - Added `win_studio::ui::draw_copy_button()` (`nui::win32::draw_copy_button()` with pure-GDI `RoundRect` fallback) for `ID_BTN_CFG_COPY_CURL`, `ID_BTN_CFG_COPY_TOK`, and `ID_BTN_CFG_COPY_URL` driven by a `1500ms` confirmation timer (`ID_TIMER_COPY_FEEDBACK`).

- **Shared `nui` Keyboard Shortcut (`Kbd`) Hints & Accelerators in `nbase-studio` (`apps/studio_cli.hpp`, `apps/linux-studio/`, `apps/win-studio/`, `tests/test_studio_cli.cpp`)**:
  - Added `StudioShortcutAction`, `StudioShortcutHint`, `studio_shortcut_hints()`, `resolve_studio_shortcut()`, and `shortcut_target_tab()` in `apps/studio_cli.hpp` (tested via `test_studio_shortcuts()` in `nbase_studio_cli_suite`) supporting `Ctrl+1..5` (switch tabs), `Ctrl+R` / `F5` (refresh active tab), `Ctrl+F` (jump to Search tab and focus query input), and `Ctrl+D` (toggle Light/Dark theme).
  - Added `linux_studio::ui::make_kbd_group()` (`nui::gtk3::make_kbd_group()` with GTK label fallback), `refresh_active_tab()`, right-aligned shortcut hints on the breadcrumb row, and `"key-press-event"` handling in `apps/linux-studio/main.hpp`.
  - Added `win_studio::ui::measure_kbd_group_width()` and `win_studio::ui::draw_kbd()` (`nui::win32::draw_kbd()` with pure-GDI `RoundRect` fallback), non-overlapping right-aligned shortcut hints beside tab subtitles, `refresh_active_tab()`, shared `apply_theme_toggle()`, and global `WM_KEYDOWN` shortcut dispatch in `apps/win-studio/main.hpp`.

- **Shared `nui` Activity Spinners in `nbase-studio` (`apps/studio_cli.hpp`, `apps/linux-studio/`, `apps/win-studio/`, `tests/test_studio_cli.cpp`)**:
  - Added `StudioSpinnerState` and `format_activity_spinner()` in `apps/studio_cli.hpp` (tested via `test_activity_spinner()` in `nbase_studio_cli_suite`) unifying initial-load and GitHub Release check/SHA-256 verification status labels across Linux and Win32 Studios.
  - Added `linux_studio::ui::make_spinner()` / `set_spinner()` (`nui::gtk3::make_spinner()` with `GtkSpinner`/`GtkLabel` fallback), upgrading the startup splash spinner and showing a live busy spinner inside Overview Card 3 during update checks.
  - Added `win_studio::ui::draw_spinner()` (`nui::win32::draw_spinner()` with GDI `Arc` fallback) driven by `ID_TIMER_SPINNER` (80 ms, automatically stopped when idle) in Overview Card 3 header during update checks and above initial loading skeletons.

- **Shared `nui` Update Stepper in `nbase-studio` Overview (`apps/studio_cli.hpp`, `apps/linux-studio/`, `apps/win-studio/`, `tests/test_studio_cli.cpp`)**:
  - Added `StudioUpdateStepper` and `format_update_stepper()` in `apps/studio_cli.hpp` (tested via `test_update_stepper()` in `nbase_studio_cli_suite`) mapping update states (`not_checked`, `checking`, `update_available`, `up_to_date`, `error`) to 3 steps (`Check`, `Verify SHA-256`, `Install`).
  - Added `linux_studio::ui::make_stepper()` / `set_stepper()` (`nui::gtk3::make_stepper()` with `GtkLabel` fallback) inside the Overview Updates card, refreshed on startup and check/install state changes.
  - Added `win_studio::ui::draw_stepper()` (`nui::win32::draw_stepper()` with GDI fallback) rendered cleanly inside Card 3 (`y=450..470`) without overlapping `ov_tag_edit` / `ov_upd_lbl` / buttons.
- **Shared `nui` Studio Breadcrumbs & Overview Loading Skeletons (`apps/studio_cli.hpp`, `apps/linux-studio/`, `apps/win-studio/`, `tests/test_studio_cli.cpp`)**:
  - Added `StudioBreadcrumbCopy` and `format_studio_breadcrumbs()` in `apps/studio_cli.hpp` (tested via `test_studio_breadcrumbs()` in `nbase_studio_cli_suite`).
  - Added `linux_studio::ui::make_skeleton_line()`, `make_skeleton_card()`, `make_breadcrumbs()`, and `set_breadcrumbs()` (`nui::gtk3::*` with GTK fallback), rendering live tab breadcrumbs above the page title and a loading skeleton card in Overview until initial `nbase_stats()` refresh completes.
  - Added `win_studio::ui::draw_skeleton_lines()` and `draw_breadcrumbs()` (`nui::win32::*` with GDI fallback), drawing live tab breadcrumbs between the page title and engine health dot plus Overview loading skeletons before initial stats load.
- **Table Collection HTTP Parity (`POST /api/collections/:name/rows/delete` & `POST /api/collections/:name/admin/save`) (`src/http_server.c`, `tools/generate_docs.c`, `docs/generated-http-api.md`, `tests/test_server.c`)**:
  - Extracted shared `handle_table_delete_by_pk()` helper in `src/http_server.c` and added `POST /api/collections/:name/rows/delete` (`{"pk": "..."}` JSON body for keys containing slashes or special characters) plus `POST /api/collections/:name/admin/save` parity (matching vector collections).
  - Updated `tools/generate_docs.c` and regenerated `docs/generated-http-api.md`, verified via `generate_docs --check` and expanded assertions in `tests/test_server.c`.

- **Shared `nui` Collapsible Accordion `cURL Quickstart` Section in `nbase-studio` (`apps/studio_cli.hpp`, `apps/linux-studio/`, `apps/win-studio/`, `tests/test_studio_cli.cpp`)**: Added `CurlAccordionCopy` and `format_curl_accordion_copy()` in `apps/studio_cli.hpp` (tested in `nbase_studio_cli_suite`); added `linux_studio::ui::make_accordion()` (`nui::gtk3::make_accordion()` with `gtk_expander_new()` fallback) wrapping the Configuration `cURL Quickstart` block with expand/collapse toast feedback; added `win_studio::ui::draw_accordion_header()` & `win_studio::ui::draw_code_block()` (`nui::win32::draw_accordion_header()` / `draw_code_block()` with GDI fallback, `700px` default height) and click hit-testing in `WM_LBUTTONDOWN` to toggle the live `cURL Quickstart` preview on Win32 Configuration.

## [1.35.54] - 2026-12-30

### Fixed
- **Non-Hanging VS Code Extension Updater & Extension Status Card (`editors/vscode/extension.js`, `.github/workflows/release.yml`, `tests/test_vscode_extension.js`)**: Moved the post-install `"Reload Window"` prompt outside `vscode.window.withProgress()` so the `Updating nbase-copilot` notification closes immediately after installation; added `AbortController` timeouts, `cancellable: true` progress, HTTP `res.ok` / `https://` checks, temporary `.vsix` cleanup, and single-flight locking; ensured user-clicked `"Install Update"` errors from startup checks surface cleanly instead of being suppressed; added an **Extension Update** status card inside the `nbase` sidebar panel; synchronized `.vsix` packaging version from `project.conf` in `release.yml`; and added `nbase_vscode_ext` CTest coverage.

### Added
- **Shared `nui` Header Engine Health Status Dot Indicator in `nbase-studio` (`apps/studio_cli.hpp`, `apps/linux-studio/`, `apps/win-studio/`, `tests/test_studio_cli.cpp`)**: Added `HeaderHealthStatusCopy` and `summarize_header_health_status()` in `apps/studio_cli.hpp` (tested in `nbase_studio_cli_suite`) mapping live engine stats and `table.nbwt` WAL state via `format_overview_alert()` to header indicator tones (`"Engine Online"`, `"WAL Pending"`, `"Rebuild Advised"`, `"Compact Needed"`); added `linux_studio::ui::make_status_dot()` / `set_status_dot()` (`nui::gtk3::make_status_dot()` with GTK fallback) in the Linux Studio header and `win_studio::ui::draw_status_dot()` (`nui::win32::draw_status_dot()` with GDI fallback) across Win32 Studio tabs.
- **Shared `nui` `MMR Rerank` Switch Toggle in `nbase-studio` (`apps/studio_cli.hpp`, `apps/linux-studio/`, `apps/win-studio/`, `tests/test_studio_cli.cpp`)**: Added `format_search_mmr_toggle_status()` in `apps/studio_cli.hpp` (tested in `nbase_studio_cli_suite`); replaced the Search tab `Rerank` dropdown with an interactive `MMR Rerank` switch toggle (`ui::make_switch()` via `nui::gtk3::make_switch()` with `GtkCheckButton` fallback on Linux GTK3 and `ui::draw_switch()` via `nui::win32::draw_switch()` `BS_OWNERDRAW` button on Windows Win32).
- **Web Studio Batch Search Page (`studio-web/src/App.tsx`, `studio-web/src/components/BatchSearchPage.tsx`, `studio-web/src/lib/helpers.ts`, `studio/`, `docs/studio.md`, `README.md`)**: Added a dedicated `#batch-search` React page and sidebar entry covering `POST /api/search/batch` (JSON vector array), `POST /api/search/radius/batch` (requires `maxDistance`, `maxResults` defaults to 100), `POST /api/search/text/batch` (one query per line or JSON string array; hides engine options), and `POST /api/search/hybrid/batch` (JSON array of `{"query","text"}` objects with `alpha`/`rrfK`), with client-side validation matching server ranges (`queries`, `k`, `maxResults`, `maxDistance`, `threads`, `efSearch`, `alpha`, `rrfK`, filters), metadata/text/vector result toggles, grouped per-query results with inspect and Copy JSON actions, and an API Explorer Batch Search preset; rebuilt the `studio/` bundle.
- **Shared `nui` Collection Filter Chip Group & Live Counts in `nbase-studio` (`apps/studio_cli.hpp`, `apps/linux-studio/`, `apps/win-studio/`, `tests/test_studio_cli.cpp`)**: Added `CollectionFilterMode`, `CollectionFilterCounts`, `tally_collection_filter_counts()`, `collection_matches_filter()`, `collection_filter_chip_label()`, and `format_collection_filter_status()` in `apps/studio_cli.hpp` (tested in `nbase_studio_cli_suite`); added interactive type-filter chips (`All`, `Vector`, `Table`) with live counts via `nui::gtk3::make_chip_group()` / `set_active_chip()` on Linux GTK3 (fixing non-default table deletion when filtered to `Table`) and `nui::win32::draw_chip()` + `WM_LBUTTONDOWN` hit testing (`y=220..246`, aligned `th_rc=250..272` and `col_list=276..398`) on Windows Win32 with non-`nui` fallbacks.

## [1.35.53] - 2026-12-30

### Fixed
- **Safe `file://` URI Data-Directory Opening & Win64 Format Portability in `nbase-studio` (`apps/studio_cli.hpp`, `apps/linux-studio/components/ui.hpp`, `apps/linux-studio/tabs/config_tab.hpp`, `apps/win-studio/components/ui.hpp`, `apps/win-studio/tabs/config_tab.hpp`, `tests/test_studio_cli.cpp`)**: Added shared `is_existing_dir_path()` and RFC 8089 `path_to_file_uri()` (percent-encoding spaces/`#`/`?` and normalizing Windows drive paths while rejecting control characters and relative URIs) in `apps/studio_cli.hpp`; added `ui::open_dir()` converting verified local directories to `file://` URIs before invoking `nui::gtk3::open_url_safe()` on Linux GTK3 and using verified `"explore"` launches in Win32 `Config`, replaced `%zu` with `%llu` in `win-studio/tabs/config_tab.hpp`, and added `test_dir_and_file_uri_helpers()` in `nbase_studio_cli_suite`.
- **GitHub Pages `Docs` Workflow Artifact Race Hardening (`.github/workflows/docs.yml`)**: Split `upload-pages-artifact@v3` into a dedicated `build-pages` job before `deploy`, switched `concurrency.cancel-in-progress` to `true`, and scoped the artifact name to `github-pages-${{ github.run_id }}-${{ github.run_attempt }}` to eliminate intermittent `0` / duplicate `github-pages` artifact failures during reruns or back-to-back pushes.
- **Studio-to-Server Synchronized Collection Deletion (`src/nbase_internal.h`, `src/http_server.c`, `apps/studio_cli.hpp`, `apps/linux-studio/tabs/collections_tab.hpp`, `apps/win-studio/tabs/collections_tab.hpp`, `tests/test_studio_cli.cpp`, `tests/test_server.c`)**: Extracted shared `nbase_http_server_delete_collection()` inside `src/http_server.c` (reused by `DELETE /api/collections/<name>`) and added `delete_collection_ui()` + `remove_dir_recursive()` in `apps/studio_cli.hpp` so deleting a secondary vector or `dim: 0` table collection in Linux GTK3 or Win32 `nbase-studio` drains active HTTP `refcount`s, closes open `nbase_db_t`/`nbase_rel_table_t` handles held by `nbase_http_server_t`, and removes the directory cleanly without stale handles or Windows file-lock failures; expanded `nbase_studio_cli_suite` and `nbase_server_test`.

### Added
- **Warning (`NUI_TONE_WARN` / `"warn"`) Health Alert & Search Feedback in `nbase-studio` (`apps/studio_cli.hpp`, `apps/linux-studio/`, `apps/win-studio/`, `tests/test_studio_cli.cpp`)**: Updated `format_overview_health_alert()` (`Uncheckpointed Table WAL Detected` and `HNSW Graph Rebuild Advised`) to surface `"warn"` tone and added shared `search_result_tone()` (`"warn"` on zero matches, `"ok"` otherwise); extracted shared `to_nui_tone()` helpers mapping `"warn"` to `NUI_TONE_WARN` across Linux GTK3 and Windows Win32 `ui.hpp` wrappers; expanded `nbase_studio_cli_suite` unit tests.
- **Shared `nui` Clearable Search & Vector-ID Lookup Inputs (`nui::gtk3::make_search_input()` & `nui::win32::draw_search_box()`) in `nbase-studio` (`apps/studio_cli.hpp`, `apps/linux-studio/`, `apps/win-studio/`, `tests/test_studio_cli.cpp`)**: Added `StudioSearchInputCopy`, `search_tab_input_copy()`, `vectors_lookup_input_copy()`, and unified `format_search_results_status()` in `apps/studio_cli.hpp` (tested in `nbase_studio_cli_suite`); added `linux_studio::ui::make_search_input()` (`nui::gtk3::make_search_input()` with `make_input()` fallback) for Search query and Vectors ID lookup entries; added `win_studio::ui::draw_search_box()` & `make_search_edit()` framing borderless Win32 `EDIT` controls with `EM_SETCUEBANNER` placeholders, live `EN_CHANGE` invalidation, and clickable `×` clear glyphs in `WM_LBUTTONDOWN`.
- **Shared `nui` Vector Browser List Items (`nui::gtk3::make_list_item()` & `nui::win32::draw_list_item()`) in `nbase-studio` (`apps/studio_cli.hpp`, `apps/linux-studio/`, `apps/win-studio/`, `tests/test_studio_cli.cpp`)**: Added `VectorListItemCopy` and `format_vector_list_item()` in `apps/studio_cli.hpp` (tested in `nbase_studio_cli_suite`); refactored Linux GTK3 `vectors_tab::add_vector_card()` onto `format_vector_list_item()`; upgraded Win32 `vectors_tab` `ID_VEC_LIST` to `LBS_OWNERDRAWFIXED | LBS_HASSTRINGS` (`ITEM_HEIGHT = 48`) painted via `ui::draw_list_item()` (`nui::win32::draw_list_item()`) with vector preview badges and metadata subtitles, preserving non-`nui` fallbacks.
- **Shared `nui` Confirm Dialogs (`nui::gtk3::confirm_dialog()` & `nui::win32::confirm_dialog()`) in `nbase-studio` (`apps/studio_cli.hpp`, `apps/linux-studio/`, `apps/win-studio/`, `tests/test_studio_cli.cpp`)**: Added `StudioConfirmCopy`, `confirm_delete_collection_copy()`, and `confirm_delete_vector_copy()` in `apps/studio_cli.hpp` (tested in `nbase_studio_cli_suite`); added `ui::confirm_dialog()` wrappers backed by `nui::gtk3::confirm_dialog()` (with `NUI_BTN_DANGER` default-cancel protection) and `nui::win32::confirm_dialog()` (`MessageBoxW` with `MB_ICONWARNING | MB_DEFBUTTON2`, plus non-`nui` fallbacks), replacing manual `gtk_message_dialog_new` and `MessageBoxA` prompts on Collection and Vector deletions across both Linux GTK3 and Win32 `nbase-studio`.
- **Shared `nui` Vectors Browser Pagination (`nui::gtk3::make_pagination()` & `nui::win32::draw_pagination()`) in `nbase-studio` (`apps/studio_cli.hpp`, `apps/linux-studio/`, `apps/win-studio/`, `tests/test_studio_cli.cpp`)**: Added `StudioPageCopy` and `format_studio_pagination()` helpers in `apps/studio_cli.hpp` (tested in `nbase_studio_cli_suite`); added `linux_studio::ui::make_pagination()` (`nui::gtk3::make_pagination()`) rendering an interactive `Page X of Y (first-last of total)` bar with sensitivity-aware `Prev`/`Next` controls beneath the Vectors list; added `win_studio::ui::draw_pagination()` (`nui::win32::draw_pagination()`) and bottom pagination bar (`y=436..464`) synced with `EnableWindow` for `Prev`/`Next` buttons on Win32 Vectors tab while preserving non-`nui` fallbacks.
- **Shared `nui` Selectable List Items (`nui::gtk3::make_list_item()` & `nui::win32::draw_list_item()`) in `nbase-studio` (`apps/studio_cli.hpp`, `apps/linux-studio/`, `apps/win-studio/`, `tests/test_studio_cli.cpp`)**: Added `SearchResultItemCopy` and `format_search_result_list_item()` in `apps/studio_cli.hpp` (tested in `nbase_studio_cli_suite`); added `linux_studio::ui::make_list_item()` (`nui::gtk3::make_list_item()`) and upgraded `search_tab::add_result_card()` & `vectors_tab::add_vector_card()` to Light/Dark `.nui-list-item` rows; added `win_studio::ui::draw_list_item()` (`nui::win32::draw_list_item()`) replacing manual GDI result card painting in `search_tab::draw_item()`, preserving non-`nui` fallbacks.
- **Shared `nui` Toolbars & Section Dividers in `nbase-studio` (`apps/studio_cli.hpp`, `apps/linux-studio/`, `apps/win-studio/`, `tests/test_studio_cli.cpp`)**: Added `StudioSectionCopy` and `studio_section_copy()` in `apps/studio_cli.hpp` (tested in `nbase_studio_cli_suite`); added `linux_studio::ui::make_divider()` / `ui::make_toolbar()` (`nui::gtk3::make_divider()` / `nui::gtk3::make_toolbar()`), wrapping Collections create form, Vectors lookup bar, and Search mode bar in `.nui-toolbar` while adding `.nui-divider` section breaks on Collections and Configuration; added `win_studio::ui::draw_divider()` / `ui::draw_toolbar()` (`nui::win32::draw_divider()` / `nui::win32::draw_toolbar()`) with `make_nui_theme()` / `utf8_to_wide_local()` helpers, rendering themed action toolbars on Tabs 1–3, MCP toolbar + divider on Configuration, and list/create separation on Collections with non-`nui` fallbacks.
- **Shared `nui` Collections Data Table (`nui::gtk3::make_table_row()` & `nui::win32::draw_table_row()`) in `nbase-studio` (`apps/studio_cli.hpp`, `apps/linux-studio/`, `apps/win-studio/`, `tests/test_studio_cli.cpp`)**: Added `collections_table_columns()`, `CollectionTableCells`, and `format_collection_table_cells()` in `apps/studio_cli.hpp` (tested in `nbase_studio_cli_suite`); added `ui::make_table_row()` (`nui::gtk3::make_table_row()`) and upgraded Linux GTK3 Collections tab with a 5-column header bar and structured `nui` table rows (`COLLECTION`, `TYPE / DIM`, `RECORDS`, `STORAGE`, `STATE`); added `win_studio::ui::draw_table_header()` (`nui::win32::draw_table_row()`) rendered cleanly above `col_list` (`y=244`) on Win32 Collections tab with non-`nui` fallbacks.
- **Shared `nui` Button Variants & Danger States (`nui::win32::draw_button()` & `nui::gtk3::make_button()`) in `nbase-studio` (`apps/studio_cli.hpp`, `apps/linux-studio/`, `apps/win-studio/`, `tests/test_studio_cli.cpp`)**: Added `StudioButtonVariant`, `classify_studio_button_variant()`, and `studio_button_variant_name()` in `apps/studio_cli.hpp` (tested via `test_studio_button_variant()` in `nbase_studio_cli_suite`); upgraded `win_studio::ui::draw_owner_button()` to delegate to `nui::win32::draw_button()` (`NUI_BTN_PRIMARY`, `NUI_BTN_SECONDARY`, `NUI_BTN_DANGER` + `ODS_DISABLED` state) for delete/clear actions in `win-studio`; upgraded `linux_studio::ui::make_button()` and added `ui::make_danger_button()` backed by `nui::gtk3::make_button()` across Overview, Collections, Search, Vectors, and Config delete/clear actions; preserved non-`nui` fallbacks.
- **Web Studio Search Metric Override (`studio-web/src/App.tsx`, `studio-web/src/components/SearchPage.tsx`, `studio/`, `docs/studio.md`, `README.md`)**: Added a collection-default/override metric selector (`euclidean`, `squared_euclidean`, `cosine`, `inner_product`, `manhattan`, `chebyshev`, `hamming`) to advanced search options for vector, hybrid, and similarity search, omitting `metric` when collection default is selected and hiding it for text search.
- **Shared `nui` Tab Navigation Primitives in `nbase-studio` (`apps/studio_cli.hpp`, `apps/linux-studio/`, `apps/win-studio/`, `tests/test_studio_cli.cpp`)**: Added shared `StudioTabMeta`, `studio_tab_count()`, `studio_tab_labels()`, and `studio_tab_meta()` helpers in `apps/studio_cli.hpp` (tested via `test_studio_tab_meta()` in `nbase_studio_cli_suite`) unifying tab labels, stack keys, and page headings across Linux GTK3 and Windows Win32; added `ui::make_tabs()` / `ui::set_active_tab()` (`nui::gtk3::make_tabs()` / `set_active_tab()`) in `linux-studio` and `ui::draw_tab_button()` (`nui::win32::draw_tab_item()`) in `win-studio` with non-`nui` fallbacks.
- **Cross-Platform `nui` Overview Health Alert Banners in `nbase-studio` (`apps/studio_cli.hpp`, `apps/linux-studio/`, `apps/win-studio/`, `tests/test_studio_cli.cpp`, `tests/test_nbase_studio.cmake`)**: Added shared `OverviewAlertCopy`, `format_overview_health_alert()`, and `format_overview_alert()` helpers detecting uncheckpointed `dim: 0` table WALs, excessive vector tombstones (`Compact`), deleted HNSW nodes (`Rebuild HNSW`), empty collections, and healthy engine status; added `ui::set_alert()` (`nui::gtk3::make_alert()`) in `linux-studio` and `ui::draw_alert()` (`nui::win32::draw_alert()`) in `win-studio` (with non-`nui` fallbacks) rendered below the Overview cards; exposed additive `"overview_alert"` (`tone`, `title`, `description`) in `--dump-status` JSON; and expanded `nbase_studio_cli_suite` and `nbase_studio_smoke`.
- **Shared `nui` cURL Quickstart Code Block & Escaped Command Builder in `nbase-studio` (`apps/studio_cli.hpp`, `apps/linux-studio/`, `apps/win-studio/`, `tests/test_studio_cli.cpp`)**: Added shared `sanitize_double_quoted_shell_arg()` and `build_curl_quickstart()` helpers in `apps/studio_cli.hpp` (tested via `test_curl_quickstart()` in `nbase_studio_cli_suite`); extracted `linux_studio::ui::make_code_block()` wrapping `nui::gtk3::make_code_block()` and rendered a live-updating `cURL Quickstart` block under Configuration -> `TOKEN & SECRET` (plus updated MCP tool badge count to `32 TOOLS`); and unified Win32 `ID_BTN_CFG_COPY_CURL` and copy actions with `"ok"` toast tone feedback.
- **Shared `nui` Select & Input Primitives in `nbase-studio` (`apps/studio_cli.hpp`, `apps/linux-studio/`, `apps/win-studio/`, `tests/test_studio_cli.cpp`)**: Added shared `search_mode_options()`, `search_rerank_options()`, `collection_metric_options()`, and `option_label_at()` helpers to `apps/studio_cli.hpp` (tested via `test_select_option_tables()` in `nbase_studio_cli_suite`) and synchronized both Linux GTK3 and Win32 `nbase-studio` dropdowns against them; added `ui::make_input()` (`nui::gtk3::make_input()`) and `ui::make_select()` (`nui::gtk3::make_select()`) wrappers with non-`nui` fallbacks to `linux-studio/components/ui.hpp` and migrated all form entries and select controls across Overview, Collections, Search, Vectors, and Config tabs.
- **Shared `nui` Info Code Block Dialog & Empty Vector State in `nbase-studio` (`apps/studio_cli.hpp`, `apps/linux-studio/`, `apps/win-studio/`, `tests/test_studio_cli.cpp`)**: Added `vectors_empty_state_copy(bool lookup_missing)` helper in `apps/studio_cli.hpp` (tested in `nbase_studio_cli_suite`); upgraded `linux_studio::ui::show_info_dialog()` to use `nui::gtk3::make_code_block()` with a one-click `Copy` action and shared it with `collections::on_inspect()` alongside Vector/Search detail dialogs; and added empty-collection and lookup-miss empty states (`ui::make_empty_state()` via `gtk_list_box_set_placeholder()` on Linux GTK3 and `ui::draw_empty_state()` on Win32) to the Vectors tab across both platforms.
- **Shared `nui` Search Empty State Panels in `nbase-studio` (`apps/studio_cli.hpp`, `apps/linux-studio/`, `apps/win-studio/`, `tests/test_studio_cli.cpp`)**: Added `EmptyStateCopy` and `search_empty_state_copy()` helpers to `apps/studio_cli.hpp` (tested in `nbase_studio_cli_suite`); added `ui::make_empty_state()` (`nui::gtk3::make_empty_state()` via `gtk_list_box_set_placeholder()`) in `linux-studio` and `ui::draw_empty_state()` (`nui::win32::draw_empty_state()`) in `win-studio` (with non-`nui` fallbacks), showing idle and zero-match empty states cleanly on the Search tab alongside tone-coded search feedback.
- **Shared `nui` Toast Status Banners & Tone Badges in `nbase-studio` (`apps/studio_cli.hpp`, `apps/linux-studio/`, `apps/win-studio/`, `tests/test_studio_cli.cpp`)**: Added `status_tone_from_code()` and `action_tone()` helpers to `apps/studio_cli.hpp` (tested in `nbase_studio_cli_suite`); added `ui::make_badge_tone()`, `ui::make_neutral_badge()`, and `ui::set_toast()` (`nui::gtk3::make_toast()`) in `linux-studio` and `ui::draw_badge_tone()` / `ui::draw_toast()` (`nui::win32::draw_toast()`) in `win-studio` (with non-`nui` fallbacks), upgrading footer status bars and Overview actions to tone-coded toast feedback across both platforms.
- **`table-export` & `table-import` NDJSON Commands and Export I/O Checks in `nbase-cli` (`apps/nbase_cli.c`, `docs/generated-cli.md`, `tests/test_cli_c.c`)**: Added offline `dim: 0` table NDJSON export (`table-export <dir> [file.ndjson|-] [--filter <json>] [--sort-by <key>] [--desc]`) and import (`table-import <dir> <file.ndjson|-> [--if-absent] [--replace]`) commands compatible with `nbase-studio` NDJSON exports (`pk`, `fields`, `ttl_sec`/`expires_at_ms`, skipping already-expired records and checkpointing imported rows); added directory-output rejection plus `ferror()`/`fclose()`/`fflush()` I/O checks across `export` and `table-export`; regenerated `docs/generated-cli.md` (`generate_docs --check`); and expanded `test_cli_table_workflow()` in `cli_suite`.
- **Shared `nui` Key-Value Grid Integration in `nbase-studio` Overview (`apps/studio_cli.hpp`, `apps/linux-studio/`, `apps/win-studio/`, `tests/test_studio_cli.cpp`)**: Extracted `OverviewKvStrings` and `format_overview_kv()` into `apps/studio_cli.hpp` (tested in `nbase_studio_cli_suite`); replaced manual Overview latency boxes on Linux GTK3 with `ui::make_kv_item()` (`nui::gtk3::make_kv_item()`) and upgraded Win32 Overview from plain text to 3 themed `ui::draw_kv_item()` (`nui::win32::draw_kv_item()`) cards with non-`nui` fallback.
- **Shared `nui` Progress Bars, Buttons & Overview Rate Helpers in `nbase-studio` (`apps/studio_cli.hpp`, `apps/linux-studio/`, `apps/win-studio/`, `tests/test_studio_cli.cpp`)**: Extracted `compute_overview_rates()` into `apps/studio_cli.hpp` (tested in `nbase_studio_cli_suite`); unified Overview tab `Cache Hit Rate` and `Slot Utilization` bars across Linux GTK3 (`nui::gtk3::make_progress_bar()` / `set_progress_bar()`) and Win32 GDI (`nui::win32::draw_progress_bar()` via `ui::draw_progress()`) while preserving non-`nui` fallback; and attached `.nui-card` / `nui::gtk3::make_primary_button()` / `make_secondary_button()` classes across `linux-studio`.
- **`--if-match` & `--atomic-inc` Support in `nbase-cli table-upsert` (`apps/nbase_cli.c`, `docs/generated-cli.md`, `tests/test_cli_c.c`)**: Added CAS `--if-match <json>` (validated as a single-field JSON object) and `--atomic-inc <json>` (validated numeric `int64`/`double` deltas) options to `nbase-cli table-upsert` matching HTTP `/rows/upsert` and `nbase-mcp`; regenerated `docs/generated-cli.md` via `generate_docs` and expanded `test_cli_table_workflow()` in `cli_suite`.
- **Unified `nui` Header Integration Across Linux GTK3 & Win32 `nbase-studio` (`apps/win-studio/components/ui.hpp`, `apps/win-studio/main.hpp`, `apps/win-studio/tabs/collections_tab.hpp`, `apps/linux-studio/components/ui.hpp`, `apps/linux-studio/main.hpp`, `tests/test_nbase_studio.cmake`)**: Switched `win-studio` from `nui_tokens.h` to shared `nui_win32.hpp` (`load_disk_font`, `draw_stripe`, `draw_card`, `draw_badge`, `copy_utf8_to_clipboard`, `open_url_safe`) and removed raw `ShellExecuteA` web launches; updated `linux-studio` to apply `nui::gtk3::apply_studio_theme("nbase")`, synchronize `.nui-dark` + `.nb-dark` dark mode toggling via `ui::set_dark_mode()`, reuse `nui::gtk3::make_stripe()` and `make_badge()`, and assert the `"nui"` boolean telemetry field in `nbase_studio_smoke`.
- **In-Studio MMR Diversity Search Reranking (`apps/studio_cli.hpp`, `apps/linux-studio/state.hpp`, `apps/linux-studio/tabs/search_tab.hpp`, `apps/win-studio/state.hpp`, `apps/win-studio/tabs/search_tab.hpp`, `tests/test_studio_cli.cpp`)**: Extracted shared `run_studio_search()` helper in `apps/studio_cli.hpp` unifying `BM25 Text`, `Vector (Embed)`, and `Hybrid (RRF)` execution with optional `nbase_rerank_mmr()` candidate diversification (`3*k` pool clamped to `20..100`, validating `lambda` in `0..1`); added `Rerank` (`Standard` / `Diversity (MMR)`) selector across both Linux GTK3 and Win32 `nbase-studio` Search tabs; and added `test_run_studio_search()` in `nbase_studio_cli_suite`.
- **In-Studio Collection & `dim: 0` Table NDJSON Export (`CMakeLists.txt`, `apps/studio_cli.hpp`, `apps/linux-studio/tabs/collections_tab.hpp`, `apps/win-studio/state.hpp`, `apps/win-studio/tabs/collections_tab.hpp`, `apps/linux-studio/components/ui.hpp`, `apps/linux-studio/tabs/search_tab.hpp`, `apps/win-studio/tabs/search_tab.hpp`, `tests/test_studio_cli.cpp`)**: Added shared `export_collection_ndjson_ui()` in `apps/studio_cli.hpp` exporting active `dim: 0` table rows and vector collection records (IDs, vectors, text, JSON-escaped metadata) to `.ndjson` with directory/path validation and failure cleanup; wired `Export NDJSON` (`Export` on Win32, linking `comdlg32`) save dialogs across both Linux GTK3 and Win32 `nbase-studio`, routed `linux_studio::ui::open_url()` through `nui::gtk3::open_url_safe()` when `NBASE_HAS_NUI` is set, fixed Search tab status labels for `Vector`/`Hybrid` modes, and added `test_export_collection_ndjson_ui()` in `nbase_studio_cli_suite`.
- **`nbase_create_collection`, `nbase_collection_stats` & `nbase_delete_collection` MCP Tools (`apps/nbase_mcp.c`, `docs/mcp.md`, `tests/test_nbase_mcp.cmake`, `tests/test_nbase_mcp_live.sh`)**: Added multi-collection lifecycle tools to `nbase-mcp` (32 tools total) supporting vector (`dim 1..65536` with metric and `ef_construction` bounds) and `dim: 0` table creation (`POST /api/collections`), per-collection stats (`GET /api/collections/<name>/stats`), and safe non-default deletion (`DELETE /api/collections/<name>`); updated `docs/mcp.md` and expanded `nbase_mcp_smoke` + `nbase_mcp_live` (`38/38` live calls).
- **In-Studio Collection & `dim: 0` Table Row Preview (`Inspect`, `apps/studio_cli.hpp`, `apps/linux-studio/tabs/collections_tab.hpp`, `apps/win-studio/state.hpp`, `apps/win-studio/tabs/collections_tab.hpp`, `tests/test_studio_cli.cpp`)**: Added shared `preview_table_collection_dir()` and `inspect_collection_ui()` helpers formatting `dim: 0` table stats and typed row previews (`str`/`i64`/`f64`/`bool` + TTL) alongside vector collection stats; wired an **`Inspect`** action button into the Collections tab on both Linux GTK3 (scrollable monospace `GtkDialog`) and Win32 `nbase-studio`; and expanded `nbase_studio_cli_suite` with `test_preview_table_and_inspect_collection()`.
- **`nbase_table_checkpoint` & `nbase_table_compact` MCP Tools (`apps/nbase_mcp.c`, `docs/mcp.md`, `tests/test_nbase_mcp.cmake`, `tests/test_nbase_mcp_live.sh`)**: Added `nbase_table_checkpoint` (`POST /api/collections/<table>/admin/checkpoint`) and `nbase_table_compact` (`POST /api/collections/<table>/admin/compact`) to complete `dim: 0` table maintenance in `nbase-mcp` (29 tools), refactoring shared table-admin route dispatch into `dispatch_table_action()`, updating `docs/mcp.md`, and expanding `nbase_mcp_smoke` and `nbase_mcp_live` (`34/34` live calls).
- **In-Studio `dim: 0` Table & Active Collection Maintenance (`apps/studio_cli.hpp`, `apps/linux-studio/tabs/collections_tab.hpp`, `apps/win-studio/state.hpp`, `apps/win-studio/tabs/collections_tab.hpp`, `tests/test_studio_cli.cpp`)**: Added shared `maintain_table_collection_dir()` (`nbase_rel_table_sweep_expired` + `compact` + `checkpoint` + `stats`) and `maintain_collection_ui()` helpers to `apps/studio_cli.hpp` (coordinating with in-process `nbase_http_server_maintain()` when running); added `Maintain` action button to the Collections tab on both Linux GTK3 and Win32 `nbase-studio`; and expanded `nbase_studio_cli_suite` with `test_maintain_table_collection_dir()`.
- **Per-Collection JSON Telemetry, `table.nbwt` WAL Tracking & Orphan Cleanup in `nbase-studio` (`apps/studio_cli.hpp`, `apps/linux-studio/tabs/collections_tab.hpp`, `apps/win-studio/tabs/collections_tab.hpp`, `tests/test_studio_cli.cpp`, `tests/test_nbase_studio.cmake`)**: Extended `RelTableHeaderInfo` and `DataDirSummary` (`snapshot_bytes`, `wal_bytes`, `table_wal_bytes`, sorted `collections` entries) so `--dump-status` emits `"table_wal_bytes"` and the full `"collections"` array; updated both Linux GTK3 and Win32 Studios' Collections tabs to display `KB`/`MB` formatting via `format_size_human()` and `[+WAL]` indicators for uncheckpointed `dim: 0` tables; cleaned up freshly created empty collection directories on initialization failure in `create_collection_dir()`, and expanded `test_studio_cli.cpp` and `test_nbase_studio.cmake`.
- **Multi-Collection `--collection <name>`, `--version` & Atomic Manifest Guard in `nbase-backup` (`tools/nbase_backup.c`, `tests/test_backup_c.c`)**: Added `--collection <name>` (`[A-Za-z0-9_-]{1,64}`) routing across `backup` and `restore` (`/api/collections/<name>/{stats,vectors/export,vectors/import}`), `--version`/`--help` CLI flags, explicit rejection of `dim: 0` `table` collections (`EXIT_INVALID_DATA`), `"collection"` tracking and atomic `.manifest.json.tmp` → `nbase_rename_replace()` writes (cleaning up orphaned `.ndjson` on I/O failure), and `test_backup_multi_collection_and_cli()` in `docker_backup_suite`.
- **`dim: 0` Table Collection Creation & Selection Guard in `nbase-studio` (`apps/studio_cli.hpp`, `apps/linux-studio/tabs/collections_tab.hpp`, `apps/win-studio/tabs/collections_tab.hpp`, `tests/test_studio_cli.cpp`, `CMakeLists.txt`)**: Extracted shared `create_collection_dir()` into `apps/studio_cli.hpp` enabling both Linux GTK3 and Windows Win32 `nbase-studio` Collections tabs to create `dim: 0` table collections (`nbase_rel_table_open`/`close`) alongside vector collections with strict `[A-Za-z0-9_-]{1,64}` name, dimension (`0..65536`), and duplicate checks; added table-collection guard in `on_switch()` / `ID_BTN_COL_SWITCH` and unit tests (`test_create_collection_dir()`) in `nbase_studio_cli_suite`.
- **`nbase-studio` CLI Parity, `--dump-status` Probe, `dim: 0` Table Detection & Smoke Tests (`apps/studio_cli.hpp`, `apps/linux-studio/`, `apps/win-studio/`, `tests/test_studio_cli.cpp`, `tests/test_nbase_studio.cmake`, `CMakeLists.txt`)**: Added shared C++17 `apps/studio_cli.hpp` providing strict `--port <1..65535>`, `--dim <1..65536>`, `--data-dir <path>`, `--version`, `--help`, and headless JSON `--dump-status` probes across both Linux GTK3 and Windows Win32 `nbase-studio` binaries; updated `collections_tab.hpp` on both platforms to inspect `table.nbt`/`table.nbwt` headers and display `dim: 0` table collections cleanly, and added `nbase_studio_cli_suite` + `nbase_studio_smoke` CTests.
- **`dim: 0` Table Collection Commands in `nbase-cli` (`apps/nbase_cli.c`, `docs/generated-cli.md`, `tests/test_cli_c.c`)**: Added offline `dim: 0` table lifecycle commands (`table-init`, `table-upsert` with `--ttl`/`--if-absent`/`--replace`, `table-get`, `table-delete`, `table-query` with `--filter`/`--sort-by`/`--desc`/`--limit`/`--offset`, `table-stats`, `table-sweep`, `table-compact`, `table-checkpoint`), reusing `cli_parse_meta_obj()`, `cli_parse_meta_filter_json()`, and `cli_meta_cb()` with strict directory/bounds validation; regenerated `docs/generated-cli.md` via `generate_docs` and added `test_cli_table_workflow()` in `cli_suite`.
- **`dim: 0` Table Collections & Rows API Support in `nbase-mcp` (`apps/nbase_mcp.c`, `docs/mcp.md`, `tests/test_nbase_mcp.cmake`, `tests/test_nbase_mcp_live.sh`)**: Added 7 pure-C11 MCP tools (`nbase_create_table`, `nbase_upsert_row`, `nbase_get_row`, `nbase_delete_row`, `nbase_query_rows`, `nbase_table_stats`, and `nbase_sweep_rows`) plus top-level object-scoped JSON argument parsing (`find_json_top_value()`, avoiding key collisions with nested `fields`/`filter` payloads), RFC 3986 primary-key percent-encoding (`url_encode_component()`), strict collection-name/limit/boolean/TTL validation, and MinGW-w64 `%llu` `Content-Length` formatting; updated `docs/mcp.md` (27 tools), `nbase_mcp_smoke`, and `nbase_mcp_live` (`32/32` live calls including CAS `if_match`, `atomic_inc`, `ttl_sec`, `sort_by`, and percent-encoded `pk`).
- **.NET SDK Support for `dim: 0` Table Collections & Rows API (`sdk/dotnet/NBase/`, `sdk/dotnet/NBase.Tests/`)**: Added `CreateCollectionWithKindAsync()`, `CreateTableAsync()`, `EnsureTableAsync()`, `UpsertRowAsync()`, `GetRowAsync()`, `DeleteRowAsync()`, `ListRowsAsync()`, `QueryRowsAsync()`, `SweepExpiredAsync()`, `RowIfMatch`/`UpsertRowOptions`/`ListRowsOptions`/`QueryRowsOptions` models, and strict client-side validation with expanded unit tests (`10/10` passing), completing 4/4 SDK parity across Node.js, Python, Rust, and .NET.
- **Rust SDK Support for `dim: 0` Table Collections & Rows API (`sdk/rust/src/`, `sdk/rust/tests/client.rs`)**: Added `create_collection_with_kind()`, `create_table()`, `ensure_table()`, `upsert_row()`, `get_row()`, `delete_row()`, `list_rows()`, `query_rows()`, `sweep_expired()`, typed `RowIfMatch`/`UpsertRowOptions`/`ListRowsOptions`/`QueryRowsOptions` builders, RFC 3986 primary-key/query percent-encoding, and strict client-side validation with expanded unit tests (`12/12` + doctest passing).
- **WAL Failure Guard Test for `nbase_rel_table_upsert()` & `nbase_rel_table_delete()` (`tests/test_rel_table.c`)**: Reused `nbase_rel_table_test_set_wal_append_fail()` to add `test_rel_table_upsert_delete_wal_failure()`, verifying that insert, update, and delete fail cleanly with `NBASE_ERR_IO`, leave in-memory rows, `active_rows`, `tombstones`, and `table.nbwt` untouched, and recover cleanly once WAL appends succeed again.
- **WAL Failure Guard Test for `nbase_rel_table_sweep_expired()` (`src/rel_table.h`, `src/rel_table.c`, `tests/test_rel_table.c`)**: Added thread-local internal test hook `nbase_rel_table_test_set_wal_append_fail()` (no public ABI change) and `test_rel_table_sweep_preserves_rows_on_wal_failure()` verifying that `nbase_rel_table_sweep_expired()` returns `0` and preserves expired in-memory TTL row slots and `table.nbwt` when `rel_wal_append_frame()` fails, then sweeps and persists tombstones cleanly once WAL appends succeed.
- **Low-Disk Recovery Test for `nbase_rel_table_compact()` (`tests/test_rel_table.c`)**: Audited `nbase_rel_table_compact()` and `nbase_rel_table_sweep_expired()` under low-disk conditions (confirmed safe rollback/no data loss and WAL tombstone guard) and added `test_rel_table_compact_disk_headroom_guard()` verifying that failed compact snapshots return `NBASE_ERR_IO` with no leftover `table.nbt.tmp`, preserve existing `table.nbt`/`table.nbwt` and in-memory consistency, recover cleanly on reopen, and compact cleanly once disk space is restored.

### Fixed
- **Initial WAL Cleanup on Open Failure & Compact Rehash Safety (`src/rel_table.c`, `src/wal.c`, `tests/test_rel_table.c`)**: Rolled back and unlinked freshly created 0-byte/partial `table.nbwt` and `wal.nbw` files when initial header write or parent-directory `fsync` fails in `rel_open_and_replay_wal()` and `nbase_wal_open()` (preventing permanent `NBASE_ERR_CORRUPT` on subsequent reopens); extracted `rel_hash_fill_slots()` and zero-allocation fallback `rel_hash_rebuild_in_place()` so `nbase_rel_table_compact()` keeps in-memory hash slots consistent with compacted rows even if `rel_hash_rehash()` fails; added `test_rel_table_init_wal_failure_cleanup()` in `nbase_suite`.
- **Zero-Warning MinGW-w64 Win64 Compilation Across Engine, Updater, MCP & Studio (`src/agent_mcp_installer.h`, `src/nbase_updater.h`, `apps/nbase_mcp.c`)**: Guarded path buffer capacity before copy in `nbase_mcpi_resolve_command()`, bounded version-tag format specifiers (`%.31s` / `%.63s`) in `nbase_updater_check_tag()`, and switched `nbase_mcp.c` sockets to portable `nb_sock_t` (`SOCKET`/`INVALID_SOCKET` on Windows, `int`/`-1` on POSIX) so all Win64 targets (`nbase_static`, `nbased`, `nbase-cli`, `nbase-mcp`, `nbase-backup`, `nbase-studio`) compile cleanly under MinGW-w64 with `-Wall -Wextra -Wpedantic -Wshadow -Werror`.
- **`project.conf` Version Sync & `dim: 0` Table HTTP Routes in `generate_docs` (`tools/generate_docs.c`, `docs/generated-*.md`, `tests/test_server.c`)**: Updated `tools/generate_docs.c` to read `VERSION` from `project.conf` (fixing stale `vunknown` headers across `docs/generated-{c-api,http-api,cli}.md`), added the 9 `dim: 0` table collection HTTP endpoints (`/rows*`, `/stats`, `/health`, `/admin/*`) to `docs/generated-http-api.md`, regenerated `docs/generated-*.md`, and extended `test_http_server_table_collections()` with `/health` (`200`/`405`) and unsupported table-operation (`400`) checks.
- **Sidecar Manifest & Path Hardening in `nbase-backup` (`tools/nbase_backup.c`, `tests/test_backup_c.c`)**: Fail loudly in `verify_ndjson_file()` on read errors, truncated/empty (`0`-byte) or oversized (`> 16 MiB`) sidecar `.manifest.json` files, path truncation, wrong JSON types for `sha256`/`record_count`/`dim`, and negative or fractional numeric values; clean up `ndjson_path` if post-write verification fails in `cmd_backup()`, and expand `test_backup_c.c` with `test_verify_manifest_and_missing_file` covering missing `.ndjson`, corrupt/empty/mismatched manifests, and pre-restore rejection.
- **Disk-Headroom Pre-flight Guard for `nbase-backup` & WAL Checkpoint Test (`tools/nbase_backup.c`, `tests/test_wal.c`)**: Reused `nbase_check_disk_space()` inside `cmd_backup()` (`er.body_len + 1024` + `max(64 KiB, 10%)` headroom) before writing `.ndjson`/`.manifest.json` files so low-disk backups fail fast with `EXIT_IO_ERR`; added `test_wal_checkpoint_disk_headroom_guard` verifying `nbase_wal_checkpoint()` returns `NBASE_ERR_IO` under low disk headroom without creating `.tmp` files or truncating `wal.nbw`.
- **Disk-Headroom Pre-flight Guard for `dim: 0` `rel_table` Snapshots (`src/rel_table.c`, `tests/test_rel_table.c`)**: Reused `nbase_check_disk_space()` inside `rel_write_snapshot_and_truncate_wal_locked()` (exact `sizeof(rel_snap_hdr_t) + payload_sz` + `max(64 KiB, 10%)` margin) before allocating/creating `table.nbt.tmp` so low-disk checkpoints fail fast with `NBASE_ERR_IO` while keeping `table.nbt` and `table.nbwt` intact; verified by `test_rel_table_disk_headroom_guard`.
- **Disk-Headroom / `ENOSPC` Pre-flight Guard on Snapshots (`src/nbase_internal.h`, `src/store.c`, `src/nbase.c`, `tests/test_db.c`)**: Added cross-platform `nbase_check_disk_space()` (`statvfs` on POSIX, `GetDiskFreeSpaceExW` on Windows, fail-open when unavailable) and `db_estimate_snapshot_bytes()` (+64 KiB floor, +10% headroom) inside `db_save_unlocked()` so snapshot saves and WAL checkpoints fail fast with `NBASE_ERR_IO` before creating any `.tmp` files or altering existing snapshots when disk space is insufficient; added thread-local `nbase_test_set_disk_free_override()` and `test_db_disk_headroom_guard`.
- **Two-Phase Atomic Multi-File Snapshot Commit & `snapshot.man` (`src/nbase_internal.h`, `src/store.c`, `src/nbase.c`, `tests/test_db.c`)**: Upgraded `db_save_unlocked()` with `_Thread_local` deferred atomic staging (`nbase_atomic_set_defer_rename()`) and CRC32-protected `snapshot.man` (`NBMAN001` `STAGING` -> `COMMITTED` states) so I/O/`ENOSPC` failures during Phase A never overwrite existing `vectors.nbv`/`hnsw.nbi`/`meta.nbm`/`bm25.nbbm` snapshots, and mid-Phase-B crashes roll forward coherently on reopen (`reconcile_staged_snapshot()`), while switching `nbase_save()` to `pthread_rwlock_wrlock` to prevent concurrent `.tmp` collisions.
- **Crash-Durability Hardening (`fsync(parent_dir)` & Partial-Frame WAL Rollback) (`src/nbase_internal.h`, `src/store.c`, `src/wal.c`, `src/rel_table.c`, `tests/test_wal.c`, `tests/test_rel_table.c`)**: Added `nbase_fsync_parent_dir()` inside `nbase_rename_replace()` and on initial WAL file creation (`wal.nbw` / `table.nbwt`), added `nbase_rollback_fd()` so single-frame WAL appends (`wal_append_frame`, `rel_wal_append_frame`) and truncated-tail repairs cleanly `ftruncate` + `fsync` + reposition back to `start_offset` on write/`ENOSPC`/`fsync` failures instead of leaving partial frames in the active WAL, and prevented `nbase_rel_table_sweep_expired()` from dropping in-memory TTL rows if WAL tombstone persistence fails.
- **Zero-Available-RAM Classification in `nbase_mem.h` (`src/nbase_mem.h`, `tests/test_nbased_c.c`)**: Treat `available_bytes == 0` with `total_bytes > 0` (exhausted host or cgroup memory headroom) as critical low-memory pressure (`level 2`, `low_memory = true`, `cache_size = 0`, `wal_checkpoint_mb = 1`) instead of falling back to `total_bytes`; added unit, `--no-auto-memory`, and env-var (`NBASE_AUTO_MEMORY`, `NBASE_MEMORY_BUDGET_PCT`, `NBASE_WAL_CHECKPOINT_MB`, `NBASE_AUTO_COMPACT_TOMBSTONES`) validation tests in `test_nbased_c.c`.

### Added
- **HTTP `/rows/upsert` & `DELETE /rows/<pk>` WAL-Failure 500 Rollback Test (`src/rel_table.c`, `tests/test_server.c`)**: Switched `nbase_rel_table_test_set_wal_append_fail()` to C11 `atomic_bool` for race-free cross-thread TSan testing and extended `test_http_server_table_collections()` to verify `POST /rows/upsert` and `DELETE /rows/<pk>` return HTTP `500` and preserve in-memory rows (`user:fail` `404`, `user:alice` `200`) when `table.nbwt` appends fail.
- **HTTP Table `admin/checkpoint` & `admin/compact` I/O-Fault Recovery Test (`tests/test_server.c`)**: Extended `test_http_server_table_collections()` to obstruct `table.nbt.tmp`, assert HTTP `500` on both `POST /api/collections/kv_state/admin/checkpoint` and `admin/compact`, and verify clean `200` recovery once cleared.
- **Low-Disk Maintenance Test for `nbase_http_server_maintain()` (`tests/test_server.c`)**: Extended the multi-collection maintenance test to simulate low disk (`nbase_test_set_disk_free_override(true, 1024ULL)`) and verify `table.nbwt` and `wal.nbw` remain untruncated with no `.tmp` files and both collections remain readable before restoring disk headroom and confirming clean maintenance recovery.
- **Multi-Collection Auto-Maintenance (`nbased` & `http_server`, `src/nbase_internal.h`, `src/http_server.c`, `apps/nbased.c`, `tests/test_server.c`)**: Added `nbase_http_server_maintain()` invoked during `nbased`'s 60s maintenance cycle alongside the default DB so loaded `dim: 0` tables and secondary vector collections automatically sweep expired TTL rows, compact tombstones when exceeding thresholds, and checkpoint `table.nbwt`/`wal.nbw` WAL files without altering public C ABI.
- **Node.js & Python SDK Support for `dim: 0` Table Collections & Rows API (`sdk/nodejs/src/index.js`, `sdk/nodejs/types/index.d.ts`, `sdk/nodejs/test/client.test.js`, `sdk/python/nbase/client.py`, `sdk/python/tests/test_client.py`)**: Enabled `dim=0` / `kind="table"` in `createCollection`/`create_collection` and added `createTable`/`ensureTable` (`create_table`/`ensure_table`), `upsertRow`/`upsert_row` (with `ttlSec`, `ifAbsent`, `ifMatch`, `atomicInc`, `replaceAll`), `getRow`/`get_row`, `deleteRow`/`delete_row`, `listRows`/`list_rows`, `queryRows`/`query_rows`, and `sweepExpired`/`sweep_expired` with input/type validation and unit tests.
- **Unified Vectorless State/Relational Table Collections (`dim: 0`, `src/rel_table.h`, `src/rel_table.c`, `src/http_server.c`, `tests/test_rel_table.c`, `tests/test_server.c`)**: Added `dim: 0` (`"kind":"table"`) collections powered by an `O(1)` open-addressing primary-key hash index, dense row slots with tombstone reuse, crash-safe WAL (`table.nbwt`) + atomic CRC32 snapshots (`table.nbt`), native `ttl_sec` expiration with bounded sweep, `if_absent` / `if_match` CAS preconditions, `atomic_inc` counters, and `/api/collections/<name>/rows*` (`upsert`, `query`, `GET`/`DELETE /rows/<pk>`, `stats`, `admin/checkpoint`, `admin/compact`, `admin/sweep`) without altering public C ABI (`include/nbase.h`) or vector `nbv`/`nbi`/`nbw`/`nbm` formats.
- **Host/Cgroup Memory Telemetry on `GET /stats` & `GET /metrics` (`src/http_server.c`, `tests/test_server.c`)**: Expose additive `host_memory_total_bytes`, `host_memory_available_bytes`, and `host_memory_pressure` fields in `GET /stats` plus `nbase_host_memory_total_bytes`, `nbase_host_memory_available_bytes`, and `nbase_host_memory_pressure` gauges in `GET /metrics` using `nbase_mem.h` without altering public C ABI.
- **Dynamic Runtime Memory-Pressure Adaptation in `nbased` (`src/nbase_mem.h`, `apps/nbased.c`, `tests/test_nbased_c.c`)**: Added `nbase_mem_pressure_level()` (`0`=normal `>=256 MiB`, `1`=elevated `128..255 MiB`, `2`=critical `<128 MiB`) and periodic live `nbase_mem_probe()` inside `nbased`'s 60s maintenance tick to dynamically resize the query cache (`nbase_cache_configure()`) and tighten auto-checkpoint (`256 KiB` / `64 KiB`) and auto-compact (`100` / `10` tombstones) thresholds under memory pressure when not explicitly overridden.
- **Built-In WAL Auto-Checkpoint & Tombstone Auto-Compact in `nbased` (`src/nbase_mem.h`, `apps/nbased.c`, `tests/test_nbased_c.c`, `docs/generated-cli.md`)**: Check WAL size and tombstone count every 60s inside `nbased`'s main loop and invoke `nbase_wal_checkpoint()` / `nbase_compact()` directly in-process without external monitors; added `--wal-checkpoint-mb <0..1024>` (`NBASE_WAL_CHECKPOINT_MB`, auto `1 MiB` when `<512 MiB` RAM else `4 MiB`) and `--auto-compact-tombstones <n>` (`NBASE_AUTO_COMPACT_TOMBSTONES`, auto `500` when `<512 MiB` RAM else `1000`).
- **Server-Aware RAM Auto-Tuning for `nbased` (`src/nbase_mem.h`, `apps/nbased.c`, `tests/test_nbased_c.c`, `CMakeLists.txt`)**: Added pure C11 cross-platform memory probing (`/proc/meminfo` + cgroup v2/v1 limits on Linux, `GlobalMemoryStatusEx` on Windows, `sysctl`/`host_statistics64` on macOS) and proportional auto-tuning for unspecified `cache_size` (scaled down for high-dim vectors), `max_active_collections`, `max_body_bytes`, and `max_response_bytes`, configurable via `--auto-memory`, `--no-auto-memory`, `--memory-budget-pct <5..90>` (`NBASE_AUTO_MEMORY`, `NBASE_MEMORY_BUDGET_PCT`).
- **JSON Surrogate Pair & Control-Escape Round-Trip Test (`tests/test_json.c`)**: Added `test_json_surrogate_and_roundtrip_escapes` verifying UTF-16 surrogate pair decoding (`\uD83D\uDE80`), `\u1EBF`/`\u1EC7` Vietnamese UTF-8 escapes, lone/unpaired surrogate rejections, `NULL` `nbase_sbuf_append_json_str()` handling, and control-character (`\b\f\n\r\t\x01\x1f`) encode/parse round-trips.
- **CLI Maintenance Lifecycle Test (`tests/test_cli_c.c`, `tests/test_nbased_c.c`)**: Added `test_cli_compact_checkpoint_and_rebuild_lifecycle` covering tombstone compaction (`tombstones` and `total_slots` shrink), WAL checkpoint truncation (`wal.nbw` == 64 bytes), `rebuild --threads 2 --ef-construction 128`, metadata/text/search integrity, and invalid argument handling; added `test_cli_ef_construction_bounds` covering `init`/`rebuild` rejection of `0`, `100001`, non-numeric, negative, and missing `--ef-construction` values plus lower-bound `1`; added `test_nbased_invalid_flags` covering `nbased` rejection of invalid/missing `--ef-construction`, `--port 70000`, and `--workers 0`.
- **Partitioned DB `ef_construction` Configuration (`include/nbase.h`, `include/nbase.hpp`, `src/partitioned.c`, `tests/test_partitioned.c`, `tests/test_cpp.cpp`)**: Added `nbase_pdb_rebuild_hnsw_ex(pdb, num_threads, ef_construction)` and `nbase_pdb_hnsw_ef_construction(pdb)` (plus C++17 `PartitionedDatabase::rebuild_hnsw_ex()` / `hnsw_ef_construction()`), updating `pdb->cfg.hnsw_ef_construction` across existing, newly rolled-over, and persisted `manifest.nbp` partitions (verified across 1-thread, 2-thread, and 4-thread rebuilds and reopens) without modifying binary formats or ABI.
- **Flexible HNSW `ef_construction` Configuration (`include/nbase.h`, `include/nbase.hpp`, `src/nbase.c`, `src/http_server.c`, `apps/nbased.c`, `apps/nbase_cli.c`, `tests/`)**: Added `nbase_rebuild_hnsw_ex(db, num_threads, ef_construction)` and `nbase_hnsw_ef_construction(db)` (plus C++17 `Database::rebuild_hnsw_ex()` / `hnsw_ef_construction()`) without breaking ABI or binary formats; exposed `efConstruction` (`1..100000`) on `POST /api/collections` and `POST /api/admin/rebuild`, `hnsw_ef_construction` in `GET /stats` and `nbase-cli info`, and `--ef-construction` (`NBASE_HNSW_EF_CONSTRUCTION`) on `nbased` and `nbase-cli` (`init` / `rebuild`), with unit and integration tests across `test_hnsw.c`, `test_cpp.cpp`, `test_server.c` (including `ef_construction`/`num_threads` snake-case aliases, `100001`/`65` upper-bound rejections, and empty `{}` rebuild preservation), `test_cli_c.c`, and `test_nbased_c.c`.
- **Background Secondary-Collection HNSW Rebuild Server Test (`tests/test_server.c`)**: Added `test_http_server_secondary_collection_fast_wal_bg_rebuild` verifying that `coll_load_existing()` opens a secondary collection with `>= 4 MiB` of uncheckpointed WAL quickly via `nbase_open_wal_fast()`, `bg_rebuild_loop` rebuilds HNSW to full `hnsw_active_nodes` on the background thread while `/api/collections/sec/stats` and HNSW search serve cleanly, and `nbase_http_server_stop()` joins without leaks or races.
- **Multi-Collection Parity Across All 4 SDKs (`sdk/nodejs`, `sdk/python`, `sdk/rust`, `sdk/dotnet`)**: Standardized strict `[A-Za-z0-9_-]{1,64}` collection name validation, metric validation, non-negative `cacheSize` checks, client-side guard preventing deletion of `"default"`, and added `collectionExists` / `collection_exists` / `CollectionExistsAsync` and `ensureCollection` / `ensure_collection` / `EnsureCollectionAsync` helpers (returning `false`/creating only on HTTP `404` and rethrowing all other errors) with expanded unit tests across all 4 SDK suites (`Node.js 5/5`, `Python 5/5`, `Rust 11/11`, `.NET 9/9`).
- **Fast WAL Startup & Stage Callback Tests (`tests/test_wal.c`)**: Added `test_wal_open_fast_deferred_hnsw_and_stage_cb` verifying `nbase_set_startup_stage_cb()` WAL replay stage notifications (`2/4`), `nbase_open_wal_fast()` fast path (`< 4 MiB` WAL skips defer) and `>= 4 MiB` WAL deferred-HNSW behavior (`needs_rebuild == true` while exact search succeeds immediately), and post-`nbase_rebuild_hnsw_mt()` + `nbase_wal_checkpoint()` clean reopen (`needs_rebuild == false` with full ANN search).
- **Web Studio Search Reranking (`studio-web/src/App.tsx`, `studio-web/src/components/SearchPage.tsx`, `studio-web/src/lib/helpers.ts`, `studio/`)**: Added vector-search-only reranking methods (`standard`, `diversity`, `weighted`) with client-side validated `rerankLambda` (0..1, blank omitted) and `rerankWeights` (non-empty JSON object of up to 1,024 finite numeric fields); Off and non-vector modes hide the controls and omit all rerank fields, and invalid inputs are rejected before requesting.
- **Web Studio Advanced Search Options (`studio-web/src/App.tsx`, `studio-web/src/components/SearchPage.tsx`, `studio-web/src/lib/helpers.ts`, `studio/`, `src/studio_assets.gen.h`)**: Added engine mode (`auto`/`exact`/`hnsw`), optional `efSearch` (validated integer 1..100,000), `skipCache`, and hybrid `rrfK` (validated finite number > 0) to vector, hybrid, and similarity searches; text search hides and omits these fields, blank optional fields are omitted, and invalid values are rejected before sending.
- **Pure C11 MCP Server & Agent Memory (`apps/nbase_mcp.c`, `docs/agent-memory.md`, `docs/mcp.md`, `tests/test_nbase_mcp.cmake`, `tests/test_nbase_mcp_live.sh`)**: Added zero-dependency stdio JSON-RPC `2024-11-05` MCP server (`nbase-mcp`) exposing 17 tools (`nbase_health`, `nbase_stats`, `nbase_count`, `nbase_list_vectors`, `nbase_remember`, `nbase_recall`, `nbase_list_memories`, `nbase_search_text`, `nbase_search_vector`, `nbase_search_hybrid`, `nbase_get_related`, `nbase_get_vector`, `nbase_delete_vector`, `nbase_save`, `nbase_compact`, `nbase_checkpoint`, `nbase_rebuild_hnsw`), cross-platform smoke test (`nbase_mcp_smoke`), live integration test (`nbase_mcp_live`, 16/16 calls), CPack/NSIS packaging with auto-generated `mcp.json` & PE VersionInfo, and Agent Memory / coding-agent integration docs.
- **Multilingual BM25 Tokenizer (`src/bm25.c`, `tests/test_wiki_search.c`)**: Added pure C11 UTF-8 decoder/encoder with Unicode case folding (Latin-1/Ext-A/Vietnamese `Đ→đ` & `U+1EA0..U+1EF9`, Cyrillic, Greek `ς→σ`), CJK/fullwidth punctuation stripping, CJK/Hangul unigram tokenization, and Thai 3-codepoint overlapping n-grams (`14/14` Top-1 across 12 languages; verified on 1,200 real Hugging Face Wikipedia articles with `Recall@5=98.6%` at `0.92 ms/query`).
- **Bilingual Wiki Search Suite (`tests/test_wiki_search.c`)**: Added pure C11 EN/VI Wikipedia search & multi-precision test suite (32 articles; Recall@5 `FP32=1.000`, `SQ8=0.980`, `BQ=0.480`).
- **Hugging Face Wikipedia Benchmark (`tools/nbase_hf_bench.c`)**: Added pure C11 benchmark pulling real Wikipedia datasets & calling Ollama/Docker Model Runner OpenAI-compatible `/embeddings` with UTF-8 safe truncation and live progress output.
- **Linux Studio Vector Card List (`apps/linux-studio/`)**: Upgraded the Vectors tab to a full-width card list matching Web Studio (ID, vector preview badge, UTF-8 text preview, metadata summary, double-click detail dialog).
- **Overview KPIs & Index Stats (`apps/linux-studio/`, `apps/win-studio/`)**: Matched the Overview tab on both Linux GTK3 and Win32 Native Studios to Web Studio (4 KPI stat cards, `HNSW Nodes`/`HNSW Deleted`/`Cache Capacity`, Cache Hit Rate & Slot Utilization progress bars).
- **GitHub Pages Landing & Docs (`docs/index.html`, `docs/docs.html`, `docs/fonts/`)**: Added a zero-dependency Light/Dark landing page matching `nflow v2.0`, rewrote `docs/docs.html` as a zero-dependency inline Markdown viewer (no Docsify, no CDN), and bundled offline `Prompt` fonts.

### Changed
- **Shared `nui` Design System Integration (`CMakeLists.txt`, `apps/linux-studio/components/ui.hpp`, `apps/win-studio/`)**: Auto-detect sibling `../nui/include` (or `NBASE_NUI_INCLUDE_DIR`) when building `nbase-studio`; reuse `nui::gtk3::register_disk_fonts("nbase")` on Linux GTK3 and `nui_tokens.h` (`nui_palette_light()` / `nui_palette_dark()`) on Win32 while keeping standalone fallbacks intact for isolated CI builds; synced both Linux and Win32 Studio primary/accent/surface-muted tokens (`#0369a1` dark / `#0b3c78` light, `surface_muted` `#0f172a` / `#f8fafc`, keeping `Theme::navy` `#0b3c78` for brand stripe) across Overview and Search tabs.
- **Documentation & Version Sync (`README.md`, `CONTRIBUTING.md`, `docs/`)**: Synchronized stale version references (`v1.24.0`, `v1.33.0`, `v1.35.20`) to `v1.35.52` (matching `project.conf`) and documented `nbase_open_wal_fast()`, `nbase_set_startup_stage_cb()`, `nbase_rebuild_hnsw_ex()`, `nbase_hnsw_ef_construction()`, `nbase_pdb_rebuild_hnsw_ex()`, `nbase_pdb_hnsw_ef_construction()`, and C++17 `rebuild_hnsw_ex()` / `hnsw_ef_construction()` in `README.md` and `docs/api-reference.md`.
- **Benchmarks Documentation (`docs/benchmarks.md`)**: Recorded live Hugging Face Wikipedia multi-precision Recall@k results (200×384d MiniLM and EN/VI 1024d `qwen3-embedding:0.6b`).

### Fixed
- **Empty-Collection Verify, Regular-File Guard & `--json` Output in `nbase-backup` (`tools/nbase_backup.c`, `tests/test_backup_c.c`)**: Fixed `verify_ndjson_file()` rejecting valid `0`-record vector backups whose `.manifest.json` records `"dim": <N>` (`N > 0`), fixed the missing closing `)` in `Restore OK ... (collection=<name>)`, added `is_regular_file_path()` directory guards and empty `--api-key` rejections, added `--json` output mode across `backup`, `verify`, and `restore`, and expanded `docker_backup_suite` in `test_backup_c.c`.
- **Strict Unsigned & Empty-Host Guards in `nbased` (`apps/nbased.c`, `tests/test_nbased_c.c`)**: Require leading ASCII digits in `parse_u32_arg()` so negative integers like `--cache-size -1` or `--rate-limit -5` cannot wrap to `UINT32_MAX` on 32-bit `unsigned long` platforms (Windows LLP64), and reject explicit empty `--host ""`; expanded `test_nbased_invalid_flags` across `--workers`, `--dim`, `--metric`, `--cache-size`, `--rate-limit`, `--max-active-collections`, `--max-body-bytes`, `--max-response-bytes`, `--host`, and unknown options.
- **Updater Path-Segment & Tag Truncation Guards (`src/nbase_updater.h`, `src/http_server.c`, `tests/test_server.c`)**: Rejected `..` and single-dot (`.`) owner/repo segments in `nbase_upd_valid_repo()`, `.` in `nbase_upd_valid_asset()` and `nbase_upd_valid_tag()`, allowed `https://release-assets.githubusercontent.com/` in `nbase_upd_valid_url()`, and rejected oversized `> 64`-byte `tag` parameters on `GET`/`POST /api/admin/update` with HTTP `400` instead of silent truncation; expanded offline `/api/admin/update` validation tests in `test_server.c`.
- **Harden `nbase-backup` URL Parsing & `--api-key` CLI Support (`tools/nbase_backup.c`, `tests/test_backup_c.c`)**: Replaced naive `strchr(hp, ':')` splitting in `parse_base_url()` with bracketed IPv6 literal support (`http://[::1]:1307`, formatted as `Host: [addr]:port`), strict `1..65535` numeric port validation, base-URL path suffix / control-char rejection, CRLF header-injection guards on `api_key`, and `--api-key <key>` / `--api-key=<key>` CLI option parsing alongside `NBASE_API_KEY`; expanded `test_backup_c` to cover auth enforcement, trailing slashes, invalid ports/URLs, and dangling `--api-key` handling.
- **Fix `nbase-mcp --api-key` Header & Harden URL/Escaping Guards (`apps/nbase_mcp.c`, `tests/test_nbase_mcp.cmake`, `tests/test_nbase_mcp_live.sh`)**: Fixed `nbase-mcp` sending `X-API-Key:` instead of `Authorization: Bearer <key>` required by `nbased`, updated `parse_url()` to support bracketed IPv6 (`http://[::1]:1307`) and reject empty/malformed hosts or out-of-range ports (`:0`, `:70000`), reject invalid `NBASE_URL` / `--url` / dangling `--api-key` flags, added `json_esc_exact()` (with `\b`/`\f` escaping and no-truncation checks) plus non-empty `query`/`text` guards across memory and search tools, and expanded `nbase_mcp_smoke` + `nbase_mcp_live` (24/24 including quote/backslash escaping and `--api-key` enforcement).
- **Symmetric Non-Finite Guard in Metadata Filter (`src/meta.c`, `tests/test_meta.c`)**: Guard both stored (`entry`) and query (`cond`) floating-point values with `isfinite()` in `eval_condition()`, and add `test_meta_cross_type_numeric_string_and_bool_ops` covering `INT64`/`DOUBLE` cross-comparisons, `NAN` `NE` rejection, bool `NE`/unsupported `GT`, and string lexicographic `GT`/`LT` ranges.
- **HTTP `/api/admin/update` Tag & JSON Validation (`src/http_server.c`, `tests/test_server.c`)**: Validate `tag` (`invalid release tag` -> HTTP `400`) on `GET /api/admin/update` before contacting GitHub, reject malformed JSON bodies and non-string/empty `tag` fields with HTTP `400` on `POST /api/admin/update`, and cover offline validation + `405 Method Not Allowed` in `test_server.c`.
- **Android NDK CMake Guard (`CMakeLists.txt`)**: Skip desktop GTK3/Win32 `nbase-studio` cleanly when `ANDROID` is defined (`NBASE_BUILD_DESKTOP AND NOT ANDROID`) with a status message, avoiding host `PkgConfig`/`GTK3` probes during Android NDK builds.
- **ARM64 NEON Build Guard (`src/distance.c`, `docs/deploy-android.md`)**: Wrapped the scalar fallback block in `nbase_distance_batch()` with `#if !NBASE_HAS_ARM_NEON ... #endif` (matching `nbase_distance_indexed_batch()` and `cosine_batch_scalar()`), fixing `-Wimplicit-function-declaration` when cross-compiling for Android/Linux `arm64-v8a` with NEON enabled; added LAN `--api-key` (`NBASE_API_KEY`) and `--threads 2` guidance to `docs/deploy-android.md`.
- **Web Studio Search (`studio-web/src/App.tsx`, `studio-web/src/components/SearchPage.tsx`, `studio-web/src/lib/helpers.ts`, `studio/`, `src/studio_assets.gen.h`)**: Fixed metadata filters being ignored by sending the server's `filters` field instead of `filter` across vector, text, hybrid, and similarity search; aligned `k` to the server's 1..10,000 range with pre-request validation; rejected invalid filter JSON and non-finite `maxDistance` client-side; and limited the `maxDistance` control and payload to vector and similarity modes.
- **ASan Writer Starvation (`tests/test_ivfpq.c`)**: Replaced `sched_yield()` with `nanosleep(200µs)` in `ivfpq_id_map_churn_reader`, cutting `test_ivfpq_id_map_heavy_churn_compact_and_tsan` from `16.211s` to `0.005s` and total ASan `ctest` time from `29.42s` to `8.37s`.

## [1.33.0] - 2026-12-25

### Fixed
- **IVF-PQ (`src/ivfpq.c`, `tests/test_ivfpq.c`)**: Set `PTHREAD_RWLOCK_PREFER_WRITER_NONRECURSIVE_NP` on glibc Linux and added `sched_yield()` in `ivfpq_id_map_churn_reader` to eliminate writer starvation on 2-core CI runners (`nbase_suite` dropped ~3× faster).

### Changed
- **Brand Assets (`assets/`, `docs/assets/`, `studio/`, `studio-web/public/`)**: Standardized on the minimal transparent geometric `N` mark (`nbase-transparent.svg`) with no background card; added `nbase-avatar-512.png` and `nbase-avatar-1024.png` and regenerated all PNG/ICO/favicon/embedded Studio assets.

## [1.32.0] - 2026-12-25

### Added
- **Studio-style Brand Logo (`studio-web/public/logo.svg`, `studio/logo.svg`)**: Redesigned the N2FlowJS SVG mark with corporate navy gradient, sky/red top stripe, and three smooth flowing white/sky waves matching the Service Admin Studio aesthetic; re-embedded into `src/studio_assets.gen.h`.
- **Desktop Light / Dark Theme (`apps/linux-studio/`, `apps/win-studio/`)**: Added a `Dark` / `Light` toggle button in the header of both Linux GTK3 and Win32 Native Studios (`nb-dark` CSS class on GTK3; dynamic `Theme::set_dark` brushes + `WM_CTLCOLOR*` + dark search cards on Win32).
- **Native Desktop Embedding Models (`apps/studio_embeddings.hpp`, `apps/linux-studio/`, `apps/win-studio/`)**: Added shared OpenAI-compatible `/embeddings` client (`WinHTTP` on Windows, `curl` on Linux) persisting multiple models to `<data_dir>/embeddings.tsv`. Both Configuration tabs support Save/Delete/Test, and both Search tabs now offer `BM25 Text` / `Vector (Embed)` mode + saved model selector.
- **Web Studio Embedding Models (`studio-web/`)**: Added multi-model OpenAI-compatible `/embeddings` configuration (`lib/embeddings.ts`, `components/EmbeddingModelsCard.tsx` inside Configuration) with server URL, model ID, optional API key/dimensions, Test button, and default model selector; integrated model dropdown + `Embed` text-to-vector input directly in Search (`Vector` & `Hybrid` modes, auto-embedding on submit).
- **Offline `Prompt` font across all 3 Studios**:
  - **Web Studio (`studio-web/`, `tools/embed_studio.c`, `src/http_server.c`)**: Removed Google Fonts CDN links; bundled `Prompt-Regular.ttf` and `Prompt-Bold.ttf` via local `@font-face`, added `.ttf` (`font/ttf`) MIME support, and embedded them directly into `src/studio_assets.gen.h`.
  - **Linux Native Studio (`apps/linux-studio/`)**: Registered bundled `Prompt-Regular.ttf` / `Prompt-Bold.ttf` at startup via Fontconfig (`FcConfigAppFontAddFile`) and installed them under `${CMAKE_INSTALL_DATAROOTDIR}/nbase/fonts`.
  - **Tests (`tests/test_server.c`)**: Added `GET /fonts/Prompt-Regular.ttf` and `GET /fonts/Prompt-Bold.ttf` checks inside `test_http_server_embedded_studio`.

### Fixed
- **Win32 Native Studio (`apps/win-studio/`)**: Fixed text smearing/overlapping in all read-only `EDIT` controls (`ov_stats`, `vec_detail`, `cfg_url_edit`, `cfg_data_edit`) by setting `OPAQUE` background mode in `WM_CTLCOLORSTATIC` when the child class is `"Edit"`; switched `Theme::init()` to `CreateFontW` for crisp Unicode `Prompt` / `Consolas` rendering.

## [1.31.0] - 2026-12-25

### Added
- **Linux Native Studio (`apps/linux-studio/`)**: Upgraded the GTK3 desktop app to full modular parity with Win32 Native Studio (`main.hpp`, `state.hpp`, `components/ui.hpp`, `lib/engine.hpp`, `tabs/{overview,collections,vectors,search,config}_tab.hpp`), featuring the Service Admin theme, 5 tabs, Unicode card list for BM25 search results (double-click to inspect), collection validation, and GitHub Release updater.

### Fixed
- **Web Studio (`studio-web/`)**: Fixed CSS horizontal overflow on long unbroken/comma-separated text in `SearchPage.tsx` (`min-w-0 overflow-hidden`, `break-words [overflow-wrap:anywhere]`) and metadata chips in `ui.tsx` (`MetadataView`), rebuilt and re-embedded into `src/studio_assets.gen.h`.
- **Win32 Native Studio (`apps/win-studio/`)**: Replaced the overlapping multiline `EDIT` search output with an owner-drawn Unicode card `LISTBOX` (`ID_SRCH_LIST`, `WM_MEASUREITEM`/`WM_DRAWITEM`) matching the Web Studio card list layout (`#ID`, sky-blue `score` badge, ellipsized UTF-8 text preview, metadata summary, double-click for full Unicode record dialog).

## [1.30.0] - 2026-12-25

### Added
- **Web Studio (`studio-web/`)**: Extracted `hooks/useToast.ts` with unmount timer cleanup, added `Ctrl+K` / `Cmd+K` shortcut to jump to Search, and cleared stale search results and selections when switching collections; rebuilt and re-embedded into `src/studio_assets.gen.h`.
- **Web Studio (`studio-web/`)**: Extracted `lib/helpers.ts`, `VectorsPage.tsx`, `SearchPage.tsx`, `ApiExplorerPage.tsx`, `SettingsPage.tsx`, and `VectorInspectModal.tsx` (reducing `App.tsx` from 1,181 lines to 750 lines), rebuilt and re-embedded into `src/studio_assets.gen.h`.
- **Tests (`tests/test_server.c`)**: Added authenticated `GET /api/vectors/count`, `GET /metrics`, `POST /api/search/text` empty-query, `404` unknown route, and `OPTIONS /api/vectors` CORS preflight checks inside `test_http_server_embedded_studio`.

### Fixed
- **Win32 Native Studio (`apps/win-studio/`)**: Validated collection names (`[A-Za-z0-9_-]`) in `collections_tab.hpp` before creating directories, and guarded null `s.db` handles in `overview_tab.hpp` and `vectors_tab.hpp`.
- **Win32 Native Studio (`apps/win-studio/`)**: Switched clipboard helpers to Unicode (`CF_UNICODETEXT`) via `copy_wide_to_clipboard` + `get_window_text_wide` so copying Vietnamese/UTF-8 BM25 search results and vector details no longer truncates or garbles non-ASCII characters; removed dead `id == 0` selection branch in `vectors_tab.hpp`.

### Changed
- **Docs**: Synced `docs/benchmarks.md`, `docs/contributing.md`, `docs/getting-started.md`, `docs/installation.md`, and `docs/migration.md` from `v1.26.0` to `v1.29.0`.

### Added & Changed
- **Web Studio (`studio-web/`)**: extracted `PageHeading`, `Toast`, `OverviewPage`, and `CollectionsPage` (with per-collection **Copy cURL** button), trimming `App.tsx` by ~230 lines.
- **Win32 Native Studio (`apps/win-studio/`)**: added HNSW max level & storage mode (`mmap`/`memory`) to Overview, **Open Web** button in Collections, and **Copy cURL** button in Configuration.
- **Docs & Tests**: synced `v1.29.0` across `docs/api-reference.md`, `docs/server.md`, `docs/README.md`, and added `GET /api/collections` smoke assertion to `tests/test_server.c`.

## [1.29.0] - 2026-12-25

### Added & Changed (Batch — 20 Tasks)
- **Win32 Native Studio (`apps/win-studio/`)**: modular directory structure (`components/`, `lib/`, `tabs/`), embedded offline `Prompt` TTF fonts, **Vectors** browser tab (paginate IDs, inspect UTF-8 text + metadata + vector preview, delete, copy), **BM25 Search** enriched with UTF-8 `text` + `metadata` + `Clear`/`Copy Results`, **Overview** live Cache Hit Rate & Slot Utilization + **Clear Cache** button, and **auto-load/save `nbase.env`** (`NBASE_API_KEY`).
- **Web Studio (`studio-web/`)**: extracted reusable `Header`, `TabBar`, `Footer`, `SectionCard`, `Button`, `StatCard`, `StatusBadge`, `ProgressBar`, `Modal`, and `MetadataView` (key-value chips + expandable nested JSON), fixed `uint64_t` ID precision with `preserveJsonIds()`, switched to `Prompt` font, and added `Escape` shortcut.
- **SDKs (`nodejs`, `python`, `rust`, `dotnet`)**: completed Multi-Collection CRUD & automatic path scoping across all 4 SDKs with full unit tests (`4/4`, `4/4`, `10/10`, `9/9`) and updated all 5 SDK READMEs.
- **Tests & Docs**: expanded embedded Studio asset verification in `tests/test_server.c`, updated `docs/studio.md` and `docs/index.html` (`Prompt` font), and verified `generate_docs --check`.

## [1.28.0] - 2026-12-25

### Added & Changed
- **Pure Win32 Native `nbase-studio.exe` (`apps/nbase_studio.cpp`) — Zero WebView**:
  - Redesigned Windows desktop Studio with native Win32 GDI + `Segoe UI`/`Consolas` in a clean Service Admin layout (`#0b3c78` navy / `#dc2626` top stripe, header with `Open Web UI` + `SERVICE RUNNING` badge, horizontal tab bar, left-accent cards, bottom status bar).
  - 4 live native tabs: **Overview** (live stats auto-refresh, Save Snapshot, Checkpoint, Compact, Rebuild HNSW, SHA-256 GitHub Release Updater), **Collections** (list & create), **Search** (BM25 full-text search via `nbase_search_text`), **Configuration** (Bearer token with `Show/Hide`, `Generate`, `Copy`, endpoint & data folder actions).
- **Web Studio (`studio-web/`) Redesign & Feature Upgrades**:
  - Rebuilt Web Studio to match the same corporate **Service Admin** aesthetic with refined **Dark Mode** contrast and **hash routing** (`#overview`, `#collections`, `#vectors`, `#search`, `#api`, `#settings`).
  - Added **NDJSON Import**, **Lookup by ID**, **Edit into Upsert Form**, **Bulk Delete**, **Random unit vector** generator, **Similar by ID** search, metadata filter JSON, `maxDistance`, **Prometheus metrics filter**, **API Explorer presets**, and **Show/Generate/Copy** token controls.

## [1.27.0] - 2026-12-25

### Added & Changed
- **Rebuilt Web Studio (`studio-web/`) with Latest Vite + React + Tailwind CSS v4 + TypeScript**:
  - Replaced legacy static JS demo placeholders with a full React 19 + TypeScript 7 + Tailwind CSS v4 + Vite 8 + Lucide application wired directly to live `nbased` REST APIs (`Overview`, `Collections`, `Vectors`, `Search`, `API Explorer`, `Settings`).
  - Re-embedded the built bundle (`index.html`, `app.js`, `style.css`, `logo.svg`, `favicon.png`) into `src/studio_assets.gen.h` via `tools/embed_studio.c`.
- **Native Windows MSVC CI/CD & Portability**:
  - Switched GitHub Actions Windows release packaging to native MSVC (`windows-latest` + `PThreads4W`), with optional Authenticode signing hook (`WINDOWS_CERT_PFX_BASE64` / `WINDOWS_CERT_PASSWORD`).
  - Guarded POSIX headers (`<unistd.h>`), `__builtin_isfinite`, `ssize_t`, `F_OK`/`access`, and replaced `CLOCK_MONOTONIC` in `src/http_server.c` with `QueryPerformanceCounter` / `GetTickCount64` on Windows.
  - Enabled live `ctest -V --output-on-failure` progress streaming in both `ci.yml` and `release.yml`.
- **Pure C11/C++17 Tooling & Brand Sync**:
  - Synced softened `N2FlowJS/brand` SVG/PNG/ICO logos across desktop/web Studio, docs, and Windows PE resources (`VERSIONINFO` + icon).
  - Replaced internal Python scripts/tests with pure C11 (`tools/generate_docs.c`, `tools/nbase_backup.c`, `tests/test_*_c.c`) and native Win32 updater (`WinHTTP` / `BCrypt` / `ShellExecuteA`).

## [1.26.0] - 2026-12-25

### Added
- **Multi-Collection Support (Multiple Dimensions in One `nbased` Instance)**:
  - New collection management REST API in `src/http_server.c`: `GET /api/collections`, `POST /api/collections` (`{ name, dim, metric, cacheSize }`), `GET /api/collections/:name`, and `DELETE /api/collections/:name` (with refcounted safe concurrent deletion).
  - Full route prefixing for `/api/collections/:name/*` (including `/stats`, `/vectors`, `/search`, `/search/hybrid`, `/search/text`, `/admin/*`) reusing existing handlers with zero duplication, while `/api/*` continues targeting `default` for 100% backward compatibility.
  - Automatic persistent storage under `<data-dir>/collections/<name>/` and auto-discovery on server restart.
  - **nbase Studio** collection selector, create-collection modal (custom name, `dim`, `metric`), and delete action in `studio/`.
  - Added integration test `test_multi_collection_different_dims_and_restart` in `tests/test_nbased.py`.

## [1.25.0] - 2026-12-25

### Added & Changed
- **Native Windows x64 Portability & Cross-Platform Installers (`CMakeLists.txt`, `src/nbase_internal.h`, `src/store.c`, `src/nbase.c`, `src/wal.c`, `src/http_server.c`, `src/json.c`, `apps/nbased.c`, `apps/nbase_cli.c`, `packaging/windows/`, `.github/workflows/release.yml`)**:
  - Added a zero-dependency Windows compatibility layer (`Winsock2`/`WSAPoll`, `CreateFileMappingA`/`MapViewOfFile`, `MoveFileExA`, `_commit`, `_chsize_s`, `_mkdir`, `GetSystemInfo`, `O_BINARY`, and `getline` fallback for `nbase-cli`), enabling standalone `nbased.exe`, `nbase-cli.exe`, `libnbase.dll`, and `libnbase.a` builds via MinGW-w64.
  - Added CPack packaging for Linux (`.deb`, `.rpm`, `.tar.gz`) and Windows (`.zip` bundled with `install.ps1` and `install.bat` user installer scripts), and updated the GitHub Actions release workflow to publish both Linux and Windows artifacts.
- **C++17 `PartitionedDatabase` `uint64_t` Boundary ID Tests (`tests/test_cpp.cpp`)**:
  - Added `test_partitioned_uint64_boundaries` verifying `0`, `UINT64_MAX - 1`, and `UINT64_MAX` across multi-partition LRU eviction (`partition_capacity = 2`, `max_active_partitions = 1`), `list_ids`, `contains_batch`, `get_batch`, `upsert`, `search`, `find_similar`, `search_text`, `search_hybrid`, filtered `extract_relationships`, `delete_by_filter`, `delete_batch`, and reopen persistence.
- **nbase Studio Rerank Weight Field Limit Parity (`studio/app.js`, `studio/index.html`, `docs/studio.md`, `docs/server.md`, `README.md`)**:
  - Aligned weighted reranking validation with the server limit of 1,024 fields. Both the Search panel's `rerankWeights` and the Distance & rerank tool's `weights` now reject objects with more than 1,024 fields before sending, while keeping non-empty-object and finite-number validation.
- **Partitioned DB `uint64_t` Boundary ID & Eviction Tests (`tests/test_partitioned.c`)**:
  - Added `test_pdb_uint64_boundary_ids_eviction_and_reopen` exercising `0`, `UINT64_MAX - 1`, and `UINT64_MAX` across multi-partition LRU eviction, `list_ids`, `contains_batch`, `get_batch`, `upsert`, `search`, `find_similar`, `search_text`, `search_hybrid`, filtered `extract_relationships`, `delete_by_filter`, `delete_batch`, and manifest reopen persistence.
- **Documentation Sync for `nbase_save()` WAL Reset, Export Flags & CLI WAL Behavior (`docs/database.md`, `docs/api-reference.md`, `docs/server.md`)**:
  - Documented `nbase_save()`'s post-snapshot `wal.nbw` reset behavior (`db->wal == NULL`), I/O fault preservation, separate-directory WAL backup behavior, `GET /api/vectors/export` query flags (`includeVectors`, `includeMetadata`, `includeText`), and `nbase-cli` read vs mutating command WAL behavior.
- **Live `nbased` End-to-End Backup, Verify & Restore Integration Test (`tests/test_nbased.py`)**:
  - Added `test_docker_backup_verify_restore_roundtrip_with_wal_crash` running `docker/backup.py`, `docker/verify.py`, and `docker/restore.py` directly against real Bearer-protected `nbased` daemons across an uncheckpointed `wal.nbw` `SIGKILL` crash, `0`/`UINT64_MAX` IDs, preflight conflict abort (`exit 6`), `--upsert` restore, and post-restart WAL verification across Release, ASan/UBSan, and TSan.
- **C11 `nbase_save()` I/O Fault WAL Preservation Test (`tests/test_wal.c`)**:
  - Added `test_wal_save_io_fault_preserves_uncheckpointed_wal` verifying that simulated `NBASE_ERR_IO` failures during `nbase_save()` (`vectors.nbv.tmp` and mid-save `meta.nbm.tmp`) leave an existing uncheckpointed `wal.nbw` intact on disk for clean recovery, and only truncate `wal.nbw` to 64 bytes after a subsequent save succeeds.
- **C++17 `Database::open` -> `save` Uncheckpointed WAL Reset Tests (`tests/test_cpp.cpp`)**:
  - Extended `test_database_raii_crud_search_meta_text_and_wal` in `tests/test_cpp.cpp` to verify that `Database::save()` to a separate directory with an active WAL handle leaves the source `wal.nbw` intact, while `Database::open()` -> `upsert`/`set_meta`/`delete_text`/`remove` -> `Database::save()` resets the superseded `wal.nbw` to 64 bytes so subsequent `Database::open_wal()` and `Database::open()` calls preserve snapshot updates and support fresh WAL appends.
- **C11 Unit Test for `nbase_save` Resetting Superseded `wal.nbw` (`tests/test_wal.c`)**:
  - Added `test_wal_save_without_handle_resets_superseded_wal` verifying that `nbase_open` -> mutate/delete -> `nbase_save` resets an uncheckpointed `wal.nbw` to its 64-byte header while preserving `next_seq`, prevents stale WAL replay from overwriting newer vectors/metadata or resurrecting cleared text/deleted IDs, leaves separate backup saves untouched when a WAL handle is attached, and supports subsequent `nbase_open_wal` appends.
- **Expanded `nbased` Filtered/ID-Intersected Export & Restart Tests (`tests/test_nbased.py`)**:
  - Added `test_export_filters_ids_include_flags_and_wal_restart` verifying `GET`/`POST /api/vectors/export` on empty and populated databases across `filters`, `ids` intersections (including `0` and `UINT64_MAX`), `includeVectors`/`includeMetadata`/`includeText` query and body flags, zero-match responses, `400`/`405` validation errors, and persistence across daemon WAL restarts.
- **nbase Studio Batch Search Per-Mode Result Limits (`studio/app.js`, `studio/index.html`)**:
  - Aligned the batch search `k`/`maxResults` input maximum and validation with the server per mode: vector batches now cap results at 1,000 (including with `maxDistance`), while radius, text, and hybrid batches allow up to 10,000. Switching to vector mode updates the input maximum and clamps larger values, and out-of-range requests are rejected before sending.
- **WAL Checkpoint Reset in `nbase_save` & Crash-Recovery CLI Mutation Tests (`src/nbase.c`, `tests/test_cli.py`)**:
  - Updated `nbase_save()` so when `db->wal == NULL` and the target directory contains an uncheckpointed `wal.nbw` (`> 64` bytes), saving the snapshot cleanly resets `wal.nbw` back to its 64-byte header (preserving `next_seq`), preventing superseded WAL frames from replaying over newer snapshots on subsequent opens.
  - Added `test_uncheckpointed_wal_mutating_cli_commands` in `tests/test_cli.py` verifying `patch`, `patch-batch`, `upsert`, and `delete-by-filter` directly against DB directories with uncheckpointed `wal.nbw` records from `nbased` `SIGKILL` crashes across Release, ASan/UBSan, and TSan.
- **Expanded `nbased` List, Count, Exists & 64-Bit Boundary Tests (`tests/test_nbased.py`)**:
  - Added `test_list_count_exists_and_uint64_boundaries` verifying `GET /api/vectors` pagination (`offset`, `limit`, `include*`, `400` bound errors), `GET`/`POST /api/vectors/count` (`filters` and `400` validation), and `POST /api/vectors/exists` across boundary IDs `0` and `18446744073709551615` (`UINT64_MAX`, plus `18446744073709551616` overflow `400`) before and after WAL restart.
- **Expanded `nbased` Similar, Metadata Scan, Distance & Rerank Tests (`tests/test_nbased.py`)**:
  - Added `test_similar_metadata_distance_and_rerank_endpoints` verifying `POST /api/search/similar` (`threads`, `maxDistance`, `filters`, `404` missing source ID), paginated `POST /api/search/metadata` (`total`, `offset`, `limit`, `include*`), dimension-independent `POST /api/distance` (`euclidean`, `manhattan`), and `POST /api/rerank` across `standard`, `diversity`, and `weighted` modes on a live `nbased` daemon.
- **Expanded `nbased` Sub-Resource & Attribute Endpoint Tests (`tests/test_nbased.py`)**:
  - Added `test_subresource_attr_endpoints_and_wal_restart` exercising `PUT/PATCH/HEAD/DELETE /api/vectors/:id`, `GET /api/vectors/:id/exists`, `GET/POST /api/vectors/:id/similar`, `HEAD/GET/PUT/PATCH/DELETE /api/vectors/:id/{metadata,text}`, and batch `/api/vectors/{metadata,text}{,/get}` endpoints along with post-restart WAL state verification.
- **Expanded `nbased` Batch & Radius Search Integration Tests (`tests/test_nbased.py`)**:
  - Added `test_batch_and_radius_search_endpoints` exercising parallel `POST /api/search/batch`, `/api/search/radius`, `/api/search/radius/batch`, `/api/search/text/batch`, and `/api/search/hybrid/batch` (both packed vector+text queries and mixed text-only fallback) with `threads`, `filters`, `maxDistance`, `skipCache`, and `include*` flags on a live `nbased` daemon.
- **Expanded `nbase-cli` 64-Bit Boundary Query, Graph, Filter & Export/Import Round-Trip Coverage (`tests/test_cli.py`)**:
  - Added `test_uint64_boundary_queries_export_import_and_graph` verifying IDs `0` and `18446744073709551615` (`UINT64_MAX`) across `count --filter`, `search-meta`, `search-text`, `search-hybrid`, `rerank` (`diversity` and `weighted`), filtered `relationships` and `communities`, filtered NDJSON `export` -> bare numeric `import` round-trips, and `delete-by-filter`.
- **Expanded `nbased` Upsert, Text, Hybrid & Graph Integration Tests (`tests/test_nbased.py`)**:
  - Added `test_upsert_text_hybrid_graph_and_wal_restart_persistence` verifying `POST /api/vectors/upsert` (create + overwrite), filtered `POST /api/search/text`, RRF `POST /api/search/hybrid`, k-NN `POST /api/search/relationships`, and filtered/unfiltered `POST /api/search/communities` across two clusters before and after `nbased` WAL restart.
- **Fixed `nbase-cli` High-Bit `uint64_t` JSON Number Parsing & Added Boundary Batch Tests (`apps/nbase_cli.c`, `tests/test_cli.py`)**:
  - Updated `parse_json_u64_val` in `apps/nbase_cli.c` to accept `nbase_json_t::is_uint64` numeric values (`(INT64_MAX, UINT64_MAX]`), fixing NDJSON parsing of bare numeric IDs such as `18446744073709551615` (`UINT64_MAX`) across `import`, `patch-batch`, `set-meta-batch`, `set-text-batch`, and `rerank` (aligning with `http_server.c`'s `parse_json_u64`).
  - Added `test_uint64_boundary_batch_commands` in `tests/test_cli.py` verifying `0` and `18446744073709551615` (both bare integer and string JSON IDs) across `upsert`, `set-meta-batch` (including `--update`), `set-text-batch`, `get-meta-batch`, `get-text-batch`, `patch-batch`, `delete-meta-batch`, and `delete-text-batch`, plus exit-`1` overflow rejection for `18446744073709551616` across NDJSON and CSV batch commands.
- **Expanded `nbased` Bulk Import, Patch, Delete & WAL Persistence Tests (`tests/test_nbased.py`)**:
  - Added `test_import_patch_delete_and_wal_restart_persistence` verifying `POST /api/vectors/import` (`201` create, `409` conflict without partial write, `?upsert=true&threads=2` returning `200`), `PATCH /api/vectors/patch` (`404` pre-validation rollback, metadata replacement/merging, vector updates, and `text: null` clearing), `DELETE /api/vectors` (by `ids` and `filters`), WAL checkpointing, and post-restart state recovery.
- **Expanded `nbase-cli` 64-Bit Boundary ID Coverage (`tests/test_cli.py`)**:
  - Added `test_uint64_boundary_ids_lifecycle` verifying `0` and `18446744073709551615` (`UINT64_MAX`) across `add`, `get`, `exists`, `get-batch`, `list`, `set/get-meta`, `set/get-text`, `patch`, `search`, `find-similar`, `find-similar-batch`, `export --ids`, string-ID `import --upsert`, `delete-batch`, and `compact`, plus exit-`1` rejection of `18446744073709551616` overflow IDs.
- **nbase Studio API Explorer NDJSON Import Bodies (`studio/app.js`)**:
  - Updated the API explorer to accept multi-line NDJSON JSON-object bodies for `POST /api/vectors/import`, validating each line without duplicate keys and sending `Content-Type: application/x-ndjson`, while keeping single-document JSON validation for other endpoints.
  - Relabeled the body field to `NDJSON BODY` with an NDJSON placeholder when the import endpoint is selected, and updated the Import NDJSON preset to show two records.
- **Expanded `nbased` Admin Maintenance Tests (`tests/test_nbased.py`)**:
  - Added `test_admin_endpoints_with_wal_and_inmemory` verifying `POST /api/admin/{save,checkpoint}` `400` errors on in-memory daemons without `--data-dir`, and exercising live `/api/admin/cache` resize/clear, `/api/admin/compact` tombstone reclamation, `/api/admin/rebuild`, and `/api/admin/{checkpoint,save}` WAL compaction back to 64 bytes.
- **`nbase-cli` Uncheckpointed WAL Replay & Crash Recovery Tests (`tests/test_cli.py`, `CMakeLists.txt`)**:
  - Added `test_uncheckpointed_wal_replay_and_checkpoint` in `tests/test_cli.py` (passing `NBASED_BIN` to `cli_suite` in `CMakeLists.txt`) to verify `nbase-cli` (`info`, `count`, `search`, `get-meta`, `get-text`, `relationships`, `communities`, `rerank`) safely replays uncheckpointed `wal.nbw` entries written by `nbased` prior to a `SIGKILL` crash without truncating the log, and that `checkpoint` compacts `wal.nbw` back to 64 bytes while preserving all data.
- **Expanded `nbase-cli` Batch Search & `find-similar-batch` Coverage (`tests/test_cli.py`)**:
  - Expanded `tests/test_cli.py` to test empty/whitespace NDJSON inputs (`queryCount == 0`), `--max-distance` & `--include-*` flags across `search-batch` and `find-similar-batch`, mixed vector+text queries on `search-hybrid-batch`, mid-stream malformed NDJSON/dimension-mismatch error cleanup, invalid `--k`/`--threads`/`--alpha`/`--rrf-k`/`--max-distance` options, missing batch files, and missing source IDs in `find-similar-batch`.
- **nbase Studio Overview Storage Health (`studio/index.html`, `studio/app.js`)**:
  - Expanded the Overview instance-health card to show `/stats` total slots, tombstones, HNSW live/deleted node counts, and storage mode (`Memory-mapped` or `In-memory`) alongside engine version, SIMD backend, HNSW state, and p50 latency, with all fields resetting to `—` when the instance is unreachable.
- **Expanded `nbased` CORS, Method Routing, `/metrics` & Malformed HTTP Tests (`tests/test_nbased.py`)**:
  - Expanded `tests/test_nbased.py` to test startup rejection for invalid `--cors-origin` values (comma-separated, whitespace, >512 bytes), omission of `Access-Control-Allow-Origin` when unconfigured, `HEAD /health` (`200` empty), `405` method routing (`POST /health`, `GET /api/vectors/patch`), recovery after raw-socket malformed HTTP (`400 Bad Request`), and Keep-Alive connection reuse with Prometheus `GET /metrics` exposition output.
- **Expanded `nbase-cli` Read/Distance Error & Long UTF-8 Round-Trip Coverage (`tests/test_cli.py`)**:
  - Expanded `tests/test_cli.py` to test >600-byte UTF-8 metadata and full-text round-trips with quotes and backslashes across `set-meta`, `get-meta`, `get-meta-batch`, `set-text`, `get-text`, and `get-text-batch`, plus exit-`1` error handling for invalid IDs, flags, non-finite vectors, and metrics on `get`, `get-batch`, `get-meta`, `get-meta-batch`, `get-text`, `get-text-batch`, `exists`, and `distance`.
- **Expanded `nbased` Response Limit Export Tests (`tests/test_nbased.py`)**:
  - Expanded `tests/test_nbased.py` to test `--max-response-bytes 0` startup rejection, HTTP `413` enforcement on oversized `GET`/`POST /api/vectors/export` payloads under `--max-response-bytes 128`, and `200` NDJSON success for bounded single-record exports without text/metadata.
- **Expanded `nbase-cli` `patch` & `patch-batch` Boundary Coverage (`tests/test_cli.py`)**:
  - Expanded `tests/test_cli.py` to test `patch --vector`, `--replace-meta '{}'`, idempotent `--clear-meta`/`--clear-text`, conflicting/missing/invalid flag and JSON/dimension/missing-ID error exits, `patch-batch` NDJSON `"vector"` updates, and pre-validation failure rollback guarantees across malformed `patch-batch` records.
- **Expanded `nbased` Error, Env Config & Limit Tests (`tests/test_nbased.py`)**:
  - Expanded `tests/test_nbased.py` to test startup error exits on invalid/corrupted `--data-dir` paths, environment-variable daemon configuration (`NBASE_HOST`, `NBASE_PORT`, `NBASE_DIM`, `NBASE_METRIC`, `NBASE_WORKERS`, `NBASE_CACHE_SIZE`, `NBASE_MAX_BODY_BYTES`, `NBASE_MAX_RESPONSE_BYTES`, `NBASE_API_KEY`, `NBASE_RATE_LIMIT`, `NBASE_CORS_ORIGIN`), HTTP `413` `max_body_bytes` rejection with subsequent request recovery, and HTTP `429` `/api/*` rate limiting while `/health` remains `200`.
- **Expanded `nbase-cli` Edge & Flag Coverage (`tests/test_cli.py`)**:
  - Expanded `tests/test_cli.py` to test `init --no-hnsw`, missing required subcommand/flag arguments, empty-DB `relationships`/`communities` and `--filter`, plain-text vs `--json` output across `search`, `find-similar`, and `search-hybrid` (including vector `"-"` text-only mode), `--max-distance`/`--metric`/`--ef` flags, `search-meta` pagination/bounds, and `import` duplicate-ID/dimension-mismatch/`--threads` error exits.
- **Daemon Integration Test Suite (`tests/test_nbased.py`, `CMakeLists.txt`)**:
  - Added automated CTest integration target `nbased_suite` covering `nbased` CLI flags (`--help`, `--version`, invalid flags/env error exits), ephemeral `--port 0` startup, `/health` and Bearer-protected `/stats`, CORS preflight headers, vector CRUD and search with `--data-dir`, `SIGTERM` graceful WAL checkpoint shutdown, and persistence verification across daemon restarts.
- **C++17 Metadata Query & Iteration Boundary Tests (`tests/test_cpp.cpp`)**:
  - Expanded `test_database_raii_crud_search_meta_text_and_wal`, `test_partitioned_database`, and `test_edge_cases_empty_dim_zero_and_moved_from` to cover `PartitionedDatabase::get_meta` long-string buffer growth (>256 bytes), missing-key/empty-key/missing-ID errors, `foreach_meta` early callback stop & `NBASE_ERR_NOT_FOUND`, `get_all_meta` on vectors without metadata vs missing IDs, `query_meta` `limit == 0`, and moved-from handle `NBASE_ERR_INVALID_ARG` errors across `get_meta`, `foreach_meta`, `get_all_meta`, and `query_meta`.
- **nbase Studio UI & Layout Polish (`studio/style.css`, `studio/index.html`, `studio/auth.js`)**:
  - Added padding (`17px`), vertical spacing (`margin: 15px 0`), and a balanced 4-column responsive grid (`minmax(185px, 1fr)`) to the Overview Prometheus metrics card (`.metrics-panel`), plus mobile `max-width: 480px` padding.
  - Fixed sidebar vertical overflow on `800px`-height viewports (`overflow-y: auto` and tightened section margins), hid inactive auth account buttons (`#topbar-account-btn`, `#open-account-modal`) when no auth gateway is active (`/auth/me` 404 or `auth_enabled: false`), and removed stale auth modal copy.
  - Fixed invalid `\"` HTML attribute escaping in JSON `placeholder` attributes across search, batch, graph, vector, bulk-edit, and API explorer forms.
  - Aligned `<select>` and `<input>` controls across forms and modals, gave the Vectors toolbar search box a usable minimum width (`220px`), fixed `<details>` summary chevron positioning, aligned `.api-submit-row` buttons, and removed extra bottom padding below footer bars on `.vectors-panel` and `.health-panel`.
- **Expanded `nbase-cli` Coverage for `checkpoint`, `rerank`, `distance` & `export` (`tests/test_cli.py`)**:
  - Expanded `tests/test_cli.py` to verify `checkpoint` WAL creation/64-byte header reset (`wal.nbw`), `rerank diversity` (`--lambda`) & `weighted` (`--weights`) modes plus malformed option/candidate errors, all 7 `distance` metrics (`euclidean`, `squared_euclidean`, `cosine`, `inner_product`/`dot`, `manhattan`, `chebyshev`, `hamming`) and dimension mismatches, and `export` to stdout (`-`) with `--no-meta`/`--no-text` and zero-match filters.
- **C++17 Rerank & Graph Analytics Boundary Tests (`tests/test_cpp.cpp`)**:
  - Expanded `test_database_raii_crud_search_meta_text_and_wal`, `test_partitioned_database`, and `test_edge_cases_empty_dim_zero_and_moved_from` to cover `rerank_mmr`, `rerank_weighted`, `extract_relationships` (including metadata filters, negative `max_distance`, `k_neighbors == 0`, and `NaN` distance guards), `Database::extract_communities` (empty `ids`, isolated nodes with empty `edges`, `nullptr` community count), non-finite/out-of-range parameters, and moved-from handle `NBASE_ERR_INVALID_ARG` errors.
- **HTTP `/api/admin/*`, `/stats`, `/metrics` & `/health` Boundary Tests (`tests/test_server.c`)**:
  - Expanded `test_http_server_crud_search_auth_and_admin` and `test_http_server_weighted_rerank_and_cache` to cover `HEAD /health` (`200` empty body) & `POST /health` (`405`), non-`GET` `/stats`/`/metrics` (`404`), non-`POST` `/api/admin/*` (`404`), `POST /api/admin/save` (`save_dir == NULL` -> `400`, WAL checkpoint and non-WAL `nbase_save` fallback -> `200`), `POST /api/admin/checkpoint` without WAL (`400`), `POST /api/admin/rebuild`, and `/api/admin/cache` empty/`{}` defaults plus malformed/range/type `400` validation.
- **Automated `nbase-cli` CTest Suite (`tests/test_cli.py`, `CMakeLists.txt`)**:
  - Added a dependency-free Python `unittest` suite exercising `nbase-cli` across `version`, `init`, `info`, vector CRUD & patching (`add`, `upsert`, `patch`, `patch-batch`, `get`, `get-batch`, `exists`, `list`, `count`, `delete`, `delete-batch`, `delete-by-filter`), metadata & text batch commands, vector/text/hybrid/metadata search, `find-similar`, graph analytics, `distance`, `rerank`, NDJSON `import`/`export`, `compact`/`rebuild`, and usage/validation error exit codes.
  - Registered `cli_suite` in `CMakeLists.txt` when `NBASE_BUILD_APPS=ON` and Python 3.10+ is available.
- **HTTP `/api/vectors` List, Upsert/Get, Count, Exists & Batch Metadata/Text Boundary Tests (`tests/test_server.c`)**:
  - Expanded `test_http_server_upsert_and_get_batch`, `test_http_server_list_vectors_and_radius_search`, `test_http_server_count_and_resource_crud`, and `test_http_server_attr_batch_get_and_include_defaults` to cover `GET /api/vectors` `offset`/`limit` bounds and defaults, `/api/vectors/upsert` & `/api/vectors/get` payload/dimension/flag validation, `/api/vectors/count` & `/api/vectors/exists` empty/zero-match/malformed bodies, and `POST`/`PATCH`/`DELETE` batch metadata and text validation plus `405` method routing.
- **HTTP `/api/vectors/:id`, `/api/vectors/patch`, `/api/distance` & `/api/rerank` Boundary Tests (`tests/test_server.c`)**:
  - Expanded `test_http_server_post_similar_and_distance`, `test_http_server_rerank_endpoint`, `test_http_server_patch_vector_head_subresources_and_export_ids`, and `test_http_server_patch_batch_and_text_get_edges` to cover invalid `:id` segments, `405` method routing on `/api/vectors/:id`, dimension/schema/JSON validation on `PUT`/`PATCH` single and batch updates, empty/malformed `/api/distance` arrays, and `method`/`k`/`lambda`/`weights`/`candidates` boundary validation on `/api/rerank`.
- **HTTP `/api/search/metadata`, `/api/search/relationships` & `/api/search/communities` Boundary Tests (`tests/test_server.c`)**:
  - Expanded `test_http_server_batch_meta_text_and_filtered_graph` and `test_http_server_search_metadata_pagination` to cover `limit` (`0`, `10001`, `1.5`), `kNeighbors` (`0`, `1001`, `1.5`), invalid `maxDistance` / `filters` / `includeMetadata` / JSON payloads (`400`), non-`POST` route handling (`404`), default `{}` / empty-body handling, and zero-match filtered relationships (`"count":0,"edges":[]`).
- **HTTP `/api/search/text/batch` & `/api/search/hybrid/batch` Boundary Tests (`tests/test_server.c`)**:
  - Expanded `test_http_server_text_and_hybrid_batch_search` to cover `queries` array/entry validation, `k` (`0`, `10001`, `1.5`), `alpha` (`-0.1`, `1.1`, `"bad"`, `0.0`, `1.0`), `rrfK` (`0`, `-5`, `"bad"`), `threads` (`-1`, `65`, `1.5`, `0`, `64`), invalid `filters`/JSON bodies, dimension mismatches (`400`), and empty/no-match text batches (`200`).
- **HTTP `/api/search/radius` & `/api/search/radius/batch` Boundary Tests (`tests/test_server.c`)**:
  - Expanded `test_http_server_exists_batch_and_radius_endpoint` and `test_http_server_radius_batch_and_search_batch_max_distance` to cover `maxResults` / `limit` (`0`, `10001`, `1.5`, valid `limit` caps), `threads` (`-1`, `65`, `1.5`, `0`, `64`), float32 overflow/null `maxDistance` (`1e40`, `null`), query dimension mismatches and empty `queries`, invalid `filters` / JSON payloads (`400`), and `200` empty-match responses for negative Euclidean `maxDistance` (`-0.5`).
- **Partitioned DB C11 Batch & Radius Boundary Contract Tests (`tests/test_partitioned.c`)**:
  - Expanded `test_pdb_find_similar_batch`, `test_pdb_search_radius_batch`, `test_pdb_find_similar_radius_batch_and_tsan`, and `test_pdb_search_batch_heavy_lru_eviction_and_tsan` to verify `NBASE_ERR_INVALID_ARG` for NULL `out_counts`/`out_results` and `INFINITY` radii, `NBASE_ERR_INVALID_VECTOR` for `NAN`/`-INFINITY` queries even when `k == 0` or `max_results == 0`, full `out_counts` zeroing when `k == 0`/`max_results == 0`, `NBASE_ERR_NOT_FOUND` on missing IDs when `k == 0`/`max_results == 0`, and zero-hit `NBASE_OK` results for negative radii (`-1.0f`).
- **HTTP `/api/vectors/:id/similar` & `/api/search/similar` Boundary Tests (`tests/test_server.c`)**:
  - Expanded `test_http_server_similar_max_distance` to cover `k` range/type validation (`0`, `10001`, float, non-numeric), non-finite/overflow `maxDistance` (`""`, `Infinity`, `-Infinity`, `1e40`, `null`), `threads` boundary values (`0`, `64`, fractional `1.5`), invalid `filters`/JSON bodies (`400`), missing source IDs with `maxDistance` (`404`), `405` method checks, and `200` empty-match responses for non-positive `maxDistance` (`-0.5`, `0`).
- **C++17 `Database`, `Bm25`, `Sq8`, `Bq` & `Pq` Boundary Tests (`tests/test_cpp.cpp`)**:
  - Expanded `test_database_raii_crud_search_meta_text_and_wal` and `test_quantizers_bm25_and_http_server` to cover `k == 0` / `max_results == 0` across vector, radius, text, hybrid, find-similar, rerank, and BM25 queries alongside `NBASE_ERR_NOT_FOUND`, `NBASE_ERR_DIM_MISMATCH`, quantizer buffer size validation (`NBASE_ERR_INVALID_ARG`), and `NaN`/`INFINITY` vector/radius guards (`NBASE_ERR_INVALID_VECTOR` / `NBASE_ERR_INVALID_ARG`).
- **C11 Index `search_batch_filtered` & `search_radius_batch` Boundary Tests (`tests/test_clustered.c`, `tests/test_ivfpq.c`, `tests/test_lsh.c`)**:
  - Expanded `test_*_search_batch_filtered_and_tsan` and `test_*_search_radius_batch_and_tsan` across `nbase_clustered_*`, `nbase_ivfpq_*`, and `nbase_lsh_*` to verify full `out_counts` zeroing when `k == 0`, `NBASE_ERR_INVALID_ARG` for NULL `out_counts`/`out_results`, `NBASE_ERR_INVALID_VECTOR` for `NAN`/`-INFINITY` queries even when `k == 0` or `max_results == 0`, and zero-hit `NBASE_OK` results for negative radii (`-1.0f`).
- **HTTP `POST /api/vectors/import` & `GET/POST /api/vectors/export` Edge-Case Tests (`tests/test_server.c`)**:
  - Added `test_http_server_import_export_edge_cases` covering empty-DB NDJSON exports, zero-match metadata filters and ID intersections, `400` validation for invalid `include*` flags and export JSON bodies, whitespace-only imports, invalid `?threads` / NDJSON lines / metadata schema / dimension mismatches, and `409` duplicate/existing ID conflicts without partial writes.
- **C++17 `Database::open_wal` Replay & Checkpoint Tests (`tests/test_cpp.cpp`)**:
  - Expanded `test_database_raii_crud_search_meta_text_and_wal` to exercise uncheckpointed `upsert_batch`, `set_meta_batch`, `set_text_batch`, and `delete_by_filter` across `Database::open_wal` crash/reopen replay, and verified `wal_checkpoint` resets `wal.nbw` to its 64-byte header while persisting replayed vectors, metadata, and searchable text across subsequent `open_wal`.
- **C++17 `ClusteredDatabase`, `IvfPq` & `Lsh` Boundary Tests (`tests/test_cpp.cpp`)**:
  - Expanded `test_clustered_index` and `test_ivfpq_and_lsh` to cover `k == 0` / `max_results == 0` empty-result behavior across single, filtered, radius, batch, and find-similar queries alongside `NBASE_ERR_NOT_FOUND`, `NBASE_ERR_DIM_MISMATCH`, and non-finite (`NaN`/`INFINITY`) vector and radius validation.
- **HNSW All-Tombstone Single-DB Reload & Reinsert Tests (`tests/test_db.c`)**:
  - Added `test_db_hnsw_all_tombstone_reload_and_reinsert` verifying `nbase_open` and `nbase_open_mmap` load all-tombstoned HNSW graphs (`hnsw_max_level == -1`, `active_vectors == 0`) without triggering `.corrupt.` backup recovery, return 0 search results, and support subsequent `nbase_add`, `nbase_search`, `nbase_compact`, and reload cleanly.
- **Studio API Explorer `HEAD` Presets (`studio/index.html`, `studio/app.js`, `docs/studio.md`)**:
  - Added **Check vector exists (HEAD)**, **Check one metadata (HEAD)**, and **Check one text (HEAD)** presets for `HEAD /api/vectors/:id`, `HEAD /api/vectors/:id/metadata`, and `HEAD /api/vectors/:id/text`, completing the API explorer's `HEAD` endpoint coverage.
  - Presets set the method and path directly, hide the JSON body field, and report `200`/`404` status through the existing response panel.
- **HTTP `include*` Flag Parity & Validation Tests (`tests/test_server.c`)**:
  - Added `test_http_server_include_flags_toggles_and_validation` verifying independent `includeMetadata`, `includeText`, and `includeVectors` combinations (including explicit `false` fields) and `400` type validation across `/api/rerank`, `/api/search/batch`, `/api/search/radius/batch`, `/api/search/text/batch`, `/api/search/hybrid/batch`, `/api/search/similar`, and `/api/vectors/:id/similar`.
- **Documentation Sync for Studio, Docker Backup Tooling & Contributor Workflows (`docs/studio.md`, `CONTRIBUTING.md`, `docs/contributing.md`)**:
  - Updated `docs/studio.md` to document Studio's hash-routed multi-page SPA (`router.js`), optional gateway session auth (`auth.js`), explicit Nginx static asset routes (`/auth.js`, `/app.js`, `/router.js`, `/style.css`), and `docker/tests` (`unittest` / `docker_backup_suite`) commands.
  - Updated `CONTRIBUTING.md` and `docs/contributing.md` to list all four REST SDKs (Node.js, Python, Rust, .NET), add Docker backup and SDK test commands matching CI, and align the test counts (`173` C11 tests + `nbase_cpp_suite` + `docker_backup_suite`).
- **Studio Rerank Metadata & Text Toggles (`studio/index.html`, `studio/app.js`, `docs/studio.md`, `README.md`)**:
  - Split the rerank playground's combined **Include metadata & text** checkbox into independent **Include metadata** and **Include text** options, forwarding `includeMetadata` and `includeText` separately to `POST /api/rerank`.
  - Both options remain enabled by default to preserve existing results; unchecking either one omits that field from reranked rows and reduces response size.
- **HNSW All-Tombstone Load Fix & Empty-Partition LRU Tests (`src/hnsw.c`, `tests/test_partitioned.c`)**:
  - Fixed `nbase_hnsw_load` in `src/hnsw.c` so `NBASE_SLOT_TOMBSTONE` nodes retain valid levels up to `NBASE_HNSW_MAX_LEVEL` even after deleting the last active vector resets `hnsw->max_level` to `-1` (preventing spurious `NBASE_ERR_CORRUPT` / `.corrupt` rebuilds on reopen or partition reload before `compact`).
  - Added `test_pdb_empty_partition_shrink_and_lru_eviction` verifying LRU dirty eviction, `nbase_pdb_save` / reopen persistence, `compact`, `rebuild_hnsw_mt`, `search`, `search_batch`, `search_radius_batch`, `search_text`, `search_hybrid`, and subsequent inserts after partitions are drained to zero vectors via `nbase_pdb_delete_batch` and `nbase_pdb_delete_by_filter`, as well as shrinking the entire DB to zero active vectors.
- **Studio Batch Text Inclusion Parity (`studio/index.html`, `studio/app.js`, `docs/studio.md`)**:
  - The batch search panel now shows **Include text in results** for text and hybrid batches instead of hiding it and always sending `includeText: true`.
  - Every batch mode forwards the checkbox value; text and hybrid batches still enable searchable text by default, while an explicit choice is preserved across mode changes.
- **Clustered Index Concurrent `recluster` / `compact` TSan Stress Tests (`tests/test_clustered.c`)**:
  - Added `test_clustered_recluster_compact_tsan` exercising 3 concurrent reader threads (`nbase_clustered_contains_batch`, `nbase_clustered_search_radius_batch`, `nbase_clustered_find_similar_batch`, `nbase_clustered_search_batch_filtered`) while the writer alternates `nbase_clustered_delete_batch`, `nbase_clustered_compact`, `nbase_clustered_upsert_batch`, and `nbase_clustered_recluster`, followed by `.nbcl` save/load verification.
- **C++17 `PartitionedDatabase` Boundary & Handle Guard Coverage (`include/nbase.hpp`, `tests/test_cpp.cpp`)**:
  - Added `detail::require_handle` and avoided passing empty-vector `.data()` pointers in `Database::find_similar_radius_batch` and `PartitionedDatabase::find_similar_radius_batch`.
  - Expanded `test_partitioned_database` and `test_edge_cases_empty_dim_zero_and_moved_from` in `tests/test_cpp.cpp` to verify `k == 0` and `max_results == 0` across single, batch, text, hybrid, find-similar, and rerank wrappers alongside `NBASE_ERR_NOT_FOUND`, `NBASE_ERR_DIM_MISMATCH`, and non-finite distance handling.
- **Studio Include-Metadata Controls for Search & Batch (`studio/index.html`, `studio/app.js`, `docs/studio.md`, `README.md`)**:
  - Added **Include metadata in results** checkboxes (enabled by default) to both the search panel's advanced options and the batch search panel; vector, radius, hybrid, text, metadata and batch searches plus single and batch find-similar now forward the chosen `includeMetadata` value instead of always requesting metadata.
  - Unchecking the option hides metadata from result rows and reduces response size; batch text and hybrid searches also honour the shared batch metadata toggle.
- **Partitioned DB Metadata, Text & Manifest I/O Fault Tests (`tests/test_partitioned.c`)**:
  - Added `test_pdb_meta_text_save_io_fault_and_corrupt_recovery` verifying `NBASE_ERR_IO` handling and clean recovery when `p_0/meta.nbm.tmp`, `p_0/bm25.nbbm.tmp`, or `manifest.nbp.tmp` fails during `nbase_pdb_save`, plus `NBASE_ERR_CORRUPT` detection and recovery on corrupted `meta.nbm` and `bm25.nbbm` partition files.
- **LRU-Bounded Partitioned DB Benchmark Coverage (`bench/bench_nbase.c`, `docs/benchmarks.md`)**:
  - Added `bench_partitioned_lru` in `bench/bench_nbase.c` (8 partitions x 250 vectors, `max_active_partitions = 2`, `dim = 64`) measuring `nbase_pdb_add_batch`, `nbase_pdb_contains_batch`, `nbase_pdb_search_batch`, `nbase_pdb_search_radius_batch`, `nbase_pdb_find_similar_batch`, and `nbase_pdb_find_similar_radius_batch` alongside LRU `eviction_count` telemetry, and updated `docs/benchmarks.md`.
- **C++17 Wrapper Moved-From Batch Handle Guards (`include/nbase.hpp`, `tests/test_cpp.cpp`)**:
  - Added `detail::require_handle` checks before early `{}` returns on empty batch/query inputs across `Database`, `PartitionedDatabase`, `ClusteredDatabase`, `Lsh`, `IvfPq`, and `Bm25` (ensuring moved-from or default-constructed handles consistently throw `Error(NBASE_ERR_INVALID_ARG)`).
  - Expanded `test_edge_cases_empty_dim_zero_and_moved_from` in `tests/test_cpp.cpp` to assert empty-input moved-from error behavior across all affected batch wrappers.
- **Studio Find-Similar Text & Thread Parity (`studio/index.html`, `studio/app.js`, `docs/studio.md`, `README.md`)**:
  - Single and batch find-similar now honour the **Include text in results** option instead of always requesting searchable text, hiding text from result rows when disabled.
  - Added a **Similar threads** control (`0..64`, `0` = auto) to the search panel's advanced options and forwarded `threads` on `POST /api/search/similar`; invalid values are rejected before sending a request. The API explorer similar preset documents the thread and inclusion fields.
- **WAL Checkpoint & Idempotent Replay Documentation (`docs/database.md`, `docs/server.md`)**:
  - Documented atomic per-file snapshot ordering (`vectors.nbv` -> `hnsw.nbi` -> `meta.nbm` -> `bm25.nbbm`), `wal.nbw` preservation when `nbase_wal_checkpoint` fails mid-checkpoint with a storage I/O error, and idempotent WAL replay across partially checkpointed snapshots on `nbase_open` / `nbase_open_wal` / `nbased` restart.
- **IVF-PQ `id_map` Churn, Compaction & Concurrent TSan Stress Tests (`tests/test_ivfpq.c`)**:
  - Added `test_ivfpq_id_map_heavy_churn_compact_and_tsan` exercising growth above 200 entries, repeated delete/insert tombstone-clearing rehashes, repeated `compact` shrink (`cap > 64 && used * 4 < cap`) and zero-count reset, duplicate-ID `id_map` disable and `compact` rebuild, and concurrent TSan execution with 1 writer churning `upsert_batch`/`delete_batch`/`add`/`compact` alongside 3 readers calling `contains_batch`, `reconstruct_batch`, `search_radius`, and `find_similar_radius_batch`.
- **Automated Docker Backup Tooling Test Suite (`docker/tests/test_backup_tooling.py`, `CMakeLists.txt`, `.github/workflows/ci.yml`)**:
  - Added a dependency-free Python `unittest` suite backed by a stateful `ThreadingHTTPServer` mock verifying `docker/backup_manifest.py`, `docker/backup.py`, `docker/verify.py`, and `docker/restore.py`: end-to-end backup/verify/restore (`0`/`UINT64_MAX` IDs, 4-type metadata, `--upsert` metadata/text clearing, legacy backup without sidecar, empty DB), `413` split retries, `429` rate-limit retries, HTTP redirect rejection, concurrent mutation detection, strict JSON / duplicate ID / manifest SHA-256 validation, batch import splitting, and exit codes (`0`, `2`, `3`, `4`, `5`, `6`, `7`).
  - Integrated `docker/tests` into the CI `sdk-tests` job and registered optional `docker_backup_suite` in `ctest` when Python 3.10+ is available.
- **Studio Search Text Inclusion (`studio/index.html`, `studio/app.js`, `docs/studio.md`, `README.md`)**:
  - Added an **Include text in results** option to the search panel's advanced controls. Vector, radius, hybrid, text, and metadata searches now forward the chosen `includeText` value instead of always requesting searchable text.
  - The option is enabled by default to preserve existing results, and unchecking it reduces response size and hides text from result rows.
- **Studio Import Thread Control (`studio/index.html`, `studio/app.js`, `studio/style.css`, `docs/studio.md`, `README.md`)**:
  - NDJSON import now exposes a worker-thread count (`?threads`, `0..64`, `0` = auto) and forwards it on every batched `POST /api/vectors/import` request, matching the server option already supported for bulk add and upsert.
  - Invalid thread counts are rejected before file validation or any write, and the API explorer import preset documents the query parameter.
- **Partitioned DB Batched Search Traversal & Heavy LRU Eviction Tests (`src/partitioned.c`, `tests/test_partitioned.c`)**:
  - Generalized `pdb_vec_batch_across_targets_unlocked` and extracted `pdb_load_sorted_query_vecs_unlocked` / `pdb_find_similar_batch_common` so `nbase_pdb_search_batch` and `nbase_pdb_find_similar_batch` traverse target partitions once per query chunk using multi-threaded `nbase_search_batch` instead of evicting and reloading partitions per query.
  - Added `test_pdb_search_batch_heavy_lru_eviction_and_tsan` verifying 8 partitions with `max_active_partitions = 2`, dirty evicted partitions, `search_all_partitions` true/false, `partition_ids` subsets, duplicate query IDs, `UINT32_MAX` `k`, error edge cases, and concurrent TSan execution.
- **Partitioned DB Batched Radius Traversal & Heavy LRU Eviction Tests (`src/partitioned.c`, `tests/test_partitioned.c`)**:
  - Updated `nbase_pdb_search_radius_batch` and `nbase_pdb_find_similar_radius_batch` to share `pdb_radius_batch_across_targets_unlocked`, loading each target partition once per query chunk and running multi-threaded `nbase_search_radius_batch` inside each partition instead of evicting and reloading partitions for every query.
  - Updated `nbase_pdb_find_similar_radius_batch` to load source query vectors grouped by partition via `pdb_collect_sorted_refs_locked`, and capped per-partition scratch sizing by `max_target_active` (safe for large `max_results` such as `UINT32_MAX`).
  - Added `test_pdb_radius_batch_heavy_lru_eviction_and_tsan` covering 8 partitions with `max_active_partitions = 2`, dirty evicted partitions, `search_all_partitions` true/false, `partition_ids` subsets, duplicate query IDs, `UINT32_MAX` `max_results`, and concurrent TSan execution.

## [1.24.0] - 2026-12-14

O(1) IVF-PQ ID lookups, broader batch/radius benchmarks, WAL and persistence fault-injection, expanded C++17 and SDK coverage, Rust and .NET clients, and continued nbase Studio search, batch, rerank and filtered-delete parity.

### Added & Changed
- **Studio Filtered Delete Preview (`studio/index.html`, `studio/app.js`, `studio/style.css`, `docs/studio.md`, `README.md`)**:
  - The **Delete by filter** dialog now previews how many vectors match the current metadata filter through `POST /api/vectors/count`, refreshing as the filter is edited and reporting invalid or empty filters without sending a request.
  - The final confirmation uses the counted matches when available, so a broad delete is reviewed against the actual target set rather than the total number of vectors in the database.
- **C++17 Wrapper Dimension Guards & Edge-Case Tests (`include/nbase.hpp`, `tests/test_cpp.cpp`)**:
  - Added dimension checks against `stats().dim` in `IvfPq::add`, `IvfPq::search`, and `IvfPq::search_filtered` (throwing `Error(NBASE_ERR_DIM_MISMATCH)` / `Error(NBASE_ERR_INVALID_ARG)` consistently with `upsert_batch` and `search_radius`), and normalized empty `std::vector` pointers (`.empty() ? nullptr : .data()`) across C++17 vector/quantizer wrappers.
  - Added `test_edge_cases_empty_dim_zero_and_moved_from` in `tests/test_cpp.cpp` covering empty inputs, `dim == 0`, mismatched dimensions, and moved-from RAII handle behavior across `Database`, `PartitionedDatabase`, `ClusteredDatabase`, `Lsh`, `IvfPq`, `Bm25`, `Sq8`, `Bq`, `Pq`, and `HttpServer`.
- **Idempotent WAL Replay & Persistence Fault-Injection Tests (`src/nbase.c`, `tests/test_wal.c`, `tests/test_db.c`, `tests/test_ivfpq.c`, `tests/test_lsh.c`, `tests/test_clustered.c`, `tests/test_bm25.c`)**:
  - Updated `nbase_db_replay_vec`, `nbase_db_replay_delete`, `nbase_db_replay_meta`, and `nbase_db_replay_text` to replay idempotently over partially or fully checkpointed snapshots (e.g., if `nbase_wal_checkpoint` fails with `NBASE_ERR_IO` after writing `vectors.nbv` but before writing `hnsw.nbi`/`meta.nbm`/`bm25.nbbm` or resetting `wal.nbw`).
  - Added `test_wal_checkpoint_io_fault_preserves_wal_and_recovers` verifying WAL preservation and crash recovery across early and mid-checkpoint I/O failures, plus atomic save fault-injection tests for `nbase_save`, `nbase_ivfpq_save`, `nbase_lsh_save`, `nbase_clustered_save`, and `nbase_bm25_save`.
- **Studio Batch Search Text Parity (`studio/index.html`, `studio/app.js`, `docs/studio.md`, `README.md`)**:
  - Added an **Include text in results** option to batch search. Vector and radius batches now forward `includeText: true` when enabled, and the shared result renderer displays searchable text alongside metadata and vector previews.
  - Text and hybrid batches continue to always request searchable text, matching their result requirements.
- **IVF-PQ Internal ID Hash Map (`src/ivfpq.c`, `tests/test_ivfpq.c`)**:
  - Added an open-addressing `id -> (list_id, item_idx)` hash map inside `nbase_ivfpq_t` (maintaining `.nbiv` binary format and public API compatibility, with automatic fallback if duplicate IDs are inserted via `nbase_ivfpq_add` and rebuild on `compact` / `load`).
  - Eliminated `O(N)` inverted-list scans in `nbase_ivfpq_contains`, `nbase_ivfpq_contains_batch`, `nbase_ivfpq_delete`, `nbase_ivfpq_delete_batch`, `nbase_ivfpq_reconstruct[_batch]`, and `nbase_ivfpq_find_similar[_radius][_batch]`, cutting `contains_batch(8000)` in `bench_nbase` from `11.02 ms` to `~54 us` (~204x faster).
  - Added `test_ivfpq_id_map_swap_delete_reload_and_duplicates` covering swap-with-last deletions, `0ULL`/`UINT64_MAX` IDs, `upsert_batch`, `compact`, `.nbiv` reload, and duplicate-ID fallback/recovery.
- **Studio Batch ID Lookup (`studio/index.html`, `studio/app.js`, `docs/studio.md`, `README.md`)**:
  - The Vectors table filter now accepts comma- or space-separated IDs and resolves them in one `POST /api/vectors/get` request (up to 10,000 unique IDs), with metadata and text toggles honoured.
  - Batch lookup results show found records and mark missing IDs as **Not found**, with a found/total summary and the pager disabled while the lookup list is displayed.
- **Batch, Radius & Existence Benchmarks (`bench/bench_nbase.c`, `docs/benchmarks.md`)**:
  - Extended `bench/bench_nbase.c` to measure multi-threaded `NBASE_SEARCH_EXACT` `nbase_search_batch`, `nbase_search_radius_batch` (1/4/8 threads), `nbase_find_similar_batch`, `nbase_find_similar_radius_batch`, and `nbase_contains_batch`, as well as `contains_batch`, `search_radius_batch`, and `find_similar_radius_batch` on IVF-PQ, LSH, and Clustered indexes and `nbase_bm25_contains_batch`.
  - Updated `docs/benchmarks.md` to reflect the expanded benchmark coverage.
- **C++17 Wrapper API Parity (`include/nbase.hpp`, `tests/test_cpp.cpp`, `docs/api-reference.md`)**:
  - Added the remaining C11 utility and metadata wrappers in `namespace nbase`: `version`, `simd_backend`, `distance`, `distance_scalar`, `hybrid_rrf`, `kmeans_train` (`KMeansResult`), `MetaValue`, `MetaEntry`, and `get_meta` / `foreach_meta` / `get_all_meta` on both `Database` and `PartitionedDatabase` (with automatic string buffer growth in `get_meta`).
  - Expanded `tests/test_cpp.cpp` (`nbase_cpp_suite`) to exercise all newly wrapped C++17 functions and error paths, and updated `docs/api-reference.md`.
- **Studio Rerank Result Parity (`studio/index.html`, `studio/app.js`, `docs/studio.md`, `README.md`)**:
  - Added an **Include vectors** option to the rerank tool. The panel now forwards `includeVectors` to `POST /api/rerank` and renders vector previews alongside results.
  - Rerank results now use the shared result-detail renderer, so metadata and searchable text appear together instead of hiding the text whenever a record also has metadata, matching vector, batch, and find-similar results.
- **Documentation Sync (`docs/api-reference.md`, `docs/search-techniques.md`, `docs/benchmarks.md`)**:
  - Added `NBASE_OP_PREFIX` and `NBASE_OP_SUFFIX` to `docs/api-reference.md` and `docs/search-techniques.md`, and documented radius search and by-ID `find_similar` / `find_similar_radius` capabilities.
  - Synchronized the `include/nbase.hpp` C++17 RAII wrapper reference in `docs/api-reference.md` across `distance_batch`, `Database`, `PartitionedDatabase`, `ClusteredDatabase`, `Pq`, `IvfPq`, `Sq8`, `Bq`, `Lsh`, `Bm25`, and `HttpServer`.
  - Updated `docs/benchmarks.md` to document the additional subsystems and batch paths exercised by `bench/bench_nbase.c` beyond the `v1.0.0` reference baseline.
- **Rust & .NET SDKs (`sdk/rust/`, `sdk/dotnet/`, `.github/workflows/ci.yml`, `docs/sdks.md`, `sdk/README.md`, `README.md`)**:
  - Added a blocking Rust client (`nbase`) backed by `ureq` and `serde_json`, exposing the same REST surface as the Node.js and Python clients: vector CRUD and batch helpers, partial patches, metadata/text helpers, every search variant, distance/rerank, administration/cache actions, and NDJSON export/import. IDs use `u64`, and `NBaseClient::parse_id` converts decimal strings.
  - Added an async .NET 8 client (`NBase`) built on `HttpClient` and `System.Text.Json.Nodes`, with `ulong` IDs, `NBaseException` status/payload reporting, and the same endpoint surface. Both clients validate vectors, metadata, filters, batch limits, and option ranges locally, and reject HTTP redirects so API keys are not forwarded.
  - Added dependency-free test suites: Rust integration tests start mock TCP servers (`cargo test`), and the .NET console runner uses a fake `HttpMessageHandler` (`dotnet run --project sdk/dotnet/NBase.Tests`). Added `rust-sdk-tests` and `dotnet-sdk-tests` CI jobs, plus SDK docs and examples.
- **C++17 RAII Test Suite & `PartitionedDatabase::search_batch` Validation (`tests/test_cpp.cpp`, `include/nbase.hpp`, `CMakeLists.txt`, `.github/workflows/ci.yml`)**:
  - Added `tests/test_cpp.cpp` (`nbase_cpp_suite` via `ctest`, compiled with `-std=c++17 -Wall -Wextra -Wpedantic -Werror`) covering `nbase::Error`, `nbase::distance_batch`, `Database`, `PartitionedDatabase`, `ClusteredDatabase`, `IvfPq`, `Lsh`, `Sq8`, `Bq`, `Pq`, `Bm25`, and `HttpServer` (move semantics, RAII cleanup, WAL/mmap, metadata prefix/suffix & paginated queries, text/hybrid search, radius/by-ID search, and HTTP `/health`).
  - Updated `CMakeLists.txt` (`check_language(CXX)`) to automatically build and register `nbase_cpp_suite` when a C++ compiler is available, and updated `.github/workflows/ci.yml` (`C++17 pkg-config Test`) to compile and run `tests/test_cpp.cpp` against the installed `libnbase` package.
  - Fixed `PartitionedDatabase::search_batch` in `include/nbase.hpp` to return `{}` when `query_count == 0` (avoiding `NBASE_ERR_INVALID_ARG` from `out_counts == nullptr`), validate `dim`/`queries.size()`, and reuse `detail::unpack_batch_results`.
- **Studio Search Result Details (`studio/app.js`, `studio/style.css`, `docs/studio.md`)**:
  - Search, batch-search, and find-similar result rows now render metadata and searchable text on separate lines when both are present. Previously the text was dropped whenever a record had metadata, even though Studio requested both fields.
  - Result rows can shrink to fit the results column, with long text truncated to one line.
- **Partitioned DB Fault-Injection & Missing/Corrupt Partition Hardening (`src/partitioned.c`, `tests/test_partitioned.c`)**:
  - Updated `pdb_load_partition` to return `NBASE_ERR_CORRUPT` when a partition directory is missing (`NBASE_ERR_NOT_FOUND`) while `manifest.nbp` records `active_vectors > 0`, or when the reopened partition's `nbase_count` disagrees with `part->active_vectors`, preventing silent empty-partition creation out of sync with `id_map`.
  - Added `test_pdb_io_errors_corrupt_partition_and_recovery` covering `NBASE_ERR_IO` during LRU eviction in `nbase_pdb_add_batch_ex`, `nbase_pdb_upsert_batch_ex`, and `nbase_pdb_save` (verifying `out_added`, `out_applied`, `id_map`, and stats consistency plus clean recovery), corrupt `vectors.nbv`, missing evicted/active partition directories, and manifest-vs-partition vector count mismatches.
- **Studio Search Result Vectors (`studio/index.html`, `studio/app.js`, `studio/style.css`, `docs/studio.md`, `README.md`)**:
  - Added an **Include vectors in results** toggle to the search and batch-search advanced options. Studio forwards `includeVectors: true` to vector, radius, hybrid, text, metadata, batch-search, and find-similar requests, then renders the returned vectors as compact preview bars beside each match.
  - Advanced options stay visible in text and metadata modes so the result-vector toggle remains available everywhere; controls that do not apply to the active mode stay hidden.
- **Automated Node.js & Python SDK Tests & CI Integration (`sdk/nodejs/test/client.test.js`, `sdk/nodejs/package.json`, `sdk/python/tests/test_client.py`, `.github/workflows/ci.yml`, `docs/sdks.md`)**:
  - Added dependency-free Node.js (`node:test` + `node:http`) and Python (`unittest` + `http.server`) SDK test suites covering local input validation, full `uint64` ID and signed 64-bit metadata integer precision, HTTP redirect rejection, `prefix`/`suffix` filter operators, `searchMetadata`/`search_metadata` `offset` pagination, `patch`/`patchMany`, batch CRUD, search/distance/rerank helpers, NDJSON export/import, and `NBaseError` partial-write reporting.
  - Added `npm test` (`node --test`) to `sdk/nodejs/package.json`, a `sdk-tests` job to `.github/workflows/ci.yml`, and SDK test commands to `docs/sdks.md`.
- **BM25 Batch Existence Check (`include/nbase.h`, `include/nbase.hpp`, `src/bm25.c`, `tests/test_bm25.c`, `docs/api-reference.md`)**:
  - Added single-lock `nbase_bm25_contains_batch` and C++17 RAII `Bm25::contains_batch` for batch document existence checks (completing `contains_batch` parity across all standalone indexes).
  - Added `test_bm25_contains_batch_and_tsan` covering validation, edge cases (`count == 0`, `0ULL`/`UINT64_MAX`, tombstones, duplicates), post-compact checks, and concurrent TSan readers/writers.
- **LSH Batch Existence & By-ID Radius Search (`include/nbase.h`, `include/nbase.hpp`, `src/lsh.c`, `tests/test_lsh.c`, `docs/api-reference.md`)**:
  - Added single-lock `nbase_lsh_contains_batch`, `nbase_lsh_find_similar_radius`, and parallel work-stealing `nbase_lsh_find_similar_radius_batch` (sharing `lsh_find_similar_internal` / `lsh_find_similar_batch_internal`), plus C++17 RAII `Lsh::contains_batch`, `Lsh::find_similar_radius`, and `Lsh::find_similar_radius_batch`.
  - Added `test_lsh_contains_batch_and_find_similar_radius_tsan`.
- **Studio Find Similar Parity (`studio/app.js`, `docs/studio.md`, `docs/server.md`)**:
  - The Vectors row **Find similar** action now uses `POST /api/vectors/:id/similar`, so it forwards the same advanced options as multi-ID find-similar: metadata `filters`, distance `metric`, search `mode`, `efSearch`, `maxDistance`, and `skipCache`. The previous `GET` request only forwarded `k` and `maxDistance`, silently ignoring the filter and engine controls.
  - Extracted shared option/body builders for both similar flows, and documented the `GET`/`POST` parameter split for `/api/vectors/:id/similar`.
- **Studio Distance, Rerank & Bulk Create (`studio/index.html`, `studio/app.js`, `studio/style.css`, `docs/studio.md`, `README.md`)**:
  - Added a **Distance & rerank** panel. The distance tab calls `POST /api/distance` with a query vector and up to 10,000 candidate vectors, forwards any supported metric, and renders each computed distance. The rerank tab calls `POST /api/rerank` with existing `{id, distance}` candidates and supports `standard`, `diversity` (MMR `lambda`), and `weighted` (metadata `weights`) methods, an optional result limit, and metadata/text enrichment.
  - Added **Bulk add** to the Vectors toolbar: paste a JSON array of records, choose add or upsert mode and a thread count, and Studio validates every record (unsigned 64-bit ID, float32 vector with the database dimension, scalar metadata, string text), splits large arrays into bounded batches, retries rate-limited requests, and reports progress through the task bar. Add mode surfaces duplicate-ID conflicts; upsert mode replaces matching records.
  - Added a **Distance & rerank** sidebar entry and `#tools` anchor, plus tool-mode switching that keeps the distance and rerank forms in sync with their active tab.
- **Studio Icon System (`studio/index.html`, `studio/app.js`, `studio/style.css`)**:
  - Replaced the mixed Unicode glyphs with one inline SVG sprite (36 symbols, 24×24 viewBox, 1.8px `currentColor` strokes, round caps/joins) rendered through a shared `icon()` helper.
  - Added size tokens (`icon-xs` 11px, `icon-sm` 13px, `icon-md` 19px, plus per-context sizes for nav, metrics, toolbar, row actions, pagination, and modals) so every icon is optically aligned instead of inheriting mismatched font metrics.
  - The metadata filter accordions now use the same chevron as the icon set instead of text `＋`/`−` glyphs.
- **Studio Search, Delete & Metrics Feature Parity (`studio/index.html`, `studio/app.js`, `studio/style.css`, `docs/studio.md`)**:
  - Added a **Radius** search mode (`POST /api/search/radius`) with required radius and max-results fields alongside vector, text, hybrid, and metadata search.
  - Added advanced search options: search mode (`auto`/`exact`/`hnsw`), `efSearch`, `skipCache`, hybrid `rrfK`, and reranking with `weighted` + `rerankWeights` (plus the existing `standard` and `diversity` methods), with controls shown only for the modes that accept them.
  - Added offset/page-size controls and a result pager for `POST /api/search/metadata`, rendering the server's `total`/`offset`/`limit` values.
  - Added **Find similar** for up to 1,000 selected IDs through `POST /api/search/similar`, grouping results by source vector.
  - Added **Delete by filter** (`POST /api/vectors/delete` with `filters`) behind a confirmation modal that reports the deleted count.
  - Added a live Prometheus panel scraping `GET /metrics` on every overview refresh (requests, errors, searches, keep-alive, vectors, tombstones, HNSW nodes, text docs, memory, cache, and latency percentiles).
  - Completed the API explorer presets with import, radius search, `/metrics`, delete-by-filter, and per-ID `PUT`/`PATCH`/`DELETE`.
  - Fixed `[hidden]` elements remaining visible when a class set `display: grid/flex` (`[hidden]{display:none!important}`).
- **Studio REST API Parity, Round 2 (`studio/index.html`, `studio/app.js`, `docs/studio.md`)**:
  - Completed the API explorer preset list (62 presets grouped by server, vector, metadata/text, search, graph, and admin) with per-ID `GET`/`PUT`/`PATCH`/`DELETE` metadata and text, `GET /api/vectors/:id/exists`, `GET`/`POST /api/vectors/:id/similar`, bulk `POST`/`PATCH /api/vectors/metadata`, `POST /api/vectors/text`, `DELETE /api/vectors`, batch search, `GET /api/vectors/export`, and `POST /api/admin/cache`, plus a `HEAD` method option.
  - The row **Find similar** action now calls `GET /api/vectors/:id/similar` directly and renders the neighbours, instead of copying the vector into the query box.
  - Multi-ID **Find similar** now forwards `filters`, `metric`, `maxDistance`, `mode`, `efSearch`, and `skipCache` from the search panel to `POST /api/search/similar`, and the row action forwards `maxDistance` to `GET /api/vectors/:id/similar`.
  - Batch search now forwards `mode`, `efSearch`, `skipCache`, `metric`, and hybrid `rrfK` through a new Advanced search options group on `POST /api/search/{,radius/,text/,hybrid/}batch`.
  - Added a **Filter only** export that counts matching vectors with `POST /api/vectors/count`, pages their IDs through `POST /api/search/metadata`, and streams them as NDJSON with `POST /api/vectors/export`.
- **Studio Vectors Table Filtering & Paging (`studio/index.html`, `studio/app.js`, `studio/style.css`, `docs/studio.md`)**:
  - The Vectors table filter now accepts metadata JSON (an object or a condition array) and runs it server-side through `POST /api/search/metadata`, with paging and match counts instead of only matching IDs on the current page.
  - Added a page-size selector (6/20/50/100 rows) next to the table pager, kept in sync with **Show 20**.
  - **Select all** now works on a metadata-filtered result set by paging matching IDs through `POST /api/search/metadata`, and the **Delete by filter** modal prefills the table filter when it is valid metadata JSON.
  - Batch vector search now forwards an optional `maxDistance`, matching the single vector search panel.
- **IVF-PQ Batch Existence & By-ID Radius Search (`include/nbase.h`, `include/nbase.hpp`, `src/ivfpq.c`, `tests/test_ivfpq.c`, `docs/api-reference.md`)**:
  - Added single-lock `nbase_ivfpq_contains_batch`, `nbase_ivfpq_find_similar_radius`, and parallel work-stealing `nbase_ivfpq_find_similar_radius_batch` (sharing `ivfpq_find_similar_internal` / `ivfpq_find_similar_batch_internal`), plus C++17 RAII `IvfPq::contains_batch`, `IvfPq::find_similar_radius`, and `IvfPq::find_similar_radius_batch`.
  - Added `test_ivfpq_contains_batch_and_find_similar_radius_tsan`.
- **Single-Lock HTTP Batch ID Validation (`src/http_server.c`)**:
  - Added shared `http_check_ids_existence` helper backed by `nbase_contains_batch` and eliminated per-ID `nbase_contains` lock loops across `POST /api/vectors/batch`, `POST /api/import`, `POST /api/export`, `POST /api/metadata/batch/get`, `POST /api/rerank` (standard), and `POST /api/search/similar`.
- **Clustered Index Batch Existence & By-ID Radius Search (`include/nbase.h`, `include/nbase.hpp`, `src/clustered.c`, `tests/test_clustered.c`, `docs/api-reference.md`)**:
  - Added single-lock `nbase_clustered_contains_batch`, `nbase_clustered_find_similar_radius`, and parallel work-stealing `nbase_clustered_find_similar_radius_batch` (sharing `cl_find_similar_internal` / `cl_find_similar_batch_internal`), plus C++17 RAII `ClusteredIndex::contains_batch`, `ClusteredIndex::find_similar_radius`, and `ClusteredIndex::find_similar_radius_batch`.
  - Added `test_clustered_contains_batch_and_find_similar_radius_tsan`.
- **WAL Batch Delete, Filter Delete, Compact & Metadata/Text Delete Crash-Recovery Tests (`tests/test_wal.c`)**:
  - Added `test_wal_delete_batch_filter_compact_and_meta_text_delete_recovery` covering crash recovery across `nbase_add_batch`, `nbase_upsert_batch`, `nbase_update_meta_batch`, `nbase_delete_meta_batch`, `nbase_delete_text_batch`, `nbase_delete_batch`, `nbase_delete_by_filter`, and `nbase_compact`.
- **AVX2 2-Way Indexed Hamming Kernel (`src/distance.c`, `tests/test_distance.c`)**:
  - Added `hamming_indexed_batch_avx2` (2-way unrolled with 16-float inner loop and `_mm_prefetch`) and wired `NBASE_METRIC_HAMMING` into `distance_indexed_batch_avx2`, completing full AVX2 indexed-batch parity across all 7 distance metrics.
  - Added signed-zero (`+0.0f` vs `-0.0f`) and `NaN` edge assertions for indexed Hamming in `test_distance_indexed_batch_all_metrics_and_dims`.
- **Native By-ID Radius & Single-Lock Batch Check in HTTP Server & CLI (`src/http_server.c`, `apps/nbase_cli.c`, `tests/test_server.c`)**:
  - Updated `GET /api/vectors/:id/similar`, `POST /api/vectors/:id/similar`, `nbase-cli find-similar --max-distance`, and `nbase-cli find-similar-batch --max-distance` to invoke `nbase_find_similar_radius` and `nbase_find_similar_radius_batch` directly instead of post-filtering top-`k` results.
  - Updated `POST /api/search/similar` to validate all IDs in one lock via `nbase_contains_batch` and execute `nbase_find_similar_radius_batch` when `maxDistance` is provided.
- **Parallel By-ID Radius Batch Search (`include/nbase.h`, `include/nbase.hpp`, `src/nbase.c`, `src/partitioned.c`, `tests/test_db.c`, `tests/test_partitioned.c`, `docs/api-reference.md`)**:
  - Added parallel work-stealing `nbase_find_similar_radius_batch` (reusing shared `db_dispatch_radius_batch_unlocked` & `radius_batch_worker` with `exclude_ids`) and `nbase_pdb_find_similar_radius_batch`, plus C++17 RAII `Database::find_similar_radius_batch` and `PartitionedDatabase::find_similar_radius_batch`.
  - Added `test_db_find_similar_radius_batch_and_tsan` and `test_pdb_find_similar_radius_batch_multi_partition_and_tsan`.
- **Node.js & Python SDK Filter & Pagination Parity (`sdk/nodejs/`, `sdk/python/`)**:
  - Updated client-side filter validation and TypeScript definitions in both SDKs to support `"prefix"` (`"startsWith"`, `"starts_with"`) and `"suffix"` (`"endsWith"`, `"ends_with"`) string operators.
  - Added `offset` validation and request forwarding to `searchMetadata` (Node.js) and `search_metadata` (Python).
- **By-ID Radius Search (`include/nbase.h`, `include/nbase.hpp`, `src/nbase.c`, `src/partitioned.c`, `tests/test_db.c`, `tests/test_partitioned.c`, `docs/api-reference.md`)**:
  - Added `nbase_find_similar_radius` and `nbase_pdb_find_similar_radius` (plus C++17 `Database::find_similar_radius` and `PartitionedDatabase::find_similar_radius`), finding neighbors within `max_distance` of an existing ID while automatically excluding the source ID and supporting all `nbase_search_opts_t` / `nbase_pdb_search_opts_t` options.
  - Added `test_db_find_similar_radius_and_tsan` and `test_pdb_find_similar_radius_multi_partition_and_tsan`.
- **Single-Lock Batch Existence Checks (`include/nbase.h`, `include/nbase.hpp`, `src/nbase.c`, `src/partitioned.c`, `src/http_server.c`, `apps/nbase_cli.c`)**:
  - Added `nbase_contains_batch` and `nbase_pdb_contains_batch` (plus C++17 `Database::contains_batch` and `PartitionedDatabase::contains_batch`), checking up to hundreds of thousands of IDs under a single read lock / partition ID map lookup without loading evicted partitions.
  - Updated `POST /api/vectors/exists` and `nbase-cli exists` to use `nbase_contains_batch` instead of per-ID lock acquisition.
  - Added `test_db_contains_batch_and_tsan` and `test_pdb_contains_batch_and_tsan`.
- **Metadata String Prefix & Suffix Filter Operators (`include/nbase.h`, `src/meta.c`, `src/http_server.c`, `apps/nbase_cli.c`, `tests/test_meta.c`, `tests/test_server.c`, `docs/server.md`)**:
  - Added `NBASE_OP_PREFIX` and `NBASE_OP_SUFFIX` to `nbase_meta_op_t` and implemented string prefix/suffix matching in `src/meta.c`.
  - Exposed `"prefix"` (`"startsWith"`, `"starts_with"`) and `"suffix"` (`"endsWith"`, `"ends_with"`) in HTTP JSON filter parsing and `nbase-cli --filter`.
  - Added `test_meta_prefix_and_suffix_filters` and `test_http_server_meta_prefix_suffix_filters`.
- **CLI `find-similar --max-distance` & `patch` Metadata Modes (`apps/nbase_cli.c`, `docs/server.md`)**:
  - Added `--max-distance <D>` radius filtering to `nbase-cli find-similar` and `nbase-cli find-similar-batch` for parity with the HTTP `/similar` endpoints.
  - Added `--replace-meta` (full metadata replacement, clearing when `{}`) and `--clear-meta` to `nbase-cli patch` for parity with `PATCH /api/vectors/:id`.
- **Partitioned DB Batch Write Reporting & Partial-Write Sync (`include/nbase.h`, `include/nbase.hpp`, `src/partitioned.c`, `tests/test_partitioned.c`, `docs/api-reference.md`)**:
  - Added `nbase_pdb_add_batch_ex` (`out_added`) and `nbase_pdb_upsert_batch_ex` (`out_applied`) matching `nbase_add_batch_ex` / `nbase_upsert_batch_ex`.
  - Updated `pdb_add_batch_unlocked` and `nbase_pdb_upsert_batch_ex` to use `nbase_add_batch_ex` / `nbase_upsert_batch_ex`, keeping `pdb->id_map`, partition counts, and `dirty` flags consistent even on partial failures mid-batch.
  - Added C++17 RAII `add_batch_ex` and `upsert_batch_ex` methods on both `Database` and `PartitionedDatabase`.
  - Added `test_pdb_add_upsert_batch_ex_and_tsan`.
- **IVF-PQ Reconstruction & `find_similar` Parity (`include/nbase.h`, `include/nbase.hpp`, `src/ivfpq.c`, `tests/test_ivfpq.c`, `docs/api-reference.md`)**:
  - Added `nbase_ivfpq_reconstruct`, `nbase_ivfpq_reconstruct_batch`, `nbase_ivfpq_find_similar`, and parallel work-stealing `nbase_ivfpq_find_similar_batch` (reusing `ivfpq_search_batch_worker` with `exclude_ids` and per-worker `ivfpq_search_scratch_t`).
  - Added matching C++17 RAII `IvfPq::reconstruct`, `IvfPq::reconstruct_batch`, `IvfPq::find_similar`, and `IvfPq::find_similar_batch` methods.
  - Added `test_ivfpq_reconstruct_and_find_similar_batch_tsan` covering reconstruction, batch missing-ID handling, self-exclusion, custom filters, parallel thread parity, and concurrent TSan reads/writes.
- **Paginated Metadata Queries (`include/nbase.h`, `include/nbase.hpp`, `src/nbase.c`, `src/partitioned.c`, `src/http_server.c`, `apps/nbase_cli.c`)**:
  - Added `nbase_query_meta_ex` and `nbase_pdb_query_meta_ex` supporting `offset`, `limit`, and `out_total` (including `limit == 0` total-count fast paths without sorting or temporary allocation, and `out_total == NULL` per-partition cap optimization in `nbase_pdb_query_meta_ex`). `nbase_query_meta` and `nbase_pdb_query_meta` now delegate to the `_ex` implementations.
  - Added matching `Database::query_meta(filter, offset, limit, out_total)` and `PartitionedDatabase::query_meta(filter, offset, limit, out_total)` C++17 RAII overloads.
  - Added `"offset"` request parsing (`400` on invalid/negative values) and `"total"`, `"offset"`, `"limit"` response fields to `POST /api/search/metadata`, plus `--offset <N>` and `"total"`/`"offset"`/`"limit"` output to `nbase-cli search-meta`.
- **Tests & Docs (`tests/test_db.c`, `tests/test_partitioned.c`, `tests/test_server.c`, `docs/api-reference.md`, `docs/server.md`)**:
  - Added `test_db_query_meta_pagination_and_tsan`, `test_pdb_query_meta_pagination_multi_partition_and_tsan`, and `test_http_server_search_metadata_pagination`.

## [1.23.0] - 2026-11-29

nbase Studio browser UI, Docker Studio/nginx deployment with backup, restore and verify tooling, full `uint64` JSON IDs and lossless float32 output, configurable HTTP body/response limits, explicit partial-write reporting, corrupt-HNSW self-repair, and substantially expanded Node.js/Python SDK coverage.

### Added & Changed
- **nbase Studio (`studio/`)**: Added a self-contained browser application served by the Docker image, with multiple saved connection profiles per browser; vector create, edit, delete, lookup and bulk deletion; bulk metadata and searchable-text updates; NDJSON export/import; vector, BM25 text, hybrid and metadata search with filters; vector, radius, text and hybrid batch search; k-NN relationship and community analytics; rolling latency and query-cache telemetry; an interactive API playground; and maintenance actions for save, WAL checkpoint, compaction, HNSW rebuild and query cache. Export and batch search split requests when server or Studio response limits require it.
- **Docker Deployment (`Dockerfile`, `docker/`, `docker-compose.yml`, `.env.example`)**: The image now runs `nbased` behind `nginx-light` on port `80`, serving Studio and proxying `/api/*`, `/health`, `/stats` and `/metrics` from the same origin with security headers and a 64 MiB request ceiling. Added `docker/run.sh` (build, recreate, health wait, rollback on failed replacement), `docker/backup.sh`, `docker/restore.sh` and `docker/verify.sh` backed by Python tooling that validates records, checks the ID set and dimensions, writes a SHA-256 manifest sidecar, retries oversized exports in smaller ID batches, and uses distinct exit codes for partial or uncertain restores. Compose and the scripts share `NBASE_IMAGE`, `NBASE_CONTAINER`, `NBASE_VOLUME`, `STUDIO_PORT`, `STUDIO_BIND` and the `nbase_studio_data` volume.
- **HTTP Server (`src/http_server.c`, `apps/nbased.c`, `include/nbase.h`)**: Added `max_response_bytes` / `NBASE_MAX_RESPONSE_BYTES` / `--max-response-bytes` (default 64 MiB) and `NBASE_MAX_BODY_BYTES` / `--max-body-bytes` (default 8 MiB, Docker ceiling 64 MiB); oversized NDJSON exports now return `413` and page capacity adapts to the configured response limit. `GET /health` now validates database stats and returns `503` when unavailable or inconsistent. Added `Access-Control-Max-Age: 600`, CORS origin validation, duplicate `Content-Length`/`Authorization` rejection, and changed `/api/admin/save` to checkpoint the WAL before falling back to `nbase_save`.
- **Full `uint64` IDs & Lossless Vectors (`src/json.c`, `src/nbase_json.h`, `src/http_server.c`, `apps/nbase_cli.c`)**: The JSON parser now records exact `uint64` values, so IDs across the full unsigned 64-bit range round-trip through the REST API without precision loss. Vector fields in JSON responses, NDJSON exports and CLI output use nine significant digits so float32 values survive parse/restore exactly.
- **Batch Write Safety (`src/nbase.c`, `src/store.c`, `src/wal.c`, `include/nbase.h`)**: Added `nbase_add_batch_ex` and `nbase_upsert_batch_ex` (with `out_added` / `out_applied`) plus `nbase_store_restore_slot`; failed HNSW batch inserts now rebuild the index, falling back to disabling it only if the rebuild fails. WAL batch appends now truncate back to the pre-append offset and restore `next_seq` on write/`fsync` failure. REST bulk add/import preflight duplicate IDs and metadata and return `409` without writing, while failures after mutations return `{"partial":true,"vectors_written":N}`; batch deletes report the `deleted` count on error.
- **Metadata & Patch Semantics (`src/http_server.c`, `docs/server.md`)**: Reject empty keys and the reserved keys `__proto__`, `constructor` and `prototype` in metadata and filters, and validate `exists` values and uint64 metadata before writing. Upsert/patch with an explicit empty metadata object clears metadata, `text: null` clears searchable text, `replaceMetadata: true` replaces the full metadata object, and omitted fields remain unchanged.
- **HNSW Recovery (`src/nbase.c`, `src/hnsw.c`)**: A corrupt HNSW index, or one whose node counts disagree with the vector store, is rebuilt from active vectors on open; the old file is preserved as `hnsw.nbi.corrupt.<pid>.<n>` and the rebuilt index is written atomically. Unsupported index file versions now return `NBASE_ERR_UNSUPPORTED` instead of being treated as corruption, so they are not overwritten.
- **Node.js & Python SDKs (`sdk/`)**: Expanded both clients to cover vector/metadata/text CRUD and batch helpers, `exists`, `patch`/`patch_many` (merge or replace metadata, clear metadata/text), metadata scans, similar-by-ID, single and batch radius, text and hybrid batch search, relationships, communities, distance, rerank, maintenance/cache administration, and NDJSON export/import. Added local validation for IDs, float32 vectors, `k`, batch sizes, filters, radius limits and reranking options; IDs accept strings or `bigint` in Node.js and integers or decimal strings in Python; Node.js preserves response integers beyond `Number.MAX_SAFE_INTEGER` as decimal strings and rejects HTTP redirects so API keys are never forwarded to another host.
- **Docs & CLI (`README.md`, `docs/`, `apps/nbase_cli.c`)**: Documented Studio, Docker Compose and `docker/run.sh` usage, backup/restore/verify workflows and exit codes, body/response limits, `uint64` ID handling, metadata filter operators, partial-write responses, HNSW recovery and float32 precision. `nbase-cli` now emits vectors with nine significant digits.

## [Node.js SDK 1.0.0] - 2026-11-28

### Added & Changed
- Added Python and Node.js SDK clients for the `nbased` REST API. The Node.js client replaces the former embedded TypeScript API under the existing npm package name `@n2flowjs/nbase`, a breaking API change. Published npm `1.0.0`; its release workflow uses isolated `npm-v*` tags so npm releases do not trigger native C releases.

## [1.22.0] - 2026-11-27

Parallel `search_radius_batch` parity across standalone clustered, IVF-PQ, and LSH indexes, reusable IVF-PQ worker scratch buffers & partial probe selection, SIMD-batched HNSW upper-layer greedy descent, `maxDistance` support across all HTTP `similar` endpoints, and enriched batch CLI `get-batch` / `export`.

### Added & Changed
- **Standalone Index `search_radius_batch` Parity (`include/nbase.h`, `include/nbase.hpp`, `src/clustered.c`, `src/ivfpq.c`, `src/lsh.c`)**:
  - Added `nbase_clustered_search_radius_batch`, `nbase_ivfpq_search_radius_batch`, and `nbase_lsh_search_radius_batch` sharing unified internal batch dispatch with `*_search_batch_filtered` and validating `!isfinite(max_distance)` before `query_count == 0U`.
  - Added matching C++17 RAII methods `ClusteredDatabase::search_radius_batch`, `IvfPq::search_radius_batch`, and `Lsh::search_radius_batch`.
- **IVF-PQ & HNSW Search Performance (`src/ivfpq.c`, `src/hnsw.c`)**:
  - Eliminated per-query heap allocations inside IVF-PQ searches via per-worker reusable `ivfpq_search_scratch_t` buffers (`malloc`-free single-query stack fast paths) and $O(\text{eff\_probe} \cdot \text{nlist})$ partial selection when `eff_probe <= 8 && nlist > 8`.
  - Replaced scalar upper-layer greedy neighbor loops across `nbase_hnsw_insert`, `hnsw_mt_worker`, and `nbase_hnsw_search` with `hnsw_greedy_step_neighbors` backed by `nbase_distance_indexed_batch`.
- **HTTP/1.1 Server & CLI Parity (`src/http_server.c`, `apps/nbase_cli.c`)**:
  - Added optional `maxDistance` radius filtering (returning HTTP `400` on non-finite/invalid values) to `GET /api/vectors/:id/similar`, `POST /api/vectors/:id/similar`, and `POST /api/search/similar`.
  - Added `[--include-vectors|--no-vectors] [--include-meta] [--include-text]` to `nbase-cli get-batch` (via `nbase_get_text_batch` & `nbase_foreach_meta`) and upgraded `nbase-cli export` to 256-ID chunked `nbase_get_batch` + `nbase_get_text_batch` with `[--include-vectors|--no-vectors] [--include-meta|--no-meta] [--include-text|--no-text]`.
- **Tests (`tests/test_db.c`, `tests/test_clustered.c`, `tests/test_ivfpq.c`, `tests/test_lsh.c`, `tests/test_server.c`)**:
  - Updated `nbase_version()` assertion to `"1.22.0"` and added `test_clustered_search_radius_batch_and_tsan`, `test_lsh_search_radius_batch_and_tsan`, `test_ivfpq_search_radius_batch_and_tsan`, and `test_http_server_similar_max_distance` (`141` total tests).

## [1.21.0] - 2026-11-27

Batch radius search (`nbase_search_radius_batch` & `nbase_pdb_search_radius_batch`) and standalone `find_similar_batch` parity (`nbase_clustered_find_similar_batch` & `nbase_lsh_find_similar_batch`) across C11 & C++17, AVX2 indexed batch Manhattan/Chebyshev + filtered exact/MMR SIMD batching, `POST /api/search/radius/batch` & `/api/search/batch` `maxDistance`, and CLI `find-similar-batch` + `search-batch --max-distance`.

### Added & Changed
- **Radius Batch & Index Find-Similar Batch Parity (`include/nbase.h`, `include/nbase.hpp`, `src/nbase.c`, `src/partitioned.c`, `src/clustered.c`, `src/lsh.c`)**:
  - Added parallel work-stealing `nbase_search_radius_batch` (`nbase_db_t`), `nbase_pdb_search_radius_batch` (`nbase_pdb_t`), `nbase_clustered_find_similar_batch` (`nbase_clustered_t`), and `nbase_lsh_find_similar_batch` (`nbase_lsh_t`) with matching C++17 RAII wrappers `Database::search_radius_batch`, `PartitionedDatabase::search_radius_batch`, `ClusteredDatabase::find_similar_batch`, and `Lsh::find_similar_batch`.
- **SIMD Indexed Distance, Filtered Exact Scan & MMR Optimization (`src/distance.c`, `src/store.c`, `src/rerank.c`)**:
  - Added 2-row unrolled AVX2 `manhattan_indexed_batch_avx2` and `chebyshev_indexed_batch_avx2` kernels with `_mm_prefetch` to `nbase_distance_indexed_batch`.
  - Pre-reserved `nbase_heap_t` and batched filtered exact scans in 64-slot `nbase_distance_indexed_batch` chunks (`exact_flush_filtered_slots`) inside `src/store.c`.
  - Batched pairwise diversity distance updates inside `nbase_rerank_mmr` (`mmr_update_pairwise_min_div` via `nbase_distance_indexed_batch`).
- **HTTP/1.1 Server & CLI Parity (`src/http_server.c`, `apps/nbase_cli.c`)**:
  - Added `POST /api/search/radius/batch` (`handle_search_radius_batch`) and optional `"maxDistance"` support in `POST /api/search/batch` via shared `handle_vector_batch_search_common` with `"threads"` and 2D batch enrichment.
  - Added `--max-distance <D>` to `nbase-cli search-batch` and new `nbase-cli find-similar-batch` supporting CSV IDs, `--threads`, `--filter`, `--metric`, `--exact`, `--ef`, and `--include-vectors` / `--include-meta` / `--include-text`.
- **Tests (`tests/test_db.c`, `tests/test_partitioned.c`, `tests/test_clustered.c`, `tests/test_lsh.c`, `tests/test_server.c`)**:
  - Updated `nbase_version()` assertion to `"1.21.0"` and added `test_db_search_radius_batch_and_filtered_exact_tsan`, `test_pdb_search_radius_batch_multi_partition_and_tsan`, `test_clustered_find_similar_batch_and_tsan`, `test_lsh_find_similar_batch_and_tsan`, and `test_http_server_radius_batch_and_search_batch_max_distance`.

## [1.20.0] - 2026-11-27

Parallel `find_similar_batch` parity for Single-DB and Partitioned DB (C11 & C++17), batched HNSW neighbor evaluation & generation-stamped traversal optimization, parallel `POST /api/search/similar` + unified 2D batch HTTP enrichment, and CLI `--include-*` flags across batch search commands.

### Added & Changed
- **By-ID `find_similar_batch` Parity (`include/nbase.h`, `include/nbase.hpp`, `src/nbase.c`, `src/partitioned.c`)**:
  - Added parallel work-stealing `nbase_find_similar_batch` (`nbase_db_t`) and partition-grouped `nbase_pdb_find_similar_batch` (`nbase_pdb_t`) supporting `meta_filter`, metric override, `ef_search`, `mode`, and `num_threads`, plus C++17 RAII `Database::find_similar_batch` and `PartitionedDatabase::find_similar_batch` methods.
- **HNSW Traversal & Pruning Optimization (`src/nbase_internal.h`, `src/hnsw.c`)**:
  - Added `nbase_heap_reserve`, upgraded `hnsw_visited_t` to 16-bit generation marks (`uint16_t *marks`) with zero-alloc single-query `stack_bits[256]` (covering graphs up to 16,384 nodes), batched 32-slot neighbor distance computation (`hnsw_eval_neighbor_batch` via `nbase_distance_indexed_batch`) in `search_layer` & `search_layer_mt`, batched 64-slot pruning in `shrink_connections`, and added `stack_tmp[256]` in `nbase_hnsw_search`.
- **HTTP/1.1 Server & CLI Batch Search Parity (`src/http_server.c`, `apps/nbase_cli.c`)**:
  - Added `"threads"` (`0..64`) + `nbase_find_similar_batch` execution to `POST /api/search/similar`, and unified 2D batch enrichment (`append_result_batch_json` / `append_scored_batch_json` issuing one `http_batch_enrich_load` per batch response) across `/api/search/batch`, `/api/search/similar`, `/api/search/text/batch`, and `/api/search/hybrid/batch`.
  - Added `--include-vectors`, `--include-meta`, and `--include-text` options to `nbase-cli search-batch`, `search-text-batch`, and `search-hybrid-batch` backed by shared `cli_print_batch_results_json`.
- **Tests (`tests/test_db.c`, `tests/test_partitioned.c`, `tests/test_hnsw.c`, `tests/test_server.c`)**:
  - Updated `nbase_version()` assertion to `"1.20.0"` and added `test_db_find_similar_batch_and_tsan`, `test_pdb_find_similar_batch_multi_partition_and_tsan`, `test_hnsw_batched_cosine_and_metric_override_recall`, and `test_http_server_similar_batch_threads_and_2d_enrich`.

## [1.19.0] - 2026-11-27

Filtered parallel `search_batch_filtered` across Clustered, IVF-PQ, LSH & BM25 (C11 & C++17), AVX2+FMA 4-row `nbase_distance_indexed_batch` kernel with software prefetching & LSH/Clustered hot-path optimization, HTTP batch text/enrichment on `/api/vectors/get`, `/api/vectors/export`, and `/api/rerank`, and CLI `search-text` / `search-hybrid` `--json` & `--include-*` flags.

### Added & Changed
- **Filtered Batch Search Parity (`include/nbase.h`, `include/nbase.hpp`, `src/clustered.c`, `src/ivfpq.c`, `src/lsh.c`, `src/bm25.c`)**:
  - Added `nbase_clustered_search_batch_filtered`, `nbase_ivfpq_search_batch_filtered`, `nbase_lsh_search_batch_filtered`, and `nbase_bm25_search_batch_filtered` (with unfiltered `*_search_batch` delegating cleanly to `NULL, NULL` predicates), plus matching C++17 `search_batch_filtered` RAII methods on `nbase::ClusteredDatabase`, `nbase::IvfPq`, `nbase::Lsh`, and `nbase::Bm25`.
- **SIMD Indexed Distance & LSH/Clustered Hot-Path Optimization (`src/nbase_internal.h`, `src/distance.c`, `src/lsh.c`, `src/clustered.c`)**:
  - Added `nbase_distance_indexed_batch` with 4-row unrolled AVX2+FMA + `_mm_prefetch` kernels for Euclidean, Squared Euclidean, Cosine (single query norm computation), and Inner Product over scattered slot indices, plus non-NEON scalar cosine fallback.
  - Optimized `lsh_search_core_unlocked` with partial selection of the smallest `max_flips` margins (replacing per-table `qsort`), 16-bit batch scratch generation stamps (`uint16_t`), stack bitsets (`stack_bits[512]`) replacing per-query heap `calloc`, hoisted store arrays, and 64-slot batched indexed distance evaluation (`lsh_flush_candidates`).
  - Optimized `cl_search_unlocked` with stack probe/heap buffers, partial probe selection for `nprobe <= 8`, and 64-slot batched indexed distance evaluation (`cl_flush_candidates`).
- **HTTP/1.1 Server & CLI Parity (`src/http_server.c`, `apps/nbase_cli.c`)**:
  - Upgraded `POST /api/vectors/get` (`handle_get_vectors_batch`) and `GET/POST /api/vectors/export` (`append_ndjson_batch`) to fetch texts in a single `nbase_get_text_batch` call, and switched `POST /api/rerank` onto `http_batch_enrich_load` + `append_enriched_fields_json`.
  - Extended `cli_append_enriched_id_array` for scored IDs and added `--json`, `--include-vectors`, `--include-meta`, and `--include-text` support to `nbase-cli search-text` and `nbase-cli search-hybrid`.
- **Tests (`tests/test_db.c`, `tests/test_distance.c`, `tests/test_bm25.c`, `tests/test_clustered.c`, `tests/test_lsh.c`, `tests/test_ivfpq.c`, `tests/test_server.c`)**:
  - Updated `nbase_version()` assertion to `"1.19.0"` and added `test_distance_indexed_batch_all_metrics_and_dims`, `test_bm25_search_batch_filtered_and_tsan`, `test_clustered_search_batch_filtered_and_tsan`, `test_lsh_search_batch_filtered_and_tsan`, `test_ivfpq_search_batch_filtered_and_tsan`, and `test_http_server_batch_text_get_export_and_rerank_enrich`.

## [1.18.0] - 2026-11-27

By-ID `find_similar` parity for `nbase_clustered_t` & `nbase_lsh_t` (C11 & C++17), 2-way 16-dim AVX2 SQ8 single-vector & 2-row 2-way symmetric batch kernels, HTTP/1.1 batch enrichment (`http_batch_enrich_load`) & `POST /api/search/similar`, and CLI `list --include-*` + shared `cli_append_enriched_id_array` formatting.

### Added & Changed
- **Clustered & LSH `find_similar` Parity (`include/nbase.h`, `src/clustered.c`, `src/lsh.c`, `include/nbase.hpp`)**:
  - Added `nbase_clustered_find_similar` and `nbase_lsh_find_similar` supporting optional `nbase_filter_fn` predicates and automatic self-ID exclusion under a single `rdlock`, alongside C++17 `nbase::ClusteredDatabase::find_similar` and `nbase::Lsh::find_similar`.
- **SIMD SQ8 Kernels (`src/sq8.c`)**:
  - Cached AVX2+FMA capability once on opaque `nbase_sq8_t` (`use_avx2`) eliminating per-call dispatch overhead in single-vector distance APIs, and upgraded `sq8_l2_sq_asymmetric_avx2` and `sq8_l2_sq_symmetric_avx2` to fused `_mm_loadl_epi64` 16-dim 2-accumulator FMA loops.
  - Replaced GPR `memcpy` loads in `sq8_l2_sq_asymmetric_batch_avx2` with direct `_mm_loadl_epi64` loads, and upgraded `sq8_l2_sq_symmetric_batch_avx2` to a 4-row (`i += 4`) precomputed-float query kernel reusing `q_f` and `scales` across 4 rows.
- **HTTP/1.1 Server & CLI Parity (`src/http_server.c`, `apps/nbase_cli.c`)**:
  - Added `http_batch_enrich_load` / `append_enriched_fields_json` using `nbase_get_batch` + `nbase_get_text_batch` across `/api/vectors`, `/api/search*`, `/api/vectors/:id/similar`, `/api/search/metadata`, and `/api/rerank`, and delegated `send_similar_results` onto `append_result_entries_json`.
  - Added `POST /api/search/similar` (`handle_search_similar_batch`) with upfront ID validation, filters, latency metrics, and batch enrichment.
  - Added `--include-vectors`, `--include-meta`, `--include-text` to `nbase-cli list` and refactored `list`, `search`, `find-similar`, and `search-meta` onto `cli_append_enriched_id_array`.
- **Tests (`tests/test_db.c`, `tests/test_clustered.c`, `tests/test_lsh.c`, `tests/test_sq8.c`, `tests/test_server.c`)**:
  - Updated `nbase_version()` assertion to `"1.18.0"`, added `test_clustered_find_similar_and_tsan`, `test_lsh_find_similar_and_tsan`, `test_sq8_avx2_single_and_sym_batch_accuracy`, and `test_http_server_search_similar_batch_and_enrich`.

## [1.17.0] - 2026-11-26

Embedded & partitioned batch text retrieval (`nbase_get_text_batch`, `nbase_pdb_get_text_batch`), C++17 `Database::get_text_batch` & `PartitionedDatabase::get_text_batch` sharing `detail::unpack_texts_batch`, AVX2 integer-accumulated Hamming single/batch kernels (`hamming_avx2`, `hamming_batch_avx2`), 4-row BQ `popcnt` unrolling for `num_words == 4` (`dim=256`), HTTP `PATCH`/`POST /api/vectors/patch` atomic batch patching & batch text lookup upgrade, and CLI `--json`/`--include-*` flags on `search` and `find-similar`.

### Added & Changed
- **Core C11 & C++17 Batch Text Retrieval (`include/nbase.h`, `src/nbase.c`, `src/partitioned.c`, `include/nbase.hpp`)**:
  - Added `nbase_get_text_batch(const nbase_db_t *, const uint64_t *, uint32_t, char **, bool *)` and `nbase_pdb_get_text_batch(nbase_pdb_t *, const uint64_t *, uint32_t, char **, bool *)` (with `nbase_free_texts` ownership), grouped by partition ID under a single lock acquisition.
  - Added `nbase::detail::unpack_texts_batch` RAII helper shared across `Database::get_text_batch`, `PartitionedDatabase::get_text_batch`, and `Bm25::get_batch`.
- **SIMD & Search Performance (`src/distance.c`, `src/bq.c`, `bench/bench_nbase.c`)**:
  - Added `hsum256_epi32` and upgraded `hamming_avx2` + `hamming_batch_avx2` to 2-row 2-way (`i += 16`) pure 256-bit SIMD integer accumulation replacing per-lane `movemask + popcnt`.
  - Extended `bq_hamming_batch_popcnt` `num_words == 4U` (`dim=256`) to a 4-row unrolled loop (`i += 4`) matching the `num_words == 1U` and `2U` fast paths.
  - Added `nbase_get_text_batch` (`text_get_batch(2000)`) benchmark coverage in `bench/bench_nbase.c`.
- **HTTP/1.1 Server & CLI Parity (`src/http_server.c`, `apps/nbase_cli.c`)**:
  - Refactored single/batch vector patching around shared `parse_and_validate_patch_item` / `apply_patch_item` helpers and added atomic `PATCH` / `POST /api/vectors/patch`.
  - Switched `POST /api/vectors/text/get` and `nbase-cli get-text-batch` onto `nbase_get_text_batch`.
  - Added `--json`, `--include-vectors`, `--include-meta`, and `--include-text` to `nbase-cli search` and `find-similar` (plus `--metric <M>` on `find-similar`) backed by `cli_print_search_results_json`.
- **Tests (`tests/test_db.c`, `tests/test_partitioned.c`, `tests/test_distance.c`, `tests/test_bq.c`, `tests/test_server.c`)**:
  - Updated `nbase_version()` assertion to `"1.17.0"`, added `test_db_get_text_batch_and_concurrent_reads`, `test_pdb_get_text_batch_multi_partition_and_eviction`, `test_hamming_avx2_and_signed_zero_edges`, `num_words == 4` unroll edges in `test_bq.c`, and `test_http_server_patch_batch_and_text_get_edges`.

## [1.16.0] - 2026-11-26

BM25 telemetry (`nbase_bm25_stats`), `nbase_bm25_get_batch` / `nbase_free_texts`, per-worker generation-stamped `score_map_t` scratch & single-term search fast path, C++17 `Bm25::{stats, get_batch}`, 2-row AVX2 Manhattan batch (`manhattan_batch_avx2`), HTTP `POST /api/vectors/{metadata,text}/get` & `parse_include_flags` deduplication, and CLI `patch-batch`.

### Added & Changed
- **BM25 Telemetry, Batch Retrieval & Search Scratch (`include/nbase.h`, `src/bm25.c`, `include/nbase.hpp`)**:
  - Added `nbase_bm25_stats_t` (`k1`, `b`, `doc_count`, `total_slots`, `tombstones`, `unique_terms`, `total_postings`, `avg_doc_len`, `memory_bytes`) and `nbase_bm25_stats(const nbase_bm25_t *, nbase_bm25_stats_t *)`.
  - Added `nbase_bm25_get_batch` and `nbase_free_texts`, plus C++17 `nbase::Bm25::{stats, get_batch}`.
  - Upgraded `score_map_t` with generation stamping (`bm25_search_scratch_t`) reused across queries per thread inside `nbase_bm25_search_batch`, eliminated duplicate `term_map_find` lookups, and added a direct single-term fast path bypassing `score_map_t`.
- **SIMD Distance, HTTP/1.1 Server & CLI Parity (`src/distance.c`, `src/http_server.c`, `apps/nbase_cli.c`)**:
  - Updated `manhattan_batch_avx2` to a cache-friendly 2-row 2-way (`i += 16`) `_mm256_andnot_ps` kernel matching `chebyshev_batch_avx2`.
  - Refactored `handle_get_vectors_batch`, `handle_search`, `handle_search_metadata`, and `handle_rerank` in `src/http_server.c` to reuse `parse_include_flags` while preserving handler defaults.
  - Added `POST /api/vectors/metadata/get` and `POST /api/vectors/text/get` sharing `handle_get_ids_attr_batch`.
  - Added `nbase-cli patch-batch <dir> <file.ndjson|->` with upfront NDJSON & ID existence validation.
- **Tests (`tests/test_db.c`, `tests/test_bm25.c`, `tests/test_server.c`)**:
  - Updated `nbase_version()` assertion to `"1.16.0"`, added `test_bm25_stats_get_batch_and_search_scratch_tsan`, and added `test_http_server_attr_batch_get_and_include_defaults`.

## [1.15.0] - 2026-11-25

IVF-PQ atomic `nbase_ivfpq_upsert_batch` & `nbase_ivfpq_search_radius`, LSH `nbase_lsh_search_radius` & per-worker generation-stamped `search_batch` scratch, C++17 `IvfPq::{upsert_batch, search_radius}` & `Lsh::search_radius`, 2-row AVX2 Chebyshev batch optimization (`chebyshev_batch_avx2`), HTTP `handle_post_similar` `parse_include_flags` cleanup, and CLI `get-meta-batch` / `get-text-batch`.

### Added & Changed
- **IVF-PQ & LSH API Parity (`include/nbase.h`, `src/ivfpq.c`, `src/lsh.c`, `include/nbase.hpp`)**:
  - Added `nbase_ivfpq_upsert_batch` sharing `ivfpq_write_batch_unlocked` and `ivfpq_delete_sorted_unlocked` with `nbase_ivfpq_add` / `nbase_ivfpq_delete_batch`: validates finiteness and duplicate input IDs before locking, encodes and reserves capacity upfront (zero partial mutation on OOM), then replaces pre-existing IDs and appends new codes atomically under one `wrlock`.
  - Added `nbase_ivfpq_search_radius` and `nbase_lsh_search_radius` supporting `max_distance`, `max_results`, and optional `nbase_filter_fn` predicates, alongside C++17 `nbase::IvfPq::{upsert_batch, search_radius}` and `nbase::Lsh::search_radius`.
  - Added per-worker generation-stamped `lsh_search_scratch_t` reuse in `lsh_search_batch_worker` eliminating per-query `seen` + heap allocations inside `nbase_lsh_search_batch`.
- **SIMD Kernel, Server & CLI Parity (`src/distance.c`, `src/http_server.c`, `apps/nbase_cli.c`, `bench/bench_nbase.c`)**:
  - Replaced the 4-stream `chebyshev_batch_avx2` loop with a 2-row 2-way (`i += 16`) `_mm256_andnot_ps` kernel reducing register/cache contention while keeping scalar parity, and updated `bench_nbase` `nbase_extract_relationships` threshold (`12.0f`) to emit non-empty graph edges on the 64-d benchmark dataset.
  - Refactored `handle_post_similar` in `src/http_server.c` to reuse `parse_include_flags`.
  - Added `nbase-cli get-meta-batch <dir> <id1,id2,...>` and `nbase-cli get-text-batch <dir> <id1,id2,...>` emitting per-ID JSON arrays.
- **Tests (`tests/test_db.c`, `tests/test_ivfpq.c`, `tests/test_lsh.c`, `tests/test_distance.c`)**:
  - Updated `nbase_version()` assertion to `"1.15.0"`, expanded `test_distance_batch_unrolled_edges` across dims `1..129` and counts `0..17`, and added `test_ivfpq_upsert_batch_and_search_radius_tsan` and `test_lsh_search_radius_and_batch_scratch_tsan`.

## [1.14.0] - 2026-11-25

Standalone index batch CRUD parity (`nbase_ivfpq_delete_batch`, `nbase_lsh_upsert_batch`, `nbase_lsh_delete_batch`, `nbase_lsh_get_batch`, `nbase_bm25_delete_batch` + C++17 `nbase.hpp` methods), AVX2 8-lane bit-exact `sq8_encode_avx2`, 4-thread parallel `nbase_extract_relationships_filtered`, HTTP `POST /api/search/batch` `include*` flags, and CLI `set-meta-batch` / `set-text-batch`.

### Added
- **Standalone Index Batch CRUD Parity (`include/nbase.h`, `src/lsh.c`, `src/ivfpq.c`, `src/bm25.c`, `include/nbase.hpp`)**:
  - Added `nbase_ivfpq_delete_batch` using sorted+deduped ID matching via `bsearch` across inverted lists and swap-delete compaction under `wrlock`, plus C++17 `nbase::IvfPq::delete_batch`.
  - Added `nbase_lsh_upsert_batch`, `nbase_lsh_delete_batch`, and `nbase_lsh_get_batch` (sharing `lsh_validate_write_batch` with `nbase_lsh_add_batch`), plus C++17 `nbase::Lsh::{upsert_batch, delete_batch, get_batch}`.
  - Added `nbase_bm25_delete_batch` using `bm25_delete_unlocked` under `wrlock`, plus C++17 `nbase::Bm25::delete_batch`.
- **AVX2 SQ8 Encode & Parallel k-NN Relationship Extraction (`src/sq8.c`, `src/rerank.c`, `bench/bench_nbase.c`)**:
  - Added AVX2 8-lane `sq8_encode_avx2` inside `nbase_sq8_encode` (`dim >= 8`) matching exact scalar `roundf` clamping semantics.
  - Parallelized `nbase_extract_relationships_filtered` across 4 `pthreads` when `active_cnt >= 128` using disjoint per-worker k-NN buffers and deterministic in-place edge compaction, plus relationship extraction timing in `bench_nbase`.
- **HTTP/1.1 Server & CLI Parity (`src/http_server.c`, `apps/nbase_cli.c`)**:
  - Updated `POST /api/search/batch` to honor `includeMetadata`, `includeVectors`, and `includeText` flags via `parse_include_flags` and `append_result_entries_json`.
  - Added `nbase-cli set-meta-batch <dir> <file.ndjson|-> [--update]` and `nbase-cli set-text-batch <dir> <file.ndjson|->` sharing a common NDJSON record reader (`cli_read_ndjson_id_records`).
- **Tests (`tests/test_db.c`, `tests/test_lsh.c`, `tests/test_ivfpq.c`, `tests/test_bm25.c`, `tests/test_sq8.c`, `tests/test_rerank.c`, `tests/test_server.c`)**:
  - Updated `nbase_version()` assertion to `"1.14.0"` and added `test_lsh_upsert_delete_get_batch_and_tsan`, `test_ivfpq_delete_batch_and_tsan`, `test_bm25_delete_batch_and_errors`, `test_sq8_avx2_encode_exact_edge_cases`, `test_extract_relationships_parallel_hnsw_and_exact_tsan`, and HTTP `POST /api/search/batch` `include*` flag assertions.

## [1.13.0] - 2026-11-25

Batch metadata deletion (`nbase_delete_meta_batch`), full Partitioned Multi-DB batch parity (`nbase_pdb_delete_meta_batch`, `nbase_pdb_delete_text_batch`, `nbase_pdb_search_text_batch`, `nbase_pdb_search_hybrid_batch`), parallel PQ encoding & batched parallel IVF-PQ ingestion, AVX2 SQ8 decoding (`sq8_decode_avx2`), HTTP `DELETE /api/vectors/metadata`, and CLI `delete-meta-batch`.

### Added
- **Single-DB & Partitioned Multi-DB Parity (`include/nbase.h`, `src/nbase.c`, `src/partitioned.c`, `include/nbase.hpp`)**:
  - Added `nbase_delete_meta_batch` (with single `wrlock`, query cache invalidation, and `NBASE_WAL_OP_DELETE_META` logging) and C++17 `nbase::Database::delete_meta_batch`.
  - Added `nbase_pdb_delete_meta_batch`, `nbase_pdb_delete_text_batch` (sharing `pdb_delete_attr_batch`), partition-outer `nbase_pdb_search_text_batch` and `nbase_pdb_search_hybrid_batch` (sharing `pdb_alloc_scored_batch_scratch`, `pdb_append_scored_batch_slice`, `pdb_finalize_scored_batch`), plus C++17 `nbase::PartitionedDatabase::{delete_meta_batch, delete_text_batch, search_text_batch, search_hybrid_batch}`.
- **Parallel PQ Encoding, Batched IVF-PQ Add & AVX2 SQ8 Decode (`src/pq.c`, `src/ivfpq.c`, `src/sq8.c`)**:
  - Parallelized `nbase_pq_encode` across disjoint row slices using `pthreads` while preserving bit-exact output.
  - Upgraded `nbase_ivfpq_add` (`count >= 32`) to run parallel coarse assignment + residual extraction, one parallel batch `nbase_pq_encode`, and upfront capacity reservation (`ivfpq_reserve_list`) with atomic zero-partial-mutation rollback on OOM.
  - Added AVX2 8-lane `sq8_decode_avx2` inside `nbase_sq8_decode`.
- **HTTP/1.1 Server & CLI Enhancements (`src/http_server.c`, `apps/nbase_cli.c`)**:
  - Added `DELETE /api/vectors/metadata` and `POST /api/vectors/metadata/delete` sharing `handle_delete_ids_attr_batch` with `handle_delete_text_batch`.
  - Added `nbase-cli delete-meta-batch <dir> <id1,id2,...>` unified cleanly with `delete-text-batch`.
- **Tests (`tests/test_db.c`, `tests/test_meta.c`, `tests/test_partitioned.c`, `tests/test_pq.c`, `tests/test_ivfpq.c`, `tests/test_sq8.c`, `tests/test_concurrency.c`, `tests/test_server.c`)**:
  - Added `test_db_delete_meta_batch_cache_and_wal`, `test_pdb_batch_delete_meta_text_and_search_text_hybrid_batch`, `test_pq_encode_parallel_determinism_tsan`, `test_ivfpq_parallel_batch_add_mt_and_cosine`, `test_sq8_avx2_decode_dims_and_accuracy`, concurrent `nbase_delete_meta_batch` TSan coverage, and HTTP `/api/vectors/metadata` batch delete tests.

## [1.12.0] - 2026-11-25

Single-partition parallel batch text/hybrid search & text deletion (`nbase_search_text_batch`, `nbase_search_hybrid_batch`, `nbase_delete_text_batch`), persistent pthread generation-barrier K-Means++ training (`nbase_kmeans_train_mt`), C++17 `nbase::Database` batch parity, HTTP `DELETE /api/vectors/text` + multi-threaded batch search, and CLI `delete-text-batch` / `search-text-batch` / `search-hybrid-batch`.

### Added
- **Core C11 Engine & C++17 Parity (`include/nbase.h`, `src/nbase.c`, `include/nbase.hpp`)**:
  - Added `nbase_delete_text_batch`, single-`rdlock` parallel `nbase_search_text_batch`, and single-`rdlock` parallel `nbase_search_hybrid_batch`, refactoring `nbase_search_text` and `nbase_search_hybrid` onto shared internal helpers (`db_search_text_unlocked`, `db_search_hybrid_unlocked`).
  - Added `nbase::Database::{search_batch, delete_text_batch, search_text_batch, search_hybrid_batch}` in `include/nbase.hpp` sharing a `detail::unpack_batch_results` helper.
- **Deterministic Parallel K-Means++ (`src/kmeans.c`, `src/pq.c`, `src/nbase_internal.h`, `bench/bench_nbase.c`)**:
  - Added `nbase_kmeans_train_mt` with a persistent generation-barrier `pthreads` worker pool for parallel Lloyd assignment and strictly deterministic sequential `0..count-1` centroid accumulation, while keeping multi-subvector `nbase_pq_train` free of nested thread oversubscription.
  - Added `search_text_batch(4t)` and `search_hybrid_batch(4t)` measurements to `bench/bench_nbase.c`.
- **HTTP/1.1 Server & CLI Enhancements (`src/http_server.c`, `apps/nbase_cli.c`)**:
  - Added `DELETE /api/vectors/text` and `POST /api/vectors/text/delete` using `nbase_delete_text_batch` (sharing `parse_json_u64_id_array` with `handle_delete_vectors`).
  - Upgraded `POST /api/search/text/batch` and `POST /api/search/hybrid/batch` to accept `"threads": 0..64` and dispatch via parallel `nbase_search_text_batch` / `nbase_search_hybrid_batch`.
  - Added `nbase-cli` commands `delete-text-batch`, `search-text-batch`, and `search-hybrid-batch`.
- **Tests (`tests/test_db.c`, `tests/test_meta.c`, `tests/test_pq.c`, `tests/test_concurrency.c`, `tests/test_server.c`)**:
  - Added `test_db_text_and_hybrid_batch_search_and_delete`, `test_kmeans_parallel_determinism_tsan`, concurrent TSan stress coverage for batch text/hybrid search & deletion, and HTTP route tests for `DELETE /api/vectors/text` + threaded batch search.

## [1.11.0] - 2026-11-25

Thread-safe BM25 concurrency, O(N log k) top-k heap & multi-threaded batch search/lifecycle parity (`index_batch`, `contains`, `list_ids`, `compact`, `search_batch`), AVX2 `bq_encode` + hardware 4-row `popcnt` Hamming kernels, HTTP `/api/search/{text,hybrid}/batch`, and CLI `patch` & `search-batch`.

### Added
- **BM25 Concurrency, Performance & Lifecycle Parity (`src/bm25.c`, `include/nbase.h`, `include/nbase.hpp`)**:
  - Added `pthread_rwlock_t` concurrency, cached per-posting `doc_len` (zero struct size growth), hoisted BM25 IDF/norm arithmetic, pre-sized query score maps, and bounded O(N log k) top-k min-heap extraction.
  - Added `nbase_bm25_index_batch`, `nbase_bm25_contains`, sorted paginated `nbase_bm25_list_ids`, `nbase_bm25_compact` (reclaiming doc tombstones & dead terms + shrinking posting allocations), and work-stealing `pthreads` `nbase_bm25_search_batch`, plus C++17 `Bm25::{index_batch, contains, list_ids, compact, search_batch}`.
- **Binary Quantization AVX2 Encode & 4-Row POPCNT (`src/bq.c`)**:
  - Added runtime-dispatched AVX2 `_mm256_cmp_ps`/`_mm256_movemask_ps` bit-packing in `bq_encode_avx2` and 4-row unrolled hardware `popcnt` (`bq_hamming_popcnt`, `bq_hamming_batch_popcnt`).
- **HTTP/1.1 Server, CLI & Benchmark Enhancements (`src/http_server.c`, `apps/nbase_cli.c`, `bench/bench_nbase.c`)**:
  - Added `POST /api/search/text/batch` and `POST /api/search/hybrid/batch` sharing `append_scored_entries_json`.
  - Added `nbase-cli patch <dir> <id>` (`--vector`, `--meta`, `--text`, `--clear-text`) and `nbase-cli search-batch <dir> <file.ndjson|->`.
  - Added `search_batch(4t)` QPS timing to `bench_nbase`.
- **Tests (`tests/test_bm25.c`, `tests/test_bq.c`, `tests/test_server.c`, `tests/test_db.c`)**:
  - Added `test_bm25_crud_batch_compact_and_tsan`, `test_bq_avx2_encode_and_popcnt_batch_edges`, and `test_http_server_text_and_hybrid_batch_search`.

## [1.10.0] - 2026-11-25

IVF-PQ mutable CRUD & lifecycle parity (`upsert`, `delete`, `contains`, `list_ids`, `compact`), 4-row unrolled AVX2+FMA SQ8 asymmetric/symmetric batch kernels, 4-code interleaved PQ ADC batch lookup with prefetch, HTTP `PATCH /api/vectors/:id`, `HEAD /api/vectors/:id/{metadata,text}`, selective `ids` export, and CLI `import --upsert` / `export --ids`.

### Added
- **IVF-PQ Mutable CRUD & Compaction Parity (`src/ivfpq.c`, `include/nbase.h`, `include/nbase.hpp`)**:
  - Added thread-safe (`pthread_rwlock_t`) `nbase_ivfpq_upsert`, `nbase_ivfpq_delete` (O(1) swap-with-last inside inverted lists), `nbase_ivfpq_contains`, sorted paginated `nbase_ivfpq_list_ids`, and `nbase_ivfpq_compact`.
  - Exposed corresponding C++17 `nbase::IvfPq` methods: `upsert` (pointer and `std::vector` overloads), `remove`, `contains`, `list_ids`, and `compact`.
- **SIMD SQ8 & PQ ADC Batch Acceleration (`src/sq8.c`, `src/pq.c`)**:
  - Upgraded `sq8_l2_sq_asymmetric_batch_avx2` and `sq8_l2_sq_symmetric_batch_avx2` to 4-row unrolled AVX2+FMA accumulation sharing query/scale YMM register loads across 4 codes.
  - Added `pq_adc_four_256` 4-code interleaved LUT accumulation with guarded software prefetch (`__builtin_prefetch`) and bit-exact summation order inside `nbase_pq_adc_distance_batch`.
- **HTTP/1.1 Server & CLI Enhancements (`src/http_server.c`, `apps/nbase_cli.c`)**:
  - Added `PATCH /api/vectors/:id` for partial updates (`vector`, partial-merge `metadata`, and `text` set/`null` clear), plus `HEAD /api/vectors/:id/metadata` and `HEAD /api/vectors/:id/text`.
  - Extended `POST /api/vectors/export` to support optional `"ids": [...]` selection alongside `"filters"`.
  - Added `--upsert` to `nbase-cli import` and `--ids <id1,id2,...>` to `nbase-cli export` (combinable with `--filter`).
- **Tests (`tests/test_ivfpq.c`, `tests/test_sq8.c`, `tests/test_pq.c`, `tests/test_server.c`, `tests/test_db.c`)**:
  - Added `test_ivfpq_crud_upsert_delete_list_compact_and_tsan` (CRUD, cross-cluster upsert, pagination, compact + save/load, TSan concurrent readers/writer).
  - Extended `test_sq8_l2_sq_{asymmetric,symmetric}_batch` and `test_pq_adc_distance_batch` to cover 4-row/4-code unroll tail lengths (`0..7`, `13`) and additional unaligned dimensions (`17`, `35`).
  - Added `test_http_server_patch_vector_head_subresources_and_export_ids`.

## [1.9.0] - 2026-11-25

Full 7/7 AVX2+FMA batch distance coverage (`chebyshev_batch_avx2`, `hamming_batch_avx2`), HNSW neighbor software prefetching, LSH CRUD & compaction parity (`upsert`, `get`, `list_ids`, `compact`), HTTP `HEAD` & filtered `POST /api/vectors/export`, CLI `exists` & `export --filter`, and cross-format binary fuzz testing.

### Added
- **SIMD Distance Kernels & HNSW Search (`src/distance.c`, `src/hnsw.c`)**:
  - Added 4-row unrolled AVX2+FMA `chebyshev_batch_avx2` and `hamming_batch_avx2` batch kernels, completing 7/7 metrics with SIMD unrolling.
  - Added guarded next-neighbor software prefetching (`__builtin_prefetch`) on visited marks and flat vector slots in HNSW `search_layer`.
- **LSH CRUD & Compaction Parity (`src/lsh.c`, `include/nbase.h`, `include/nbase.hpp`)**:
  - Added `nbase_lsh_upsert`, `nbase_lsh_get`, sorted paginated `nbase_lsh_list_ids`, and `nbase_lsh_compact` (compacting flat store tombstones and re-indexing buckets in place), with C++17 `Lsh::{upsert, get, list_ids, compact}`.
- **HTTP/1.1 & CLI Tooling (`src/http_server.c`, `apps/nbase_cli.c`)**:
  - Added `HEAD /health`, `HEAD /api/vectors/:id`, CORS `HEAD` method support, and filtered/selective `POST /api/vectors/export`.
  - Added `nbase-cli exists <dir> <id1,id2,...>` and `--filter <json>` option for `nbase-cli export`.
- **Fuzz, Sanitizer & Benchmark Coverage (`tests/*.c`, `bench/bench_nbase.c`)**:
  - Added `test_binary_formats_fuzz_corruption_and_truncation` across DB (`.nbv`, `.nbi`, `.nbm`, `.nbbm`), `.nblh`, `.nbcl`, `.nbiv`, `.nbsq`, `.nbbq`, plus `test_lsh_upsert_get_list_compact_and_tsan`, `test_http_server_head_and_filtered_export`, extended `test_distance_batch_unrolled_edges`, and `Batch Chebyshev` / `Batch Hamming` benchmarks.

## [1.8.0] - 2026-11-25

Cosine & Manhattan 4-row AVX2+FMA batch unrolling, Clustered DB compaction & multi-threaded batch search, SIMD-batched graph relationship extraction fallback, HTTP batch existence / dedicated radius search endpoints, and CLI `search-meta` & `rerank` commands.

### Added
- **AVX2+FMA Cosine & Manhattan Batch Kernels + Graph Fallback (`src/distance.c`, `src/rerank.c`)**:
  - Upgraded `cosine_batch_avx2` and added `manhattan_batch_avx2` with 4-row unrolled accumulation loops sharing query register loads across 4 candidates.
  - Upgraded `nbase_extract_relationships_filtered` non-HNSW path to score contiguous candidate batches via `nbase_distance_batch`.
- **Clustered Index Compaction & Multi-Threaded Batch Search (`src/clustered.c`, `include/nbase.h`, `include/nbase.hpp`)**:
  - Added `nbase_clustered_compact` (reclaiming store tombstones, shrinking `slot_cluster` & empty cluster member buffers) and work-stealing `nbase_clustered_search_batch` under shared `pthread_rwlock_rdlock`.
  - Updated C++17 `ClusteredDatabase::compact` and `ClusteredDatabase::search_batch`.
- **HTTP/1.1 & CLI Tooling (`src/http_server.c`, `apps/nbase_cli.c`)**:
  - Added `POST /api/vectors/exists` (`ids` batch presence check) and `POST /api/search/radius` (dedicated radius search with metadata filters and include flags).
  - Added `nbase-cli search-meta` and `nbase-cli rerank` (`diversity`, `weighted`, `standard`).
- **Tests & Benchmarks (`tests/test_distance.c`, `tests/test_clustered.c`, `tests/test_rerank.c`, `tests/test_server.c`, `bench/bench_nbase.c`)**:
  - Extended unrolled batch kernel parity tests to Cosine (with zero-norm candidate) and Manhattan, added Clustered `compact` + TSan `search_batch` tests, added no-HNSW relationship extraction test, added HTTP `/api/vectors/exists` & `/api/search/radius` tests, and added `Batch Manhattan` + Clustered `search_batch(4t)` benchmarks.

## [1.7.0] - 2026-11-24

SIMD distance unrolling, LSH batching & multi-threaded query search, Clustered DB batch/radius parity, standalone `POST /api/rerank`, and CLI graph/distance tooling increment.

### Added
- **SIMD Distance Kernels & LSH Multi-Threaded Batch Search (`src/distance.c`, `src/lsh.c`, `include/nbase.h`, `include/nbase.hpp`)**:
  - Upgraded AVX2+FMA `squared_euclidean_batch_avx2` and `inner_product_batch_avx2` with 4-row unrolled accumulation loops sharing query register loads across 4 candidate vectors.
  - Replaced per-hyperplane scalar/callback projection hashing in `src/lsh.c` with single-call `nbase_distance_batch(NBASE_METRIC_INNER_PRODUCT, ...)` across all tables and bits.
  - Added thread-pooled work-stealing `nbase_lsh_search_batch` under shared `pthread_rwlock_rdlock` and C++17 `Lsh::search_batch`.
- **Clustered Index Batch & Radius Parity (`src/clustered.c`, `include/nbase.h`, `include/nbase.hpp`)**:
  - Added `nbase_clustered_get_batch` and `nbase_clustered_search_radius` (with C++17 `ClusteredDatabase::get_batch` and `ClusteredDatabase::search_radius`).
- **HTTP/1.1 Standalone Reranking & CLI Subcommands (`src/http_server.c`, `apps/nbase_cli.c`)**:
  - Added `POST /api/rerank` supporting `"diversity"` (MMR), `"weighted"` (metadata-weighted), and `"standard"` candidate reranking with optional `includeMetadata`, `includeVectors`, and `includeText`.
  - Added `nbase-cli communities <dir> [--k <K>] [--max-distance <D>] [--filter <json>]` and `nbase-cli distance <metric> <q0,q1,...> <v0,v1,...> [...]`.
- **Tests & Benchmarks (`tests/test_distance.c`, `tests/test_clustered.c`, `tests/test_lsh.c`, `tests/test_server.c`, `bench/bench_nbase.c`)**:
  - Added edge-dimension/count parity tests for unrolled batch kernels, ASan/TSan concurrency coverage for `nbase_clustered_get_batch` / `search_radius` and `nbase_lsh_search_batch`, HTTP tests for `POST /api/rerank`, and expanded `bench_nbase` coverage.

## [1.6.0] - 2026-11-24

Performance, batching, reliability, and NDJSON tooling increment adding SIMD-batched exact store scanning, symmetric SQ8 batch quantization distance (`nbase_sq8_l2_sq_symmetric_batch`), multi-threaded IVF-PQ batch search (`nbase_ivfpq_search_batch`), HTTP NDJSON streaming import/export (`GET /api/vectors/export`, `POST /api/vectors/import`), CLI filter/metric extensions (`delete-by-filter`, `--filter`, `--metric`), and deterministic WAL truncation & CRC bitflip fuzz verification.

### Added
- **SIMD Exact Store Scan & Quantization/IVF-PQ Acceleration (`src/store.c`, `src/sq8.c`, `src/ivfpq.c`)**:
  - Upgraded unfiltered `nbase_store_exact_search` and `nbase_store_exact_search_radius` to evaluate contiguous active slot runs of up to 256 vectors via `nbase_distance_batch`.
  - Added `nbase_sq8_l2_sq_symmetric_batch` with 16-way unrolled AVX2+FMA integer-difference quantization distance kernel.
  - Added thread-pooled work-stealing `nbase_ivfpq_search_batch` under shared `pthread_rwlock_rdlock` and upgraded IVF-PQ coarse quantization (`nbase_ivfpq_add` + search) and `build_dot_lut` to evaluate batches via `nbase_distance_batch`.
- **HTTP/1.1 NDJSON Import/Export, CLI & C++17 Wrapper (`src/http_server.c`, `apps/nbase_cli.c`, `include/nbase.hpp`)**:
  - Added `GET /api/vectors/export` (`application/x-ndjson` paginated serialization) and `POST /api/vectors/import` (NDJSON ingest with `?upsert=true`, `?threads=N`, batch metadata, and batch text).
  - Added `nbase-cli delete-by-filter <dir> --filter <json>` and optional `--filter <json>` / `--metric <M>` flags on `search`, `search-text`, and `search-hybrid`.
  - Updated `include/nbase.hpp` (`Sq8::l2_sq_symmetric_batch`, `IvfPq::search_batch`).
- **WAL Fuzz & Concurrency Coverage (`tests/test_wal.c`, `tests/test_ivfpq.c`, `tests/test_sq8.c`, `tests/test_server.c`)**:
  - Added deterministic WAL truncation-sweep and payload/header CRC bitflip fuzz verification alongside `test_ivfpq_search_batch_mt_and_tsan`, `test_sq8_l2_sq_symmetric_batch`, and `test_http_server_ndjson_import_export`.

## [1.5.0] - 2026-11-24

Performance, batching, and API ergonomics increment introducing SIMD 1-to-N batch distance (`nbase_distance_batch`), faster K-Means++ training, deterministic multi-threaded PQ codebook training, clustered batch upsert & paginated ID listing, `POST /api/vectors/:id/similar` & `POST /api/distance`, and `nbase-cli find-similar` / `relationships`.

### Added
- **SIMD 1-to-N Batch Distance & Faster PQ/K-Means++ (`src/distance.c`, `src/kmeans.c`, `src/pq.c`)**:
  - Added `nbase_distance_batch(metric, query, vectors, count, dim, out_distances)` across all 7 metrics with AVX2+FMA / NEON / scalar paths, once-per-query norm precomputation for Cosine, dedicated `dim == 8` AVX2 fast path, and 16-float loop unrolling.
  - Upgraded `nbase_kmeans_train`, `nbase_pq_encode`, and `nbase_pq_build_lut` to evaluate squared L2 batches via `nbase_distance_batch`.
  - Parallelized `nbase_pq_train` across independent subvectors (`pthread_create` work-stealing with up to 4 threads when `num_subvectors > 1 && count * num_centroids >= 16384`), preserving bit-for-bit deterministic codebooks.
- **Clustered Index Batch Upsert & ID Pagination (`src/clustered.c`)**:
  - Added `nbase_clustered_upsert_batch` with upfront vector finiteness and duplicate-ID validation.
  - Added `nbase_clustered_list_ids` returning sorted active vector IDs (`offset`, `limit`, `out_total`).
- **HTTP/1.1 Server, CLI & C++17 Wrapper (`src/http_server.c`, `apps/nbase_cli.c`, `include/nbase.hpp`)**:
  - Added `POST /api/vectors/:id/similar` supporting `k`, `filters`, `metric`, `mode`, `efSearch`, `skipCache`, and `include*`.
  - Added `POST /api/distance` supporting 1-to-N distance calculation (`metric`, `query`, `vectors`).
  - Added `nbase-cli find-similar <dir> <id> [--k <K>] [--ef <EF>] [--exact] [--filter <json>]` and `relationships <dir> [--k <K>] [--max-distance <D>] [--filter <json>]`.
  - Updated `include/nbase.hpp` (`nbase::distance_batch`, `ClusteredDatabase::upsert_batch`, `ClusteredDatabase::list_ids`).

## [1.4.0] - 2026-11-24

Performance, thread-safety, and API completeness increment adding filtered vector counting (`nbase_count` / `nbase_pdb_count`), SIMD-batched SQ8 & BQ distance kernels, thread-safe SIMD-accelerated LSH & IVF-PQ indexes, full HTTP `/api/vectors/count` and `/api/vectors/:id/{metadata,text}` REST methods, CLI `count`/`get-text`/`delete-meta`/`delete-text` commands, deterministic JSON fuzz coverage, and C++17 `nbase::Sq8`/`Bq`/`Lsh` batch wrappers.

### Added
- **Filtered & Unfiltered Counting (`nbase_count`, `nbase_pdb_count`)**:
  - Added O(1) unfiltered counting (`pdb_count` without reloading evicted partitions) and allocation-free metadata-filtered counting across `nbase_db_t` and `nbase_pdb_t`.
- **SIMD-Batched Quantization Distance Kernels (`src/sq8.c`, `src/bq.c`)**:
  - Added `nbase_sq8_l2_sq_asymmetric_batch` with query shift precomputation and 16-way AVX2+FMA unrolling.
  - Added `nbase_bq_hamming_batch` with specialized `1`/`2`/`4`-word fast paths and 4x unrolling for arbitrary bit widths.
- **Thread-Safe & SIMD-Accelerated LSH & IVF-PQ (`src/lsh.c`, `src/ivfpq.c`)**:
  - Added internal `pthread_rwlock_t` reader/writer synchronization across `nbase_lsh_t` and `nbase_ivfpq_t`.
  - Replaced scalar inner-product projection loops in `lsh_hash_table` and IVF-PQ `build_dot_lut` with runtime-dispatched AVX2+FMA/NEON `nbase_get_distance_fn` kernels.
  - Added atomic `nbase_lsh_add_batch` and thread-safe `nbase_lsh_contains`.
- **HTTP/1.1 Server, CLI, C++17 & Fuzz Tests (`src/http_server.c`, `apps/nbase_cli.c`, `include/nbase.hpp`, `tests/test_json.c`)**:
  - Added `GET`/`POST /api/vectors/count` (with optional `"filters"`), `GET`/`PUT`/`DELETE /api/vectors/:id/metadata`, and `GET /api/vectors/:id/text`.
  - Added `nbase-cli count <dir> [--filter <json>]`, `delete-meta`, `get-text`, and `delete-text`.
  - Updated `include/nbase.hpp` (`Database::count`, `PartitionedDatabase::count`, `Sq8::l2_sq_symmetric`, `Sq8::l2_sq_asymmetric_batch`, `Bq::hamming_batch`, `Lsh::add_batch`, `Lsh::contains`, `Lsh::stats`).
  - Added 8 new tests including TSan concurrency on LSH & IVF-PQ and a 1,000-iteration deterministic JSON mutation fuzz suite.

## [1.3.0] - 2026-11-24

Feature and throughput increment adding atomic single-`fsync` batch metadata & text APIs (`nbase_db_t` & `nbase_pdb_t`), filtered k-NN relationship & community extraction, batch PQ ADC distance evaluation with IVF-PQ acceleration, HTTP bulk metadata/text endpoints, CLI metadata management, and C++17 `nbase::Pq` RAII wrapper.

### Added
- **Atomic Batch Metadata & Text Indexing (`nbase_db_t`, `nbase_wal_t`, `nbase_pdb_t`)**:
  - Added `nbase_meta_batch_item_t`, `nbase_set_meta_batch`, `nbase_update_meta_batch`, and `nbase_set_text_batch` with upfront field/ID validation (zero partial mutation on missing IDs), single query cache invalidation, and single-`fsync` WAL batching (`nbase_wal_append_meta_batch`, `nbase_wal_append_text_batch`).
  - Added partitioned multi-DB parity APIs `nbase_pdb_set_meta_batch`, `nbase_pdb_update_meta_batch`, and `nbase_pdb_set_text_batch` with partition-grouped locality.
- **Filtered Relationship & Community Extraction (`src/rerank.c`, `src/partitioned.c`)**:
  - Added `nbase_extract_relationships_filtered(db, k_neighbors, max_distance, meta_filter, &edges, &edge_count)` supporting both exact and HNSW graph paths.
  - Enabled `meta_filter` and predicate filter enforcement inside `nbase_pdb_extract_relationships`.
- **Batch PQ ADC Scan & IVF-PQ Acceleration (`src/pq.c`, `src/ivfpq.c`)**:
  - Added `nbase_pq_adc_distance_batch` with a 4x-unrolled branchless fast path for `256`-centroid codebooks and exact scalar parity across `<256`-centroid codebooks.
  - Upgraded unfiltered `nbase_ivfpq_search` / `nbase_ivfpq_search_filtered` inner list scans to evaluate PQ distances in batch via `nbase_pq_adc_distance_batch`.
- **HTTP/1.1 Server, CLI & C++17 Wrapper (`src/http_server.c`, `apps/nbase_cli.c`, `include/nbase.hpp`)**:
  - Added `POST /api/vectors/metadata` (batch replace/set, optional `"mode"`), `PATCH /api/vectors/metadata` (batch partial update), `POST /api/vectors/text` (batch text indexing), and optional `"filters"` on `POST /api/search/relationships` and `POST /api/search/communities`.
  - Upgraded bulk vector `POST /api/vectors` / `POST /api/vectors/upsert` and `nbase-cli import` flushes to use `nbase_set_meta_batch` and `nbase_set_text_batch`.
  - Added `nbase-cli set-meta <dir> <id> <json-object> [--update]` and `nbase-cli get-meta <dir> <id>`.
  - Added `nbase::Pq` RAII class plus `set_meta_batch`, `update_meta_batch`, `set_text_batch`, and filtered `extract_relationships` methods in `include/nbase.hpp`.

## [1.2.0] - 2026-11-24

Feature increment adding radius/range search, paginated deterministic ID listing, HTTP `GET /api/vectors` pagination, CLI `list` & `--max-distance`, and filtered/SIMD approximate indexes.

### Added
- **Radius / Range Search (`nbase_search_radius`, `nbase_pdb_search_radius`)**:
  - Added exact SIMD-accelerated and HNSW-mode radius search (`nbase_store_exact_search_radius`, `nbase_search_radius`, `nbase_pdb_search_radius`) supporting metadata/predicate filters, metric overrides, and negative finite inner-product radii.
  - Added optional `"maxDistance"` support in `POST /api/search` and `--max-distance <D>` in `nbase-cli search`.
- **Paginated ID Enumeration (`nbase_list_ids`, `nbase_pdb_list_ids`)**:
  - Added sorted active vector ID pagination (`offset`, `limit`, `total`) for both single and partitioned DBs (without reloading evicted partitions from disk).
  - Added `GET /api/vectors?offset=0&limit=50&includeVectors=...&includeMetadata=...&includeText=...` in `src/http_server.c` and `nbase-cli list <dir> [--offset <N>] [--limit <M>]`.
- **Filtered Approximate Indexes & SIMD Coarse Quantization (`src/ivfpq.c`, `src/lsh.c`)**:
  - Added `nbase_ivfpq_search_filtered` and `nbase_lsh_search_filtered`, plus corresponding C++17 methods in `include/nbase.hpp` (`Database`, `PartitionedDatabase`, `IvfPq`, `Lsh`).
  - Replaced scalar IVF-PQ coarse L2/dot loops with runtime-dispatched AVX2+FMA/NEON `nbase_get_distance_fn` kernels.

## [1.1.0] - 2026-11-23

Feature completeness update adding thread-safe clustered indexing enhancements, high-throughput batch upsert/get & partitioned reranking, HTTP bulk upsert/get endpoints, CLI commands, and aligned shared library `SOVERSION`.

### Added
- **Thread-Safe Dynamic Clustered Index (`src/clustered.c`)**:
  - Added internal `pthread_rwlock_t` synchronization across all mutating and read operations on `nbase_clustered_t`.
  - Added `nbase_clustered_add_batch`, `nbase_clustered_delete_batch`, `nbase_clustered_search_filtered`, and `memory_bytes` footprint accounting in `nbase_clustered_stats_t`.
- **Batch Upsert, Batch Get & Partitioned Reranking (`src/nbase.c`, `src/wal.c`, `src/partitioned.c`)**:
  - Added `nbase_upsert_batch` with single-`fsync` WAL batch logging (`nbase_wal_append_vec_batch_op`), duplicate-ID validation, cache invalidation, and parallel HNSW batch insertion.
  - Added `nbase_get_batch` for single-lock multi-ID retrieval.
  - Added multi-partition parity APIs `nbase_pdb_upsert_batch`, `nbase_pdb_get_batch`, `nbase_pdb_rerank_mmr`, and `nbase_pdb_rerank_weighted` with partition-grouped batch locality.
- **HTTP/1.1 Server, CLI & C++17 Wrapper (`src/http_server.c`, `apps/nbase_cli.c`, `include/nbase.hpp`)**:
  - Added `POST /api/vectors/upsert` (single and bulk `vectors` array upsert) and `POST /api/vectors/get` (bulk fetch by `ids` with `includeVectors`, `includeMetadata`, `includeText`).
  - Added `nbase-cli upsert <dir> <id> <v0,v1,...>` and `nbase-cli get-batch <dir> <id1,id2,...>`.
  - Added matching `Database`, `PartitionedDatabase`, and `ClusteredDatabase` methods in `include/nbase.hpp`.

### Changed
- Aligned `libnbase` shared library `SOVERSION` in `CMakeLists.txt` from `0` to `1` (`libnbase.so.1 -> libnbase.so.1.1.0`) matching major version `1`.

## [1.0.0] - 2026-11-20

Complete transition from Node.js/TypeScript to the pure-C11/C++17 `nbase` engine promoted to the repository root.

### Added
- **Pure-C11 Core Engine (`include/nbase.h`, `src/`) & Header-Only C++17 RAII Wrapper (`include/nbase.hpp`)**:
  - Zero runtime dependencies (`libm` + POSIX `pthreads`), compiled strictly with `-std=c11 -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror`.
  - Runtime-dispatched **AVX2+FMA** (`x86_64`), **NEON** (`ARM64`), and scalar distance kernels across 7 metrics (`euclidean`, `squared_euclidean`, `cosine`, `inner_product`, `manhattan`, `chebyshev`, `hamming`).
  - Contiguous flat vector storage (`src/store.c`) with open-addressing `uint64_t` lookup, zero-copy `nbase_open_mmap`, tombstones, and physical `nbase_compact`.
  - Slot-indexed HNSW (`src/hnsw.c`) with Algorithm 4 heuristic pruning, 256-stripe node locks for multi-threaded `nbase_add_batch` / `nbase_rebuild_hnsw_mt`, generation-stamped per-query search state, `ef_search` dial, and per-query metric override.
  - Typed binary metadata (`int64`, `double`, `bool`, `string`) & predicate filtering (`EQ`, `NE`, `GT`, `GTE`, `LT`, `LTE`, `EXISTS`, `CONTAINS`), `nbase_delete_batch`, and `nbase_delete_by_filter`.
  - CRC32-framed Write-Ahead Log (`wal.nbw` / `NBASEWL1`), torn-tail truncation, auto-replay, and atomic `nbase_wal_checkpoint`.
  - Thread-safe LRU query result cache (`cache_capacity`, `skip_cache`, `nbase_cache_configure`, `nbase_cache_clear`, automatic invalidation on mutations, and `memory_bytes` footprint accounting).
  - Integrated Okapi BM25 full-text index (`.nbbm`) and Reciprocal Rank Fusion (`nbase_search_hybrid`, `nbase_hybrid_rrf`).
  - Maximal Marginal Relevance (`nbase_rerank_mmr`), metadata-weighted reranking (`nbase_rerank_weighted`), k-NN graph extraction (`nbase_extract_relationships`), and iterative Union-Find community detection (`nbase_extract_communities`).
  - Quantization & approximate indexes: K-Means++, PQ (`.nbq`), IVF-PQ (`.nbiv`), SIMD SQ8 (`.nbsq`), 1-bit Binary Quantization (`.nbbq`), Multi-Probe LSH (`.nblh`), and Dynamic Online Clustered Vector Index (`.nbcl`).
  - Multi-Partition DB (`nbase_pdb_t`) with durable LRU partition eviction, cross-partition batch insert/delete/filter-delete/search/text/hybrid/graph APIs, and `cache_hits`/`cache_misses`/`memory_bytes` stats.
- **Standalone HTTP/1.1 Keep-Alive Daemon (`nbased`) & Streaming CLI (`nbase-cli`)**:
  - Pure-POSIX `poll` worker pool HTTP/1.1 server (`src/http_server.c`) with strict RFC 8259 JSON parser (`src/json.c`), RFC 9112 lingering close on early rejects, Bearer authentication, CORS, per-second rate limiting, `/stats`, Prometheus `/metrics` (rolling 256-sample P50/P95/P99 latency, `nbase_memory_bytes`, `nbase_cache_*`), and `/api/admin/{save,checkpoint,compact,rebuild,cache}`.
  - Backward-compatible `nbased` CLI/env fallbacks (`HOST`, `PORT`, `NBASE_DB_PATH`, `NBASE_VECTOR_SIZE`, `NBASE_API_KEYS`, `NBASE_CORS_ORIGINS`, plus `NBASE_CACHE_SIZE` / `--cache-size`).
  - Offline CLI `nbase-cli` with NDJSON streaming `import`/`export`, `delete-batch`, `search-hybrid`, and `info`.
- **Docker, Packaging & CI**:
  - Multi-stage `debian:bookworm-slim` [Dockerfile](Dockerfile) exposing port `1307`, [docker-compose.yml](docker-compose.yml), CPack `.tar.gz` trial/release packaging, and GitHub Actions CMake CI (`Release`, `ASan+UBSan`, `TSan`).

### Removed
- Removed the legacy Node.js/TypeScript implementation (`src/*.ts`, `test/*.ts`, `package.json`, `tsconfig*.json`, `eslint.config.mjs`, `nodemon.json`, `.github/workflows/npm.yml`).

## [0.3.1] - 2026-10-20

Five defects found reviewing the 0.3.0 release: two silent data-loss paths, one
process-killing event, one erased field, and a cache that served the wrong
payload. Each has a regression test that fails on 0.3.0 and passes here.

### Fixed

- **Evicting a partition deleted its unpersisted vectors.** The LRU disposer
  closed the partition with `save: false`, and `save()` only walks the *loaded*
  partitions — so once a partition left the cache nothing would ever write it
  again. On `partitionCapacity: 2, maxActivePartitions: 1` with 6 vectors, only
  **2 of 6** survived on disk. Eviction now persists before releasing, and
  `close()` awaits the write: lru-cache v11 never awaits a disposer
  (`Disposer` is typed `(value, key, reason) => void` and the return value is
  dropped), which is also what the old comment claimed otherwise.
- **A `partitionIds` search silently skipped the partitions it named.**
  `findNearest` filtered the caller's list against `loadedPartitions`, so a
  request for a non-resident partition returned results from whatever happened
  to be resident, or `[]` — indistinguishable from "no matches". An explicit
  list is now loaded and searched; unknown ids are reported and dropped. A
  search with no list still covers only the resident partitions, and now logs
  that it did so instead of passing it off as a full search.
- **`VectorDBMonitor` emitted `error` with no listener.** `recordError` emits
  `error`, which Node treats specially: with no listener the emit throws
  `ERR_UNHANDLED_ERROR`. Every `partition:error` is routed into it, so the
  first partition error threw out of whatever code path raised it. The monitor's
  errors are now forwarded to the `Database`'s own `error` event.
- **`updateVector` erased the vector's metadata.** `ClusteredVectorDB` updated
  by deleting and re-adding the vector, and `deleteVector` removes the metadata
  entry; the re-add did not supply it again. Every update silently dropped that
  vector's metadata, which then also excluded it from any metadata filter. It
  now updates in place, so metadata and dimension survive and an update no
  longer emits `vector:delete`.
- **The search cache ignored `includeMetadata` and shared its result objects.**
  The key was hand-listed and omitted the flag, and the cache is consulted
  *before* `Search` attaches metadata, so a query primed with
  `includeMetadata: false` satisfied a later `includeMetadata: true` query with
  metadata-free results. The key is now derived from the whole option object, so
  a newly added option is in the key by default, and both the stored entries and
  the returned results are copied — a caller mutating what it got back could
  rewrite the cached payload.

- **An absolute `persistence.dbPath` was rewritten into the project directory.**
  `Database` joined it onto `process.cwd()`, and `path.join(cwd, '/tmp/my-db')`
  is `<cwd>/tmp/my-db`, so an absolute path produced a directory inside the
  package instead of the one that was asked for. Now `path.resolve`, which
  honours an absolute path and still resolves a relative one against the cwd.

### Fixed

- **`efSearch` was never read.** `ef` was always `max(k, this.efSearch)`, so the
  documented accuracy dial did nothing: `efSearch: 1` and `efSearch: 500`
  returned the same list. It now sets the beam width — on a 4000x128 index,
  200 queries went from 0.37 ms to 32.35 ms across that range.
- **`distanceMetric` was ignored on the HNSW path.** The distance function is
  fixed when the index is built, so a `cosine` request was answered with
  Euclidean distances in Euclidean order: measured recall against the true
  cosine ranking was 0.80, and it is 1.00 now. The per-search function is
  threaded through the traversal rather than swapping shared state, so
  concurrent searches cannot change each other's metric.
- **`exactDimensions: true` returned `[]` after every `buildIndex()`.** The
  per-dimension entry point was only written by the `dimensionSet.size === 1`
  branch of `addVector`, and the build's dimension pre-scan had already filled
  every group before the first `addVector` ran. The pre-scan seeds it now.
- **A query could be answered from the wrong dimension group.** With
  `dimensionAware` on, the descent started at the global entry point, which
  belongs to whichever dimension was indexed first, so a query in another
  dimension returned confidently wrong-dimension hits whenever those were
  closer in raw distance. It now starts at that dimension's entry point.
- **An id of `0` disabled the index.** `if (!this.entryPointId)` and
  `if (dimEntryPoint)` are truthiness tests, and `0` is a valid id:
  `findNearest` silently answered from the linear fallback — which returns
  exact results, so nothing looked wrong — and the per-dimension entry point
  was never promoted past the level-0 node it started on.
- **Distance kernels are typed against `DistanceMetric`** instead of `string`,
  and the metric a per-search function implements is detected by comparison.
- **HNSW prunes with Algorithm 4 instead of nearest-M.** Keeping the `M` nearest
  neighbours builds a kNN graph — every node points inward at its own cluster,
  with no long-range links, which is the property a small-world graph needs to
  be navigable. Recall@10 over six seeded queries on 8000 vectors of dimension
  64, both variants built from the same data in the same process, reproduced
  over two runs: **0.917 average / 0.800 worst before, 0.967 / 0.900 after.**
  `keepPrunedConnections` is off; refilling with the rejected candidates
  re-introduces the clustering the heuristic removes. This is a benchmark
  result rather than a CI gate, for the `Math.random()` reason above — the suite
  pins the recall floor instead.
- **Tombstones survive a save/load.** `serialize()` omitted `deletedNodes`, so a
  reloaded index reported `deletedNodesCount: 0` while the graph still carried
  the deleted nodes and their edges, and every query kept paying to traverse
  them.

Recall@10 measured with the new oracle: 1.00 at 500 vectors of dimension 16
(every run), and 0.95-0.98 average / 0.90 worst at 2000x128.

### Known

- **`_randomLevel()` uses `Math.random()`, so two builds of the same data
  produce different graphs** and one build's recall@10 is not reproducible.
  Every figure quoted here is several seeded queries against one build, and
  comparing *builds* of two variants has to happen in the same process or the
  delta is noise. That is not hypothetical: the first measurement of the
  pruning heuristic below said it was worse, and only a same-process comparison
  showed the opposite.

### Added

- **`Database.batchSearch(queries, options)` and `POST /api/search/batch`.**
  Both have been documented in `README.md` and `docs/api-reference.md` since
  0.1.x with nothing behind them. The method runs the ordinary `findNearest`
  path per query — so the cache, the concurrency limiter, reranking and
  metadata all apply — with a bounded worker pool, and reports a failed query
  in `errors` with its index instead of flattening it into an empty result list.
  `BatchEngineSearch` was not reused: it bypasses all of the above and turns a
  failure or timeout into an empty array.
- `DatabaseBatchSearchOptions`; the duplicate `BatchSearchOptions` declaration
  in `types.ts` was removed, since interface merging had been making its
  effective shape the union of two documents.

- `test/test-helpers/search-oracle.ts` — a seeded PRNG, a float64 reference
  distance, a brute-force top-k and a recall metric. Every existing search
  assertion was `length > 0`, so an implementation returning `k` arbitrary
  vectors passed.
- `test/tests/search_oracle.test.ts` — the exact paths must match the reference
  id for id; the approximate ones must reach a stated recall; the library's
  kernels must agree with the reference; a deleted vector never comes back.
- `test/tests/hnsw_correctness.test.ts` — `efSearch`, the metric override, the
  per-dimension entry point, `exactDimensions` after a build, and id `0`.

### Security

Hardening of the optional REST API. `createServer` was the only code that
assembled the real Express app, and it had no tests, so none of this was
covered.

- **The server bound every interface.** `app.listen(PORT)` ignores the
  configured host, so a process configured for `localhost` — the default — was
  reachable from the network while logging `http://localhost:PORT`. The host is
  passed through now.
- **CORS is opt-in.** It was mounted as a bare `cors()`, answering every origin
  with `Access-Control-Allow-Origin: *`. That is not access control, and it
  defeated an api-key middleware added through `middleware` — a key held by a
  browser app is readable by any site that can reach the API. Pass
  `cors: ['https://app.example']`, or `cors: true` to restore the old
  behaviour.
- **API keys (opt-in).** `auth: { apiKeys: [...] }` protects `/api/*` via
  `Authorization: Bearer` or `x-api-key`, compared with `timingSafeEqual` over
  SHA-256 digests. With no keys configured the API stays open and the server logs
  a warning saying so; `auth: { requireAuth: true }` makes it refuse to start
  instead.
- **A 500 no longer leaks internal messages.** Every route answered
  `res.status(500).json({ error: error.message })`, and those strings come from
  the storage layer — `ENOENT: /home/user/.../partitions/vec.bin` is what a
  client got, which is a map of the host. Outside `NODE_ENV=development` the
  client now gets `Internal server error`.
- **`k` is validated.** `k: "abc"` produced `NaN`, HNSW derives its beam width as
  `Math.max(k, efSearch)`, and `results.size >= NaN` is never true — so one
  request scanned the whole index. `k: 1e9` did the same directly. `k`,
  `efSearch`, `limit` and `rerankLambda` are now bounded integers/numbers on
  `/search`, `/similar` and `/search/metadata`.
- **`threshold` is capped on the O(n^2) endpoints.** `/relationships` and
  `/communities` only checked `> 0`; a threshold of 1e9 makes every pair related,
  so 10k vectors meant 50M result objects and an OOM kill — which also loses
  whatever the database had not saved yet.
- **Vector payloads are checked.** `new Float32Array(["1", null])` stored NaN and
  answered 200, poisoning every later distance for that vector.
- **Ids are checked.** An object or `null` id became a `Map` key across
  `memoryStorage`, `metadata` and `vectorDimensions`, and because
  `typeof id === 'number'` was false the auto-id counter never advanced, so the
  next generated id silently overwrote it.
- **`__proto__` is stripped from metadata** before it is persisted and echoed.
- **A metadata criteria no longer matches inherited keys.** `field in meta` walks
  the prototype chain, so `{"criteria": "constructor"}` matched every stored
  record. `Object.hasOwn` now.
- **`/stats` is rate-limited.** It is mounted at `/`, outside the `/api` limiter,
  and it is an O(all vectors) call that stringifies every metadata object.
- **`limit` is honoured by the metadata search.** Only the object-criteria branch
  applied it; the string/array branch returned every match from every loaded
  partition.
- **Middleware order.** The 404 handler now runs before the error handler, so a
  throw after `createServer` returns reaches the app's handler instead of
  Express's default one, which answers with a stack trace. A malformed JSON body
  is reported as 400 instead of 500.

### Added

- `test/api/server_defaults.test.ts` — the assembled app: headers, CORS, auth,
  error handling, payload validation, limiter scope.
- `test/api/validation.test.ts` — the validators, including the NaN and
  out-of-range cases that were denial of service.
- `src/server/utils/validation.ts` and `src/server/utils/http_error.ts`.
- `trustProxy` option; without it the rate limiter trusts a client-supplied
  `X-Forwarded-For` by default, which was the case before it existed.

- `test/database/database.test.ts` — the `Database` facade had no tests at all;
  nothing in the suite ever constructed one, and the coverage tool reported it
  as 100%.
- `test/tests/partitioned_vector_db.eviction.test.ts` — eviction durability,
  restart, and `partitionIds` coverage.

## [0.3.0] - 2026-10-02

Breaking renames plus the removal of every explicit `any` from `src/`. The
published package was still 0.1.10, so everything in 0.2.0 and this release
arrives together.

### Changed

- **BREAKING: `UnifiedSearch` is now `Search`**, in `src/search/search.ts`
  (was `src/search/unified_search.ts`). The public export, the class name and
  every JSDoc reference changed with it.
- **BREAKING: `UnifiedSearchOptions` is now `SearchOptions`.** The old
  `SearchOptions` was a thin wrapper over it, so the two were merged: the
  backward-compatibility aliases `limit`, `offset` and `stopEarly` moved into
  the base interface. `HybridSearchOptions` and `BatchQuery.options` follow
  the merged type.
- **BREAKING: `UnifiedSearchPartitionedStats` is now `SearchStats`**, and
  `Database.getUnifiedSearch()` is now `Database.getSearch()`.
- **BREAKING: metadata is `Record<string, unknown>`**, not
  `Record<string, any>`, everywhere on the public surface (`SearchResult`,
  `addVector`/`updateMetadata`/`getMetadata`, filter predicates, the server
  routes, `RerankingOptions.metadata`/`metadataMap`). Reading a metadata value
  now requires narrowing, which is the point: the values came from `JSON.parse`
  and were never checked.
- Query helpers take `values?: unknown` instead of `any | any[]`, and
  `FilterConfig.value` is `unknown`.
- `PartitionedVectorDBInterface` is fully typed: `search`/`findNearest` take
  `SearchOptions`, `createPartition` takes the new `CreatePartitionOptions`,
  `getActivePartition()` returns `ClusteredVectorDB | null` and
  `getPartitionConfigs()` returns `PartitionConfig[]`.
- `TypedEventEmitter`'s constraint is `object` rather than
  `Record<string, unknown>`, which interfaces without an index signature
  cannot satisfy.
- The `search:complete` payload has one shape (`SearchCompleteEvent`) shared by
  the engine and `Database`, instead of two that disagreed.
- The `Search` engine's `search:complete` event no longer carries `timeMs`: the
  underlying `partition:indexed` event never had it, so it was always
  `undefined`.

### Fixed

- **The monitor recorded the search method as `undefined`.** `Database`
  read `data.dbMethodUsed` off the engine's payload, which is called `method`,
  so every `methodUsage` entry was keyed `"undefined"`.
- **Filters compared across types.** `$gt`/`$gte`/`$lt`/`$lte` used the raw
  `>` operator, so a string metadata value was coerced to a number and compared
  against a numeric filter. Comparisons are now type-bracketed (both numbers or
  both strings), the way MongoDB does it; mixed types never match.
- **`recordError()` spread a primitive `extraData`** character by character
  into the event payload. Only objects are spread now.
- **`partition:indexProgress.progress` is documented as a fraction (0-1)**, not
  a percentage, which is what HNSW reports.
- The HNSW worker restored its state through `as any`; it now assigns the
  private fields directly, and the compiler checks the field names.

### Removed

- `UnifiedSearchStats` — superseded by `SearchStats` and referenced nowhere.
- 227 `any` occurrences across 19 files, and the 2 unused
  `eslint-disable @typescript-eslint/no-unused-vars` directives. `npm run lint`
  now reports 0 problems, down from 229 warnings.
- Dead code: `VectorDB.getStats()` re-checked for a `clusters.dimensions` field
  its own return type requires, `HybridEngineSearch` re-derived `progress`/`id`/
  `error` from payloads that are already typed, and
  `getMetadataWithFieldAcrossPartitions` called `getVector(null)`.

### Added

- Plain repository/npm/stars/forks/issues/license links in place of the five
  shields.io badges. npmjs.com rendered the badge images as alt text on the
  package page, so every one of them was a broken image for anyone reading the
  package there.
- `utils/errors.ts` — `toError`, `errorMessage` and `errorCode`, so
  `useUnknownInCatchVariables` no longer forces an `any` annotation on every
  catch block (`error.code === 'ENOENT'` in particular).
- `LICENSE` (MIT, 2025 n2flowjs). `package.json` declared `"license": "MIT"`
  and shipped `LICENSE` in `files`, and the README links to it, but the file
  was never committed — npm warns on publish and TypeDoc could not resolve the
  link.

### Fixed

- **The release workflow could not publish.** `.github/workflows/npm.yml` ran
  its "Check npm authentication" step under `set -euo pipefail` and echoed
  `$GITHUB_WORKFLOW_PATH` inside the diagnostic message. That variable does not
  exist in the Actions environment, so `set -u` aborted the step on its own
  error output, before `npm publish` was ever reached. Build, tests and the
  tarball checks all passed first. The message now uses `$GITHUB_WORKFLOW` and
  an explicit `WORKFLOW_FILE`.
- `npm run docs` reported 21 warnings, now 0: 17 uses of the unsupported
  `@fires` block tag (TypeDoc's tag is `@event`, so the emitted-event list was
  silently dropped from the API docs), plus an `@description` block tag, a
  `@constructor` tag, and a `@param options.force` that did not match the
  `save(options: SaveOptions)` signature.
- 64 tracked files carried CRLF in the working tree while `.gitattributes`
  pins `* text=auto eol=lf` and every committed blob is LF, so `git status` and
  `npm run format:check` disagreed with the repository. Working tree
  normalized to LF; `.prettierrc` was committed with CRLF and is now LF too.
- `npm run format:check` now passes. 42 files had drifted from the prettier
  config in `.prettierrc` — quote style, wrapping, trailing commas — and
  nothing caught it because CI never runs the check. Formatting only, no
  behaviour change.

## [0.2.0]

Correctness fixes, a smaller published package, and a much stricter build.

### Fixed

- **`close()` silently discarded all data.** `VectorDB.close()` and
  `PartitionedVectorDB.close()` set their closing flag before awaiting the final
  `save()`, and `save()` refused to run once that flag was set — so the "final
  save" never wrote a byte. Three separate layers were involved: the flag
  ordering, an inverted `if (this.isInitialized) return` guard in
  `PartitionedVectorDB.close()` that made closing a healthy database a no-op,
  and `save()` calling `_ensureInitialized()`, which throws while closing.
  `close({ save })` is new for callers that have already flushed state.
- **Filtered HNSW searches always returned no results.** The traversal invoked
  the caller's `filter` with the id only, so a metadata predicate received
  `undefined` and rejected every node. Metadata is now resolved through
  `VectorProvider.getMetadata`.
- **HNSW returned deleted and filtered-out vectors.** The entry point was
  seeded into the result set unconditionally. It is now only seeded when it is
  actually eligible; excluded nodes are still traversed, never returned.
- **HNSW's linear fallback returned soft-deleted vectors** and enforced an
  exact dimension match regardless of the `exactDimensions` option.
- **Deleting one vector destroyed its whole cluster.**
  `ClusteredVectorDB._removeVectorFromCluster` re-read the vector from storage
  after it had already been deleted, always got `undefined`, and took the
  "cluster is empty" branch — orphaning every sibling so they became
  permanently unreachable. `updateVector` also left the id a member of two
  clusters at once.
- **The search cache served results for the wrong filter.** The cache key
  flattened every filter to the string `'present'`, so one predicate's cached
  result was returned for any other. Filters now get distinct identities, and
  the vector hash covers the full vector instead of 16 sampled dimensions.
  The caller's `partitionIds` array is no longer sorted in place.
- **`searchTimeoutMs` was documented but ignored.** It was destructured and
  left as a TODO, so callers who set it got an unbounded search. It now
  applies, with the timer always cleared.
- **Async Express 4 handlers never reached the error middleware.** A throw
  produced an unhandled rejection and the request hung instead of returning
  500. All routes are wrapped.
- **`partition:indexProgress` was declared as `{}`** while the code emitted
  `{ id, progress, operation }`, so the payload was lost to consumers.
- **Cluster "pruning" was a no-op** — every cluster was scanned, making the
  search a full linear scan plus one distance per cluster. New `nprobe` option.
- **`bulkAdd` could spin forever** on a zero-batch-size path that retried
  without changing any state. It now throws.
- **Graph extraction could overflow the stack** (recursive DFS) and
  **stringified numeric ids**, so metadata lookups always missed. It is now
  iterative, keeps the original id type, and is bounded — requests over
  `maxGraphExtractionVectors` are rejected with 413.
- **`req.params.id` was never validated** in the vector routes; a missing id is
  now a 400.

### Added

- `VectorProvider.getMetadata?` so HNSW can evaluate metadata predicates.
- `VectorStoreSearchOptions` — one shared search-options type, replacing the
  `SearchOptions & { exactDimensions?: boolean }` intersections that were
  repeated across HNSW and the store classes.
- `VectorDB.readyPromise` and `ClusteredVectorDB.getStats({ includeClusterMembers })`.
- `SaveOptions` / `CloseOptions`, exposed on `save()` and `close()`.
- `nprobe` on `ClusteredVectorDBOptions`, and `maxGraphExtractionVectors` on
  the server options.
- `.env.example`.

### Changed

- The published tarball is **1.6 MB / 101 files**, down from 71.3 MB / 201
  files. It previously shipped `.env`, the whole test suite, all of `src/`,
  and 67 MB of Windows service daemon logs.
- The publish workflow now builds before publishing and asserts the tarball
  actually contains `dist/index.js` and `dist/index.d.ts`. `dist/` is
  gitignored, so without an explicit build the published `main`/`types`
  pointed at files that did not exist.
- `engines.node` is `>=20.11.0`, matching what the dependency tree actually
  requires. It claimed `>=14`.
- `.env` is no longer tracked in git.

### Removed

- The root `index.js`: dead (`main` points at `dist/index.js`), and it used
  ESM `export *` syntax in a CommonJS package, so running it threw.
- `MetadataIndex` — write-only from the store's perspective and never
  unindexed on delete or update, so it only ever grew.
- `utils/constants.ts` and `server/utils/id_helpers.ts` — unreferenced and not
  part of the public API.
- The `[key: string]: any` index signatures on `SearchResult`,
  `RerankingOptions` and `BatchSearchOptions`, which were hiding real fields.

### Build

- TypeScript 5.4.5 → 5.9.3, with `typescript-eslint` 8.28 → 8.71 and `typedoc`
  0.25 → 0.28. TypeScript 7 is not yet usable: both tools declare peers that
  exclude it.
- Enabled `noUncheckedIndexedAccess`, `exactOptionalPropertyTypes`,
  `noPropertyAccessFromIndexSignature`, `noImplicitOverride`,
  `useUnknownInCatchVariables`, `allowUnreachableCode: false` and
  `allowUnusedLabels: false`.
- ESLint runs the type-aware rules. These found two more unhandled promises:
  `Database.markAsReady()` is async but was never awaited, and
  `scheduleSaveConfigs()` had no rejection handler.
- `npm run lint` is no longer broken (`eslint .ts` was not a glob) and reports
  0 errors, down from 683.
- CI runs on pull requests across Node 20, 22 and 24.
- `npm audit`: 17 findings (2 critical, 8 high) → 0. `qs` was the only one
  reachable from production code, via express.
- `.gitattributes` pins `* text=auto eol=lf`; 49 files were renormalized so
  whole-file line-ending diffs no longer appear in `git status`.

### Testing

- 15 new tests covering `close()` persistence, HNSW filtering, cluster deletion
  and the packed-tarball smoke path.
- 135 passing (was 120).
- Test fixtures are written to `os.tmpdir()` instead of the repository, which
  unblocks `mocha --parallel`.

[Unreleased]: https://github.com/n2flowjs/nbase/compare/v0.3.1...HEAD
[0.3.1]: https://github.com/n2flowjs/nbase/compare/v0.3.0...v0.3.1
[0.3.0]: https://github.com/n2flowjs/nbase/compare/v0.2.0...v0.3.0
[0.2.0]: https://github.com/n2flowjs/nbase/compare/v0.1.10...v0.2.0
