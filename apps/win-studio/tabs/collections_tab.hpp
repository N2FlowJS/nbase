#ifndef NBASE_WIN_STUDIO_COLLECTIONS_TAB_HPP
#define NBASE_WIN_STUDIO_COLLECTIONS_TAB_HPP

#ifdef _WIN32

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

inline void refresh(State &s) {
  if (!s.col_list) return;
  SendMessageA(s.col_list, LB_RESETCONTENT, 0, 0);
  const bool def_active = (s.active_collection.empty() || s.active_collection == "default");
  if (def_active) {
    nbase_stats_t st;
    std::memset(&st, 0, sizeof(st));
    if (s.db && nbase_stats(s.db, &st) == NBASE_OK) {
      char row[256];
      std::snprintf(row, sizeof(row), "%-14s |  %4u dim  |  %-10s  |  %8llu vec  |  * active",
                    "default", st.dim, engine::metric_str(st.metric),
                    static_cast<unsigned long long>(st.active_vectors));
      SendMessageA(s.col_list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(row));
    }
  } else {
    std::string def_nbv = s.data_dir + "\\vectors.nbv";
    FILE *fp = std::fopen(def_nbv.c_str(), "rb");
    NbvHeaderLite hdr;
    std::memset(&hdr, 0, sizeof(hdr));
    bool ok_hdr = (fp && std::fread(&hdr, sizeof(hdr), 1, fp) == 1 &&
                   std::memcmp(hdr.magic, "NBASEVC1", 8) == 0);
    if (fp) std::fclose(fp);
    char row[256];
    if (ok_hdr) {
      std::snprintf(row, sizeof(row), "%-14s |  %4u dim  |  %-10s  |  %8llu vec  |  %.1f MB",
                    "default", hdr.dim,
                    engine::metric_str(static_cast<nbase_metric_t>(hdr.metric)),
                    static_cast<unsigned long long>(hdr.active_count), dir_file_mb(def_nbv));
    } else {
      std::snprintf(row, sizeof(row), "%-14s |  (on-disk)", "default");
    }
    SendMessageA(s.col_list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(row));
  }
  std::string col_dir = s.data_dir + "\\collections\\*";
  WIN32_FIND_DATAA fd;
  HANDLE h = FindFirstFileA(col_dir.c_str(), &fd);
  if (h != INVALID_HANDLE_VALUE) {
    do {
      if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
          std::strcmp(fd.cFileName, ".") != 0 && std::strcmp(fd.cFileName, "..") != 0) {
        const bool is_cur = (s.active_collection == fd.cFileName);
        if (is_cur && s.db) {
          nbase_stats_t st;
          std::memset(&st, 0, sizeof(st));
          if (nbase_stats(s.db, &st) == NBASE_OK) {
            char row[256];
            std::snprintf(row, sizeof(row), "%-14s |  %4u dim  |  %-10s  |  %8llu vec  |  * active",
                          fd.cFileName, st.dim, engine::metric_str(st.metric),
                          static_cast<unsigned long long>(st.active_vectors));
            SendMessageA(s.col_list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(row));
            continue;
          }
        }
        const std::string col_full = s.data_dir + "\\collections\\" + fd.cFileName;
        nbase_studio_cli::RelTableHeaderInfo rel;
        if (nbase_studio_cli::inspect_rel_table_dir(col_full, rel)) {
          char row[256];
          const double tmb = static_cast<double>(rel.size_bytes) / (1024.0 * 1024.0);
          std::snprintf(row, sizeof(row), "%-14s |  table (dim: 0) |  %8llu rows |  %.1f MB",
                        fd.cFileName, static_cast<unsigned long long>(rel.active_rows), tmb);
          SendMessageA(s.col_list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(row));
          continue;
        }
        std::string nbv_path = col_full + "\\vectors.nbv";
        FILE *fp = std::fopen(nbv_path.c_str(), "rb");
        NbvHeaderLite hdr;
        std::memset(&hdr, 0, sizeof(hdr));
        bool ok_hdr = (fp && std::fread(&hdr, sizeof(hdr), 1, fp) == 1 &&
                       std::memcmp(hdr.magic, "NBASEVC1", 8) == 0);
        if (fp) std::fclose(fp);
        char row[256];
        if (ok_hdr) {
          double mb = dir_file_mb(nbv_path);
          std::snprintf(row, sizeof(row), "%-14s |  %4u dim  |  %-10s  |  %8llu vec  |  %.1f MB",
                        fd.cFileName, hdr.dim,
                        engine::metric_str(static_cast<nbase_metric_t>(hdr.metric)),
                        static_cast<unsigned long long>(hdr.active_count), mb);
        } else {
          std::snprintf(row, sizeof(row), "%-14s |  (empty / initializing)", fd.cFileName);
        }
        SendMessageA(s.col_list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(row));
      }
    } while (FindNextFileA(h, &fd));
    FindClose(h);
  }
}

inline void build(State &s, HINSTANCE hInst) {
  s.col_group.add(ui::make_label(s.hwnd_main, hInst, "COLLECTIONS", 40, 192, 180, 20, s.theme.font_bold));
  s.col_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_COL_SWITCH, "Set Active", 436, 188, 94, 26, s.theme.font_bold));
  s.col_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_COL_OPEN, "Open Web", 538, 188, 92, 26, s.theme.font_ui));
  s.col_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_COL_DELETE, "Delete Selected", 638, 188, 130, 26, s.theme.font_ui));
  s.col_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_COL_REFRESH, "Refresh", 776, 188, 88, 26, s.theme.font_ui));
  s.col_list = s.col_group.add(ui::make_listbox(s.hwnd_main, hInst, 40, 224, 824, 174, s.theme.font_mono));
  s.col_group.add(ui::make_label(s.hwnd_main, hInst, "Name:", 40, 416, 48, 20, s.theme.font_ui));
  s.col_name = s.col_group.add(ui::make_edit(s.hwnd_main, hInst, "", 90, 412, 210, 26, s.theme.font_mono));
  s.col_group.add(ui::make_label(s.hwnd_main, hInst, "Dim:", 312, 416, 36, 20, s.theme.font_ui));
  s.col_dim = s.col_group.add(ui::make_edit(s.hwnd_main, hInst, "1024", 350, 412, 84, 26, s.theme.font_mono, ES_NUMBER));
  s.col_metric = s.col_group.add(ui::make_combo(s.hwnd_main, hInst, 446, 412, 240, 180, s.theme.font_ui));
  const char *cmetrics[7] = {"cosine", "euclidean", "inner_product", "squared_euclidean", "manhattan", "chebyshev", "hamming"};
  for (int i = 0; i < 7; i++) SendMessageA(s.col_metric, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(cmetrics[i]));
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
  if (id == ID_BTN_COL_OPEN) {
    ShellExecuteA(hwnd, "open", (std::string(s.url) + "/#collections").c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    s.set_status("Opened Collections page in Web Studio.");
    return true;
  }
  if (id == ID_BTN_COL_REFRESH) {
    refresh(s);
    s.set_status("Refreshed collections list.");
    return true;
  }
  if (id == ID_BTN_COL_CREATE) {
    char name[64] = {0};
    char dim_buf[16] = {0};
    GetWindowTextA(s.col_name, name, static_cast<int>(sizeof(name)));
    GetWindowTextA(s.col_dim, dim_buf, static_cast<int>(sizeof(dim_buf)));
    uint32_t dim = static_cast<uint32_t>(std::strtoul(dim_buf, nullptr, 10));
    int midx = s.col_metric ? static_cast<int>(SendMessageA(s.col_metric, CB_GETCURSEL, 0, 0)) : 0;
    if (!name[0] || dim == 0U || std::strcmp(name, "default") == 0) {
      s.set_status("Enter a valid non-default collection name and dimension.");
      return true;
    }
    bool valid_name = true;
    for (const char *p = name; *p; ++p) {
      char c = *p;
      if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '_' || c == '-')) {
        valid_name = false;
        break;
      }
    }
    if (!valid_name) {
      s.set_status("Collection name may only contain A-Z, a-z, 0-9, '_' or '-'.");
      return true;
    }
    std::string cols_root = s.data_dir + "\\collections";
    CreateDirectoryA(cols_root.c_str(), nullptr);
    std::string cdir = cols_root + "\\" + name;
    CreateDirectoryA(cdir.c_str(), nullptr);
    nbase_config_t cfg = nbase_config_default(dim);
    cfg.metric = engine::metric_from_idx(midx);
    nbase_db_t *tmp = nullptr;
    if (nbase_create(&cfg, &tmp) == NBASE_OK) {
      (void)nbase_save(tmp, cdir.c_str());
      nbase_close(tmp);
      SetWindowTextA(s.col_name, "");
      refresh(s);
      s.set_status("Created new collection on disk.");
    } else {
      s.set_status("Failed to create collection.");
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
    char prompt[160];
    std::snprintf(prompt, sizeof(prompt), "Delete collection '%s' and all its files permanently?", cname);
    if (MessageBoxA(hwnd, prompt, "nbase Studio - Delete Collection", MB_YESNO | MB_ICONWARNING) == IDYES) {
      engine::rm_dir_recursive(s.data_dir + "\\collections\\" + cname);
      refresh(s);
      s.set_status("Deleted collection directory.");
    }
    return true;
  }
  return false;
}

}  // namespace win_studio::tabs::collections

#endif  // _WIN32
#endif  // NBASE_WIN_STUDIO_COLLECTIONS_TAB_HPP
