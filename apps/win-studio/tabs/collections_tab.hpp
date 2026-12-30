#ifndef NBASE_WIN_STUDIO_COLLECTIONS_TAB_HPP
#define NBASE_WIN_STUDIO_COLLECTIONS_TAB_HPP

#ifdef _WIN32

#include <commdlg.h>
#include <shellapi.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "../../studio_cli.hpp"
#include "lib/engine.hpp"
#include "state.hpp"

namespace win_studio::tabs::collections {

struct NbvHeaderLite {
  uint8_t magic[8];
  uint32_t version;
  uint32_t dim;
  uint32_t metric;
  uint32_t flags;
  uint64_t slot_count;
  uint64_t active_count;
};

inline double dir_file_mb(const std::string &path) {
  WIN32_FILE_ATTRIBUTE_DATA fad;
  if (!GetFileAttributesExA(path.c_str(), GetFileExInfoStandard, &fad)) return 0.0;
  ULARGE_INTEGER sz;
  sz.LowPart = fad.nFileSizeLow;
  sz.HighPart = fad.nFileSizeHigh;
  return static_cast<double>(sz.QuadPart) / (1024.0 * 1024.0);
}

inline void compute_chip_rects(RECT out_rc[3]) {
  static constexpr int kWidths[3] = {96, 108, 104};
  int x = 40;
  for (int i = 0; i < 3; i++) {
    out_rc[i] = {x, 220, x + kWidths[i], 246};
    x += kWidths[i] + 8;
  }
}

inline void refresh(State &s) {
  if (!s.col_list) return;
  SendMessageA(s.col_list, LB_RESETCONTENT, 0, 0);
  s.col_counts = {};
  s.col_visible_count = 0U;
  const bool def_active = (s.active_collection.empty() || s.active_collection == "default");
  {
    bool has_def = false;
    char row[256] = {0};
    if (def_active) {
      nbase_stats_t st;
      std::memset(&st, 0, sizeof(st));
      if (s.db && nbase_stats(s.db, &st) == NBASE_OK) {
        has_def = true;
        std::snprintf(row, sizeof(row), "%-14s |  %4u dim  |  %-10s  |  %8llu vec  |  * active",
                      "default", st.dim, engine::metric_str(st.metric),
                      static_cast<unsigned long long>(st.active_vectors));
      }
    } else {
      has_def = true;
      std::string def_nbv = s.data_dir + "\\vectors.nbv";
      FILE *fp = std::fopen(def_nbv.c_str(), "rb");
      NbvHeaderLite hdr;
      std::memset(&hdr, 0, sizeof(hdr));
      bool ok_hdr = (fp && std::fread(&hdr, sizeof(hdr), 1, fp) == 1 &&
                     std::memcmp(hdr.magic, "NBASEVC1", 8) == 0);
      if (fp) std::fclose(fp);
      if (ok_hdr) {
        std::snprintf(row, sizeof(row), "%-14s |  %4u dim  |  %-10s  |  %8llu vec  |  %.1f MB",
                      "default", hdr.dim,
                      engine::metric_str(static_cast<nbase_metric_t>(hdr.metric)),
                      static_cast<unsigned long long>(hdr.active_count), dir_file_mb(def_nbv));
      } else {
        std::snprintf(row, sizeof(row), "%-14s |  (on-disk)", "default");
      }
    }
    if (has_def) {
      nbase_studio_cli::tally_collection_filter_counts(false, &s.col_counts);
      if (nbase_studio_cli::collection_matches_filter(false, s.col_filter)) {
        SendMessageA(s.col_list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(row));
        s.col_visible_count++;
      }
    }
  }
  std::string col_dir = s.data_dir + "\\collections\\*";
  WIN32_FIND_DATAA fd;
  HANDLE h = FindFirstFileA(col_dir.c_str(), &fd);
  if (h != INVALID_HANDLE_VALUE) {
    do {
      if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
          std::strcmp(fd.cFileName, ".") != 0 && std::strcmp(fd.cFileName, "..") != 0) {
        const bool is_cur = (s.active_collection == fd.cFileName);
        char row[256] = {0};
        bool is_table = false;
        bool active_added = false;
        if (is_cur && s.db) {
          nbase_stats_t st;
          std::memset(&st, 0, sizeof(st));
          if (nbase_stats(s.db, &st) == NBASE_OK) {
            std::snprintf(row, sizeof(row), "%-14s |  %4u dim  |  %-10s  |  %8llu vec  |  * active",
                          fd.cFileName, st.dim, engine::metric_str(st.metric),
                          static_cast<unsigned long long>(st.active_vectors));
            active_added = true;
          }
        }
        const std::string col_full = s.data_dir + "\\collections\\" + fd.cFileName;
        if (!active_added) {
          nbase_studio_cli::RelTableHeaderInfo rel;
          if (nbase_studio_cli::inspect_rel_table_dir(col_full, rel)) {
            is_table = true;
            const std::string tsz = nbase_studio_cli::format_size_human(rel.size_bytes);
            const char *wtag = (rel.wal_bytes > 16ULL) ? " [+WAL]" : "";
            std::snprintf(row, sizeof(row), "%-14s |  table (dim: 0) |  %8llu rows |  %s%s",
                          fd.cFileName, static_cast<unsigned long long>(rel.active_rows),
                          tsz.c_str(), wtag);
          } else {
            std::string nbv_path = col_full + "\\vectors.nbv";
            FILE *fp = std::fopen(nbv_path.c_str(), "rb");
            NbvHeaderLite hdr;
            std::memset(&hdr, 0, sizeof(hdr));
            bool ok_hdr = (fp && std::fread(&hdr, sizeof(hdr), 1, fp) == 1 &&
                           std::memcmp(hdr.magic, "NBASEVC1", 8) == 0);
            if (fp) std::fclose(fp);
            if (ok_hdr) {
              const uint64_t bytes = static_cast<uint64_t>(dir_file_mb(nbv_path) * 1024.0 * 1024.0);
              const std::string vsz = nbase_studio_cli::format_size_human(bytes);
              std::snprintf(row, sizeof(row), "%-14s |  %4u dim  |  %-10s  |  %8llu vec  |  %s",
                            fd.cFileName, hdr.dim,
                            engine::metric_str(static_cast<nbase_metric_t>(hdr.metric)),
                            static_cast<unsigned long long>(hdr.active_count), vsz.c_str());
            } else {
              std::snprintf(row, sizeof(row), "%-14s |  (empty / initializing)", fd.cFileName);
            }
          }
        }
        nbase_studio_cli::tally_collection_filter_counts(is_table, &s.col_counts);
        if (nbase_studio_cli::collection_matches_filter(is_table, s.col_filter)) {
          SendMessageA(s.col_list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(row));
          s.col_visible_count++;
        }
      }
    } while (FindNextFileA(h, &fd));
    FindClose(h);
  }
  if (s.hwnd_main) {
    InvalidateRect(s.hwnd_main, nullptr, FALSE);
  }
}

inline void build(State &s, HINSTANCE hInst) {
  s.col_group.add(ui::make_label(s.hwnd_main, hInst, "COLLECTIONS", 40, 192, 164, 20, s.theme.font_bold));
  s.col_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_COL_INSPECT, "Inspect", 212, 188, 72, 26, s.theme.font_ui));
  s.col_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_COL_EXPORT, "Export", 292, 188, 72, 26, s.theme.font_ui));
  s.col_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_COL_MAINTAIN, "Maintain", 372, 188, 82, 26, s.theme.font_ui));
  s.col_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_COL_SWITCH, "Set Active", 462, 188, 88, 26, s.theme.font_bold));
  s.col_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_COL_OPEN, "Open Web", 558, 188, 84, 26, s.theme.font_ui));
  s.col_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_COL_DELETE, "Delete Selected", 650, 188, 124, 26, s.theme.font_ui));
  s.col_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_COL_REFRESH, "Refresh", 782, 188, 82, 26, s.theme.font_ui));
  s.col_list = s.col_group.add(ui::make_listbox(s.hwnd_main, hInst, 40, 276, 824, 122, s.theme.font_mono));
  s.col_group.add(ui::make_label(s.hwnd_main, hInst, "Name:", 40, 416, 48, 20, s.theme.font_ui));
  s.col_name = s.col_group.add(ui::make_edit(s.hwnd_main, hInst, "", 90, 412, 210, 26, s.theme.font_mono));
  s.col_group.add(ui::make_label(s.hwnd_main, hInst, "Dim:", 312, 416, 36, 20, s.theme.font_ui));
  s.col_dim = s.col_group.add(ui::make_edit(s.hwnd_main, hInst, "1024", 350, 412, 84, 26, s.theme.font_mono, ES_NUMBER));
  s.col_metric = s.col_group.add(ui::make_combo(s.hwnd_main, hInst, 446, 412, 240, 180, s.theme.font_ui));
  size_t cmetrics_cnt = 0U;
  const char *const *cmetrics = nbase_studio_cli::collection_metric_options(&cmetrics_cnt);
  for (size_t i = 0U; i < cmetrics_cnt; i++) {
    SendMessageA(s.col_metric, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(cmetrics[i]));
  }
  SendMessageA(s.col_metric, CB_SETCURSEL, 0, 0);
  s.col_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_COL_CREATE, "Create Collection", 700, 412, 164, 26, s.theme.font_bold));
}

inline bool handle_command(State &s, HWND hwnd, int id) {
  if (id == ID_BTN_COL_SWITCH) {
    int sel = s.col_list ? static_cast<int>(SendMessageA(s.col_list, LB_GETCURSEL, 0, 0)) : LB_ERR;
    if (sel == LB_ERR) {
      s.set_status("Select a collection to activate.");
      return true;
    }
    char buf[256] = {0};
    SendMessageA(s.col_list, LB_GETTEXT, static_cast<WPARAM>(sel), reinterpret_cast<LPARAM>(buf));
    char cname[64] = {0};
    int ci = 0;
    while (buf[ci] && buf[ci] != ' ' && buf[ci] != '|' && ci < 63) {
      cname[ci] = buf[ci];
      ci++;
    }
    if (!cname[0] || s.active_collection == cname) {
      s.set_status("Collection is already active.");
      return true;
    }
    std::string target_dir = (std::strcmp(cname, "default") == 0)
                                 ? s.data_dir
                                 : (s.data_dir + "\\collections\\" + cname);
    nbase_studio_cli::RelTableHeaderInfo rel;
    if (std::strcmp(cname, "default") != 0 && nbase_studio_cli::inspect_rel_table_dir(target_dir, rel)) {
      std::string tmsg = std::string("Table collection '") + cname + "' (dim: 0, " +
                         std::to_string(static_cast<unsigned long long>(rel.active_rows)) +
                         " rows) is served via /api/collections/" + cname + "/rows*.";
      s.set_status(tmsg.c_str());
      return true;
    }
    nbase_db_t *new_db = nullptr;
    bool dummy_rebuild = false;
    nbase_status_t st = nbase_open_wal_fast(target_dir.c_str(), &new_db, &dummy_rebuild);
    if (st != NBASE_OK || !new_db) {
      s.set_status("Failed to open collection.");
      return true;
    }
    if (s.srv) {
      nbase_http_server_stop(s.srv);
      s.srv = nullptr;
    }
    if (s.db) {
      (void)nbase_wal_checkpoint(s.db);
      nbase_close(s.db);
    }
    s.db = new_db;
    s.active_collection = cname;
    nbase_http_config_t hcfg = nbase_http_config_default();
    hcfg.bind_host = "127.0.0.1";
    hcfg.port = s.port;
    hcfg.save_dir = target_dir.c_str();
    hcfg.studio_dir = nullptr;
    if (nbase_http_server_start(s.db, &hcfg, &s.srv) == NBASE_OK) {
      s.port = nbase_http_server_port(s.srv);
    }
    refresh(s);
    std::string msg = std::string("Active workspace collection: ") + cname;
    s.set_status(msg.c_str());
    return true;
  }
  if (id == ID_BTN_COL_MAINTAIN) {
    int sel = s.col_list ? static_cast<int>(SendMessageA(s.col_list, LB_GETCURSEL, 0, 0)) : LB_ERR;
    if (sel == LB_ERR) {
      s.set_status("Select a collection to maintain.");
      return true;
    }
    char buf[256] = {0};
    SendMessageA(s.col_list, LB_GETTEXT, static_cast<WPARAM>(sel), reinterpret_cast<LPARAM>(buf));
    char cname[64] = {0};
    int ci = 0;
    while (buf[ci] && buf[ci] != ' ' && buf[ci] != '|' && ci < 63) {
      cname[ci] = buf[ci];
      ci++;
    }
    std::string msg;
    const bool ok = nbase_studio_cli::maintain_collection_ui(
        s.data_dir, cname, s.active_collection, s.db, s.srv, msg);
    if (ok) refresh(s);
    s.set_status(msg.c_str());
    return true;
  }
  if (id == ID_BTN_COL_INSPECT) {
    int sel = s.col_list ? static_cast<int>(SendMessageA(s.col_list, LB_GETCURSEL, 0, 0)) : LB_ERR;
    if (sel == LB_ERR) {
      s.set_status("Select a collection to inspect.");
      return true;
    }
    char buf[256] = {0};
    SendMessageA(s.col_list, LB_GETTEXT, static_cast<WPARAM>(sel), reinterpret_cast<LPARAM>(buf));
    char cname[64] = {0};
    int ci = 0;
    while (buf[ci] && buf[ci] != ' ' && buf[ci] != '|' && ci < 63) {
      cname[ci] = buf[ci];
      ci++;
    }
    std::string title, body, err;
    if (!nbase_studio_cli::inspect_collection_ui(
            s.data_dir, cname, s.active_collection, s.db, 20U, title, body, err)) {
      s.set_status(err.empty() ? "Failed to inspect collection." : err.c_str());
      return true;
    }
    MessageBoxA(hwnd, body.c_str(), title.c_str(), MB_OK | MB_ICONINFORMATION);
    s.set_status(("Inspected collection '" + std::string(cname) + "'.").c_str());
    return true;
  }
  if (id == ID_BTN_COL_EXPORT) {
    int sel = s.col_list ? static_cast<int>(SendMessageA(s.col_list, LB_GETCURSEL, 0, 0)) : LB_ERR;
    if (sel == LB_ERR) {
      s.set_status("Select a collection to export.");
      return true;
    }
    char buf[256] = {0};
    SendMessageA(s.col_list, LB_GETTEXT, static_cast<WPARAM>(sel), reinterpret_cast<LPARAM>(buf));
    char cname[64] = {0};
    int ci = 0;
    while (buf[ci] && buf[ci] != ' ' && buf[ci] != '|' && ci < 63) {
      cname[ci] = buf[ci];
      ci++;
    }
    if (!cname[0]) {
      s.set_status("Select a collection to export.");
      return true;
    }
    wchar_t wpath[MAX_PATH] = {0};
    std::wstring def_name = engine::utf8_to_wide(std::string(cname) + ".ndjson");
    if (def_name.size() < MAX_PATH) {
      std::wmemcpy(wpath, def_name.c_str(), def_name.size() + 1U);
    }
    OPENFILENAMEW ofn;
    std::memset(&ofn, 0, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrFilter = L"NDJSON Files (*.ndjson)\0*.ndjson\0All Files\0*.*\0";
    ofn.lpstrDefExt = L"ndjson";
    ofn.lpstrFile = wpath;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = L"Export Collection as NDJSON";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetSaveFileNameW(&ofn)) return true;

    char narrow[MAX_PATH * 3] = {0};
    int np = WideCharToMultiByte(CP_ACP, 0, wpath, -1, narrow, static_cast<int>(sizeof(narrow)), nullptr, nullptr);
    if (np <= 0 || narrow[0] == '\0') {
      s.set_status("Invalid output file path.");
      return true;
    }
    uint64_t exported = 0ULL;
    std::string msg;
    (void)nbase_studio_cli::export_collection_ndjson_ui(
        s.data_dir, cname, s.active_collection, s.db, narrow, exported, msg);
    s.set_status(msg.c_str());
    return true;
  }
  if (id == ID_BTN_COL_OPEN) {
    (void)ui::open_url(hwnd, (std::string(s.url) + "/#collections").c_str());
    s.set_status("Opened Collections page in Web Studio.");
    return true;
  }
  if (id == ID_BTN_COL_REFRESH) {
    refresh(s);
    s.set_status("Refreshed collections list.");
    return true;
  }
  if (id == ID_BTN_COL_CREATE) {
    char name[80] = {0};
    char dim_buf[16] = {0};
    GetWindowTextA(s.col_name, name, static_cast<int>(sizeof(name) - 1));
    GetWindowTextA(s.col_dim, dim_buf, static_cast<int>(sizeof(dim_buf) - 1));
    unsigned long parsed_dim = 0;
    if (!nbase_studio_cli::parse_uint_range(dim_buf, 0UL, 65536UL, &parsed_dim)) {
      s.set_status("Dimension must be 0 (table) or 1..65536 (vector).");
      return true;
    }
    const uint32_t dim = static_cast<uint32_t>(parsed_dim);
    const int midx = s.col_metric ? static_cast<int>(SendMessageA(s.col_metric, CB_GETCURSEL, 0, 0)) : 0;
    std::string cerr;
    if (nbase_studio_cli::create_collection_dir(
            s.data_dir, name, dim, engine::metric_from_idx(midx), cerr)) {
      SetWindowTextA(s.col_name, "");
      refresh(s);
      s.set_status(dim == 0U ? "Created dim=0 table collection on disk." : "Created vector collection on disk.");
    } else {
      s.set_status(cerr.empty() ? "Failed to create collection." : cerr.c_str());
    }
    return true;
  }
  if (id == ID_BTN_COL_DELETE) {
    int sel = s.col_list ? static_cast<int>(SendMessageA(s.col_list, LB_GETCURSEL, 0, 0)) : LB_ERR;
    if (sel <= 0) {
      s.set_status("Select a non-default collection to delete.");
      return true;
    }
    char row[256] = {0};
    SendMessageA(s.col_list, LB_GETTEXT, sel, reinterpret_cast<LPARAM>(row));
    char cname[64] = {0};
    std::sscanf(row, "%63s", cname);
    if (s.active_collection == cname) {
      s.set_status("Cannot delete the active collection. Switch to 'default' first.");
      return true;
    }
    if (!cname[0] || std::strcmp(cname, "default") == 0) {
      s.set_status("Cannot delete the default collection.");
      return true;
    }
    const auto confirm = nbase_studio_cli::confirm_delete_collection_copy(cname);
    const std::string full_title = "nbase Studio - " + confirm.title;
    if (ui::confirm_dialog(hwnd, full_title.c_str(), confirm.message.c_str(), true)) {
      std::string dmsg;
      if (nbase_studio_cli::delete_collection_ui(
              s.data_dir, cname, s.active_collection, s.srv, dmsg)) {
        refresh(s);
      }
      s.set_status(dmsg.c_str());
    }
    return true;
  }
  return false;
}

}  // namespace win_studio::tabs::collections

#endif  // _WIN32
#endif  // NBASE_WIN_STUDIO_COLLECTIONS_TAB_HPP
