#ifndef NBASE_WIN_STUDIO_OVERVIEW_TAB_HPP
#define NBASE_WIN_STUDIO_OVERVIEW_TAB_HPP

#ifdef _WIN32

#include <cstdio>
#include <cstring>

#include "lib/engine.hpp"
#include "state.hpp"

namespace win_studio::tabs::overview {

inline void refresh(State &s) {
  if (!s.db || !s.ov_stats) return;
  nbase_stats_t st;
  std::memset(&st, 0, sizeof(st));
  if (nbase_stats(s.db, &st) != NBASE_OK) return;
  const uint64_t total_lookups = st.cache_hits + st.cache_misses;
  const unsigned int hit_pct = total_lookups > 0ULL ? static_cast<unsigned int>((st.cache_hits * 100ULL) / total_lookups) : 0U;
  const unsigned int slot_pct = st.total_slots > 0ULL ? static_cast<unsigned int>((st.active_vectors * 100ULL) / st.total_slots) : 0U;
  char buf[640];
  std::snprintf(buf, sizeof(buf),
                "Active Vectors : %-12llu   Dimensions : %u\r\n"
                "Total Slots    : %-12llu   Metric     : %s   (util %u%%)\r\n"
                "Tombstones     : %-12llu   HNSW Index : %s (max L%u)\r\n"
                "Memory Usage   : %.2f MiB       Text Docs  : %llu\r\n"
                "Query Cache    : %llu hits / %llu misses (%u%% hit rate)   Storage: %s",
                static_cast<unsigned long long>(st.active_vectors), st.dim,
                static_cast<unsigned long long>(st.total_slots), engine::metric_str(st.metric), slot_pct,
                static_cast<unsigned long long>(st.tombstones), st.hnsw_enabled ? "Enabled" : "Disabled", st.hnsw_max_level,
                static_cast<double>(st.memory_bytes) / (1024.0 * 1024.0),
                static_cast<unsigned long long>(st.text_docs),
                static_cast<unsigned long long>(st.cache_hits),
                static_cast<unsigned long long>(st.cache_misses), hit_pct,
                st.mmap_backed ? "mmap" : "memory");
  SetWindowTextA(s.ov_stats, buf);
}

inline void build(State &s, HINSTANCE hInst) {
  s.ov_group.add(ui::make_label(s.hwnd_main, hInst, "ENGINE & PERFORMANCE", 40, 192, 200, 20, s.theme.font_bold));
  s.ov_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_SAVE, "Save", 286, 188, 70, 26, s.theme.font_bold));
  s.ov_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_CHECKPOINT, "Checkpoint", 362, 188, 86, 26, s.theme.font_ui));
  s.ov_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_COMPACT, "Compact", 454, 188, 76, 26, s.theme.font_ui));
  s.ov_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_REBUILD, "Rebuild", 536, 188, 74, 26, s.theme.font_ui));
  s.ov_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_CLEAR_CACHE, "Clear Cache", 616, 188, 94, 26, s.theme.font_ui));
  s.ov_stats = s.ov_group.add(ui::make_edit(s.hwnd_main, hInst, "", 40, 224, 696, 102, s.theme.font_mono, ES_MULTILINE | ES_READONLY));

  s.ov_group.add(ui::make_label(s.hwnd_main, hInst, "GITHUB RELEASE UPDATES (SHA-256 VERIFIED)", 40, 370, 340, 20, s.theme.font_bold));
  s.ov_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_CHECK_UPDATE, "Check Update", 496, 366, 110, 26, s.theme.font_ui));
  s.ov_install_btn = s.ov_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_INSTALL_UPDATE, "Install Update", 612, 366, 110, 26, s.theme.font_bold, WS_DISABLED));
  s.ov_tag_edit = s.ov_group.add(ui::make_edit(s.hwnd_main, hInst, "latest", 40, 404, 180, 26, s.theme.font_mono));
  s.ov_upd_lbl = s.ov_group.add(ui::make_label(s.hwnd_main, hInst, "Not checked yet.", 234, 409, 488, 22, s.theme.font_ui));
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
      char confirm[256];
      std::snprintf(confirm, sizeof(confirm),
                    "Download, verify SHA-256 and install nbase v%s?\nStudio will close while the installer runs.",
                    s.pending_update.latest);
      if (MessageBoxA(hwnd, confirm, "nbase Studio - Install Update", MB_YESNO | MB_ICONQUESTION) == IDYES) {
        char err[256] = {0};
        if (nbase_updater_install(&s.pending_update, err, sizeof(err))) {
          DestroyWindow(hwnd);
        } else {
          MessageBoxA(hwnd, err[0] ? err : "Failed to install update.", "nbase Studio", MB_OK | MB_ICONERROR);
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
