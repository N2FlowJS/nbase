#ifndef NBASE_WIN_STUDIO_OVERVIEW_TAB_HPP
#define NBASE_WIN_STUDIO_OVERVIEW_TAB_HPP

#ifdef _WIN32

#include <cstdio>
#include <cstring>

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
      if (st.hnsw_active_nodes == 0U || st.hnsw_max_level == static_cast<uint32_t>(-1)) {
        std::snprintf(subs[3], sizeof(subs[3]), "HNSW: empty (0 nodes)");
      } else {
        std::snprintf(subs[3], sizeof(subs[3]), "HNSW: L%u (%llu nodes)",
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
    char lat_line[160];
    std::snprintf(lat_line, sizeof(lat_line),
                  "HNSW Nodes: %llu    |    HNSW Deleted: %llu    |    Cache Capacity: %u",
                  static_cast<unsigned long long>(st.hnsw_active_nodes),
                  static_cast<unsigned long long>(st.hnsw_deleted_nodes),
                  st.cache_capacity);
    SelectObject(hdc, s.theme.font_mono);
    SetTextColor(hdc, s.theme.text);
    RECT rlat = {margin + 18, 298, margin + cw - 18, 318};
    DrawTextA(hdc, lat_line, -1, &rlat, DT_LEFT | DT_SINGLELINE);

    /* Two GDI progress bars */
    uint64_t lookups = st.cache_hits + st.cache_misses;
    int hit_pct = lookups > 0ULL ? static_cast<int>((st.cache_hits * 100ULL) / lookups) : 0;
    int slot_pct = st.total_slots > 0ULL ? static_cast<int>((st.active_vectors * 100ULL) / st.total_slots) : 0;
    if (slot_pct > 100) slot_pct = 100;

    int bar_w = (cw - 60) / 2;
    auto draw_bar = [&](int bx, int by, const char *title, int pct, COLORREF fill_col) {
      SelectObject(hdc, s.theme.font_ui);
      SetTextColor(hdc, s.theme.muted);
      RECT rt = {bx, by, bx + bar_w, by + 16};
      DrawTextA(hdc, title, -1, &rt, DT_LEFT | DT_SINGLELINE);
      RECT track = {bx, by + 18, bx + bar_w, by + 28};
      HBRUSH tbr = CreateSolidBrush(s.theme.dark ? RGB(30, 41, 59) : RGB(226, 232, 240));
      FillRect(hdc, &track, tbr);
      DeleteObject(tbr);
      int fw = (bar_w * pct) / 100;
      if (fw > 0) {
        RECT fill = {bx, by + 18, bx + fw, by + 28};
        HBRUSH fbr = CreateSolidBrush(fill_col);
        FillRect(hdc, &fill, fbr);
        DeleteObject(fbr);
      }
    };

    char clbl[96], slbl[96];
    std::snprintf(clbl, sizeof(clbl), "Cache Hit Rate: %d%% (%llu/%llu)",
                  hit_pct, static_cast<unsigned long long>(st.cache_hits),
                  static_cast<unsigned long long>(st.cache_misses));
    std::snprintf(slbl, sizeof(slbl), "Slot Utilization (%llu/%llu): %d%%",
                  static_cast<unsigned long long>(st.active_vectors),
                  static_cast<unsigned long long>(st.total_slots), slot_pct);
    draw_bar(margin + 18, 326, clbl, hit_pct, s.theme.dark ? RGB(56, 189, 248) : s.theme.navy);
    draw_bar(margin + 36 + bar_w, 326, slbl, slot_pct, RGB(5, 150, 105));
  }

  /* Card 3: GitHub Release Updates */
  ui::draw_card(hdc, margin, 384, cw, 92, s.theme);
  if (saved_font) SelectObject(hdc, saved_font);
}

inline void refresh(State &s) {
  if (s.db) {
    nbase_stats_t st;
    std::memset(&st, 0, sizeof(st));
    g_cached_stats_ok = (nbase_stats(s.db, &st) == NBASE_OK);
    if (g_cached_stats_ok) g_cached_stats = st;
  } else {
    g_cached_stats_ok = false;
  }
  if (s.hwnd_main && s.active_tab == 0) {
    RECT rc = {0, 174, 960, 380};
    InvalidateRect(s.hwnd_main, &rc, FALSE);
  }
}

inline void build(State &s, HINSTANCE hInst) {
  s.ov_group.add(ui::make_label(s.hwnd_main, hInst, "PERSISTENCE, CACHE & LATENCY", 40, 268, 240, 20, s.theme.font_bold));
  s.ov_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_SAVE, "Save", 286, 264, 70, 26, s.theme.font_bold));
  s.ov_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_CHECKPOINT, "Checkpoint", 362, 264, 86, 26, s.theme.font_ui));
  s.ov_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_COMPACT, "Compact", 454, 264, 76, 26, s.theme.font_ui));
  s.ov_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_REBUILD, "Rebuild", 536, 264, 74, 26, s.theme.font_ui));
  s.ov_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_CLEAR_CACHE, "Clear Cache", 616, 264, 106, 26, s.theme.font_ui));

  s.ov_group.add(ui::make_label(s.hwnd_main, hInst, "GITHUB RELEASE UPDATES (SHA-256 VERIFIED)", 40, 396, 340, 20, s.theme.font_bold));
  s.ov_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_CHECK_UPDATE, "Check Update", 496, 392, 110, 26, s.theme.font_ui));
  s.ov_install_btn = s.ov_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_INSTALL_UPDATE, "Install Update", 612, 392, 110, 26, s.theme.font_bold, WS_DISABLED));
  s.ov_tag_edit = s.ov_group.add(ui::make_edit(s.hwnd_main, hInst, "latest", 40, 428, 180, 26, s.theme.font_mono));
  s.ov_upd_lbl = s.ov_group.add(ui::make_label(s.hwnd_main, hInst, "Not checked yet.", 234, 433, 488, 22, s.theme.font_ui));
}

inline bool handle_command(State &s, HWND hwnd, int id) {
  switch (id) {
    case ID_BTN_SAVE: {
      if (!s.db) { s.set_status("Database handle is not initialized."); return true; }
      nbase_status_t st = nbase_save(s.db, s.data_dir.c_str());
      s.set_status(st == NBASE_OK ? "Snapshot saved to disk." : nbase_strerror(st));
      refresh(s);
      return true;
    }
    case ID_BTN_CHECKPOINT: {
      if (!s.db) { s.set_status("Database handle is not initialized."); return true; }
      nbase_status_t st = nbase_wal_checkpoint(s.db);
      s.set_status(st == NBASE_OK ? "WAL checkpoint completed." : nbase_strerror(st));
      refresh(s);
      return true;
    }
    case ID_BTN_COMPACT: {
      if (!s.db) { s.set_status("Database handle is not initialized."); return true; }
      nbase_status_t st = nbase_compact(s.db);
      s.set_status(st == NBASE_OK ? "Storage compaction completed." : nbase_strerror(st));
      refresh(s);
      return true;
    }
    case ID_BTN_REBUILD: {
      if (!s.db) { s.set_status("Database handle is not initialized."); return true; }
      nbase_status_t st = nbase_rebuild_hnsw(s.db);
      s.set_status(st == NBASE_OK ? "HNSW index rebuilt." : nbase_strerror(st));
      refresh(s);
      return true;
    }
    case ID_BTN_CLEAR_CACHE: {
      if (!s.db) { s.set_status("Database handle is not initialized."); return true; }
      nbase_status_t st = nbase_cache_clear(s.db);
      s.set_status(st == NBASE_OK ? "Query cache cleared." : nbase_strerror(st));
      refresh(s);
      return true;
    }
    case ID_BTN_CHECK_UPDATE: {
      char tag[64] = "latest";
      if (s.ov_tag_edit) GetWindowTextA(s.ov_tag_edit, tag, static_cast<int>(sizeof(tag)));
      SetWindowTextA(s.ov_upd_lbl, "Checking GitHub releases...");
      char err[256] = {0};
      if (nbase_updater_check_tag(NBASE_UPDATE_DEFAULT_REPO, tag[0] ? tag : "latest", &s.pending_update, err, sizeof(err))) {
        s.has_update_info = (s.pending_update.asset_name[0] != '\0');
        EnableWindow(s.ov_install_btn, s.has_update_info ? TRUE : FALSE);
        char text[384];
        if (s.pending_update.update_available) {
          std::snprintf(text, sizeof(text), "Update available: v%s -> v%s (%s)",
                        s.pending_update.current, s.pending_update.latest, s.pending_update.asset_name);
        } else {
          std::snprintf(text, sizeof(text), "Current: v%s | Release: v%s (%s)",
                        s.pending_update.current, s.pending_update.latest, s.pending_update.asset_name);
        }
        SetWindowTextA(s.ov_upd_lbl, text);
        s.set_status(text);
      } else {
        s.has_update_info = false;
        EnableWindow(s.ov_install_btn, FALSE);
        SetWindowTextA(s.ov_upd_lbl, err[0] ? err : "Failed to check updates.");
        s.set_status(err[0] ? err : "Failed to check updates.");
      }
      return true;
    }
    case ID_BTN_INSTALL_UPDATE: {
      if (!s.has_update_info) return true;
      char confirm[320];
      std::snprintf(confirm, sizeof(confirm),
                    "Download and verify SHA-256 of nbase v%s installer into your Downloads folder?\n\n"
                    "You can run setup from there after verification completes.",
                    s.pending_update.latest);
      if (MessageBoxA(hwnd, confirm, "nbase Studio - Download Update", MB_YESNO | MB_ICONQUESTION) == IDYES) {
        char err[640] = {0};
        if (nbase_updater_install(&s.pending_update, err, sizeof(err))) {
          const char *sp = std::strstr(err, "saved to ");
          if (sp) {
            sp += 9;
            const char *end = std::strchr(sp, ';');
            std::string saved_path = end ? std::string(sp, static_cast<size_t>(end - sp)) : std::string(sp);
            std::string ok_msg = "Verified SHA-256 and saved installer to:\n" + saved_path +
                                 "\n\nFor Windows security, downloaded installers are not run silently.\n"
                                 "Open the download folder now to run setup?";
            if (MessageBoxA(hwnd, ok_msg.c_str(), "nbase Update Downloaded",
                            MB_YESNO | MB_ICONINFORMATION) == IDYES) {
              size_t slash = saved_path.find_last_of("\\/");
              std::string folder = (slash != std::string::npos) ? saved_path.substr(0, slash) : saved_path;
              ShellExecuteA(hwnd, "open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            }
          } else {
            MessageBoxA(hwnd, err[0] ? err : "Update verified and applied.",
                        "nbase Studio", MB_OK | MB_ICONINFORMATION);
          }
        } else {
          MessageBoxA(hwnd, err[0] ? err : "Failed to download update.", "nbase Studio", MB_OK | MB_ICONERROR);
        }
      }
      return true;
    }
    default:
      return false;
  }
}

}  // namespace win_studio::tabs::overview

#endif  // _WIN32
#endif  // NBASE_WIN_STUDIO_OVERVIEW_TAB_HPP
