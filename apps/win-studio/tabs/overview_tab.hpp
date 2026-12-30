#ifndef NBASE_WIN_STUDIO_OVERVIEW_TAB_HPP
#define NBASE_WIN_STUDIO_OVERVIEW_TAB_HPP

#ifdef _WIN32

#include <cstdio>
#include <cstring>
#include <string>
#include <thread>

#include "lib/engine.hpp"
#include "state.hpp"

namespace win_studio::tabs::overview {

inline void fmt_micros(char *out, size_t len, uint64_t us) {
  if (us >= 1000ULL) {
    std::snprintf(out, len, "%.2f ms", static_cast<double>(us) / 1000.0);
  } else {
    std::snprintf(out, len, "%llu us", static_cast<unsigned long long>(us));
  }
}

inline nbase_stats_t g_cached_stats = {};
inline uint64_t g_cached_table_wal_bytes = 0ULL;
inline bool g_cached_stats_ok = false;

inline void paint_dashboard(State &s, HDC hdc, int total_w) {
  const nbase_stats_t &st = g_cached_stats;
  const bool ok = g_cached_stats_ok;
  HGDIOBJ saved_font = GetCurrentObject(hdc, OBJ_FONT);

  const int margin = 22;
  const int gap = 10;
  const int card_w = (total_w - margin * 2 - gap * 3) / 4;
  const int y0 = 178;
  const int card_h = 68;

  const char *labels[4] = {"ACTIVE VECTORS", "DIMENSIONS", "MEMORY FOOTPRINT", "TEXT DOCUMENTS"};
  char vals[4][48] = {"—", "—", "—", "—"};
  char subs[4][80] = {"—", "—", "—", "—"};
  if (ok) {
    std::snprintf(vals[0], sizeof(vals[0]), "%llu", static_cast<unsigned long long>(st.active_vectors));
    std::snprintf(subs[0], sizeof(subs[0]), "Slots: %llu | Tomb: %llu",
                  static_cast<unsigned long long>(st.total_slots),
                  static_cast<unsigned long long>(st.tombstones));
    std::snprintf(vals[1], sizeof(vals[1]), "%u", st.dim);
    std::snprintf(subs[1], sizeof(subs[1]), "Metric: %s", engine::metric_str(st.metric));
    std::snprintf(vals[2], sizeof(vals[2]), "%.2f MiB", static_cast<double>(st.memory_bytes) / (1024.0 * 1024.0));
    std::snprintf(subs[2], sizeof(subs[2]), st.mmap_backed ? "mmap-backed" : "in-memory");
    std::snprintf(vals[3], sizeof(vals[3]), "%llu", static_cast<unsigned long long>(st.text_docs));
    if (st.hnsw_enabled) {
      if (st.hnsw_active_nodes == 0U || st.hnsw_max_level < 0) {
        std::snprintf(subs[3], sizeof(subs[3]), "HNSW: empty (0 nodes)");
      } else {
        std::snprintf(subs[3], sizeof(subs[3]), "HNSW: L%d (%llu nodes)",
                      st.hnsw_max_level, static_cast<unsigned long long>(st.hnsw_active_nodes));
      }
    } else {
      std::snprintf(subs[3], sizeof(subs[3]), "HNSW: off");
    }
  }

  SetBkMode(hdc, TRANSPARENT);
  for (int i = 0; i < 4; i++) {
    int x = margin + i * (card_w + gap);
    ui::draw_card(hdc, x, y0, card_w, card_h, s.theme);
    SelectObject(hdc, s.theme.font_bold);
    SetTextColor(hdc, s.theme.muted);
    RECT rl = {x + 12, y0 + 8, x + card_w - 8, y0 + 22};
    DrawTextA(hdc, labels[i], -1, &rl, DT_LEFT | DT_SINGLELINE);
    SelectObject(hdc, s.theme.font_title);
    SetTextColor(hdc, s.theme.text);
    RECT rv = {x + 12, y0 + 22, x + card_w - 8, y0 + 46};
    DrawTextA(hdc, vals[i], -1, &rv, DT_LEFT | DT_SINGLELINE);
    SelectObject(hdc, s.theme.font_ui);
    SetTextColor(hdc, s.theme.muted);
    RECT rs = {x + 12, y0 + 46, x + card_w - 8, y0 + 62};
    DrawTextA(hdc, subs[i], -1, &rs, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
  }

  /* Card 2: Persistence, Cache & Latency */
  const int cw = total_w - margin * 2;
  ui::draw_card(hdc, margin, 258, cw, 114, s.theme);

  if (ok) {
    const auto kv = nbase_studio_cli::format_overview_kv(st);
    const int kv_gap = 10;
    const int kv_w = (cw - 36 - kv_gap * 2) / 3;
    ui::draw_kv_item(hdc, margin + 18, 294, kv_w, 38, "HNSW NODES", kv.hnsw_nodes.c_str(), s.theme);
    ui::draw_kv_item(hdc, margin + 18 + (kv_w + kv_gap), 294, kv_w, 38, "HNSW DELETED", kv.hnsw_deleted.c_str(), s.theme);
    ui::draw_kv_item(hdc, margin + 18 + 2 * (kv_w + kv_gap), 294, kv_w, 38, "CACHE CAPACITY", kv.cache_capacity.c_str(), s.theme);

    /* Two GDI progress bars via nui */
    double hit_pct = 0.0;
    double slot_pct = 0.0;
    nbase_studio_cli::compute_overview_rates(st, hit_pct, slot_pct);

    int bar_w = (cw - 60) / 2;
    char clbl[96], slbl[96];
    std::snprintf(clbl, sizeof(clbl), "Cache Hit Rate (%llu/%llu)",
                  static_cast<unsigned long long>(st.cache_hits),
                  static_cast<unsigned long long>(st.cache_misses));
    std::snprintf(slbl, sizeof(slbl), "Slot Utilization (%llu/%llu)",
                  static_cast<unsigned long long>(st.active_vectors),
                  static_cast<unsigned long long>(st.total_slots));
    ui::draw_progress(hdc, margin + 18, 338, bar_w, 28, clbl, hit_pct, s.theme);
    ui::draw_progress(hdc, margin + 36 + bar_w, 338, bar_w, 28, slbl, slot_pct, s.theme);
  } else if (cw > 60) {
    RECT sk2_rc = {margin + 18, 296, total_w - margin - 18, 362};
    ui::draw_skeleton_lines(hdc, sk2_rc, 2U, s.theme, 14, 10);
  }

  /* Card 3: GitHub Release Updates */
  ui::draw_card(hdc, margin, 384, cw, 92, s.theme);
  if (cw > 60) {
    const auto stp = nbase_studio_cli::format_update_stepper(s.upd_stage.c_str());
    RECT step_rc = {margin + 18, 450, total_w - margin - 18, 470};
    ui::draw_stepper(hdc, step_rc, stp.labels, stp.states, 3U, s.theme);
  }
  if (s.upd_busy && total_w >= 800) {
    const auto sp = nbase_studio_cli::format_activity_spinner(true, true, s.upd_stage.c_str());
    RECT sp_hdr = {434, 394, 724, 416};
    ui::draw_spinner(hdc, sp_hdr, s.spinner_phase, sp.label, s.theme, sp.size_px);
  }
  RECT arc = {margin, 486, total_w - margin, 544};
  if (ok && s.overview_loaded) {
    const auto alert = nbase_studio_cli::format_overview_alert(st, g_cached_table_wal_bytes);
    ui::draw_alert(hdc, arc, alert.title.c_str(), alert.description.c_str(), alert.tone.c_str(), s.theme);
  } else if (cw > 40) {
    const auto sp = nbase_studio_cli::format_activity_spinner(false, s.upd_busy, s.upd_stage.c_str());
    RECT sp_rc = {margin + 12, 488, total_w - margin - 12, 510};
    ui::draw_spinner(hdc, sp_rc, s.spinner_phase, sp.label, s.theme, sp.size_px);
    RECT sk3_rc = {margin + 12, 516, total_w - margin - 12, 544};
    ui::draw_skeleton_lines(hdc, sk3_rc, 2U, s.theme, 12, 8);
  }
  if (saved_font) SelectObject(hdc, saved_font);
}

inline void refresh(State &s) {
  if (s.db) {
    nbase_stats_t st;
    std::memset(&st, 0, sizeof(st));
    g_cached_stats_ok = (nbase_stats(s.db, &st) == NBASE_OK);
    if (g_cached_stats_ok) {
      g_cached_stats = st;
      g_cached_table_wal_bytes = nbase_studio_cli::inspect_data_dir(s.data_dir).table_wal_bytes;
      s.header_health = nbase_studio_cli::summarize_header_health_status(
          true, &g_cached_stats, g_cached_table_wal_bytes);
      s.overview_loaded = true;
    } else {
      g_cached_table_wal_bytes = 0ULL;
      s.header_health = nbase_studio_cli::summarize_header_health_status(false, nullptr, 0ULL);
    }
  } else {
    g_cached_stats_ok = false;
    g_cached_table_wal_bytes = 0ULL;
    s.header_health = nbase_studio_cli::summarize_header_health_status(false, nullptr, 0ULL);
  }
  if (s.hwnd_main) {
    if (s.active_tab == 0) {
      RECT rc = {0, 120, 960, 552};
      InvalidateRect(s.hwnd_main, &rc, FALSE);
    } else {
      RECT hrc = {0, 120, 960, 160};
      InvalidateRect(s.hwnd_main, &hrc, FALSE);
    }
  }
}

inline void build(State &s, HINSTANCE hInst) {
  s.ov_group.add(ui::make_label(s.hwnd_main, hInst, "PERSISTENCE, CACHE & LATENCY", 40, 269, 260, 20, s.theme.font_bold));
  s.ov_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_SAVE, "Save", 412, 265, 68, 26, s.theme.font_bold));
  s.ov_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_CHECKPOINT, "Checkpoint", 488, 265, 92, 26, s.theme.font_ui));
  s.ov_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_COMPACT, "Compact", 588, 265, 80, 26, s.theme.font_ui));
  s.ov_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_REBUILD, "Rebuild", 676, 265, 76, 26, s.theme.font_ui));
  s.ov_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_CLEAR_CACHE, "Clear Cache", 760, 265, 108, 26, s.theme.font_ui));

  s.ov_group.add(ui::make_label(s.hwnd_main, hInst, "GITHUB RELEASE UPDATES (SHA-256 VERIFIED)", 40, 396, 380, 20, s.theme.font_bold));
  s.ov_check_btn = s.ov_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_CHECK_UPDATE, "Check & Update", 738, 392, 130, 26, s.theme.font_bold));
  s.ov_tag_edit = s.ov_group.add(ui::make_edit(s.hwnd_main, hInst, "latest", 40, 422, 180, 24, s.theme.font_mono));
  s.ov_upd_lbl = s.ov_group.add(ui::make_label(s.hwnd_main, hInst, "Not checked yet.", 234, 425, 630, 20, s.theme.font_ui));
}

inline bool handle_command(State &s, HWND hwnd, int id) {
  (void)hwnd;
  switch (id) {
    case ID_BTN_SAVE: {
      if (!s.db) { s.set_status("Database handle is not initialized.", "err"); return true; }
      nbase_status_t st = nbase_save(s.db, s.data_dir.c_str());
      s.set_status(st == NBASE_OK ? "Snapshot saved to disk." : nbase_strerror(st),
                   nbase_studio_cli::status_tone_from_code(st));
      refresh(s);
      return true;
    }
    case ID_BTN_CHECKPOINT: {
      if (!s.db) { s.set_status("Database handle is not initialized.", "err"); return true; }
      nbase_status_t st = nbase_wal_checkpoint(s.db);
      s.set_status(st == NBASE_OK ? "WAL checkpoint completed." : nbase_strerror(st),
                   nbase_studio_cli::status_tone_from_code(st));
      refresh(s);
      return true;
    }
    case ID_BTN_COMPACT: {
      if (!s.db) { s.set_status("Database handle is not initialized.", "err"); return true; }
      nbase_status_t st = nbase_compact(s.db);
      s.set_status(st == NBASE_OK ? "Storage compaction completed." : nbase_strerror(st),
                   nbase_studio_cli::status_tone_from_code(st));
      refresh(s);
      return true;
    }
    case ID_BTN_REBUILD: {
      if (!s.db) { s.set_status("Database handle is not initialized.", "err"); return true; }
      nbase_status_t st = nbase_rebuild_hnsw(s.db);
      s.set_status(st == NBASE_OK ? "HNSW index rebuilt." : nbase_strerror(st),
                   nbase_studio_cli::status_tone_from_code(st));
      refresh(s);
      return true;
    }
    case ID_BTN_CLEAR_CACHE: {
      if (!s.db) { s.set_status("Database handle is not initialized.", "err"); return true; }
      nbase_status_t st = nbase_cache_clear(s.db);
      s.set_status(st == NBASE_OK ? "Query cache cleared." : nbase_strerror(st),
                   nbase_studio_cli::status_tone_from_code(st));
      refresh(s);
      return true;
    }
    case ID_BTN_CHECK_UPDATE: {
      if (s.upd_busy) return true;
      char tag[64] = "latest";
      if (s.ov_tag_edit) GetWindowTextA(s.ov_tag_edit, tag, static_cast<int>(sizeof(tag)));
      std::string req_tag = tag[0] ? std::string(tag) : std::string("latest");
      s.upd_busy = true;
      s.set_update_stage("checking");
      if (s.hwnd_main) SetTimer(s.hwnd_main, ID_TIMER_SPINNER, 80, nullptr);
      if (s.ov_check_btn) EnableWindow(s.ov_check_btn, FALSE);
      std::string start_msg = "Checking GitHub releases (" + req_tag + ")...";
      SetWindowTextA(s.ov_upd_lbl, start_msg.c_str());
      s.set_status(start_msg.c_str());
      HWND target = s.hwnd_main;
      std::thread([target, req_tag]() {
        nbase_update_info_t info;
        char err[640] = {0};
        if (!nbase_updater_check_tag(NBASE_UPDATE_DEFAULT_REPO, req_tag.c_str(), &info, err, sizeof(err))) {
          PostMessageA(target, WM_APP + 20, 1,
                       reinterpret_cast<LPARAM>(new std::string(err[0] ? err : "Failed to check GitHub releases.")));
          return;
        }
        bool should_install = (info.asset_name[0] != '\0') &&
                              (info.update_available || req_tag != "latest");
        if (!should_install) {
          char buf[256];
          std::snprintf(buf, sizeof(buf), "Up to date: v%s (latest: v%s)", info.current, info.latest);
          PostMessageA(target, WM_APP + 20, 1, reinterpret_cast<LPARAM>(new std::string(buf)));
          return;
        }
        char pbuf[256];
        std::snprintf(pbuf, sizeof(pbuf), "Downloading v%s & verifying SHA-256...", info.latest);
        PostMessageA(target, WM_APP + 20, 0, reinterpret_cast<LPARAM>(new std::string(pbuf)));
        err[0] = '\0';
        if (nbase_updater_install(&info, err, sizeof(err))) {
          std::string ok_msg = err[0] ? std::string(err) : (std::string("Verified & launched: ") + info.asset_name);
          PostMessageA(target, WM_APP + 20, 1, reinterpret_cast<LPARAM>(new std::string(ok_msg)));
        } else {
          std::string e_msg = err[0] ? (std::string("Update failed: ") + err) : std::string("Update failed.");
          PostMessageA(target, WM_APP + 20, 1, reinterpret_cast<LPARAM>(new std::string(e_msg)));
        }
      }).detach();
      return true;
    }
    default:
      return false;
  }
}

}  // namespace win_studio::tabs::overview

#endif  // _WIN32
#endif  // NBASE_WIN_STUDIO_OVERVIEW_TAB_HPP
