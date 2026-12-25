extern "C" {
#include "nbase.h"
#include "nbase_updater.h"
}

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#include "win32_ui.hpp"

static nbase_db_t *g_db = nullptr;
static nbase_http_server_t *g_srv = nullptr;
static uint16_t g_port = 1307U;
static char g_url[64] = "http://127.0.0.1:1307";
static std::string g_data_dir;
static std::string g_api_token;
static nbase_update_info_t g_pending_update;
static bool g_has_update_info = false;
static bool g_show_token = false;
static int g_active_tab = 0; /* 0=Overview, 1=Collections, 2=Search, 3=Config */

static win32_ui::Theme g_theme;
static HWND g_hwnd_main = nullptr;
static HWND g_tab_btns[4] = {nullptr, nullptr, nullptr, nullptr};
static HWND g_btn_open_web = nullptr;
static HWND g_lbl_status_bar = nullptr;

/* Tab groups */
static win32_ui::ControlGroup g_ov_group, g_col_group, g_srch_group, g_cfg_group;

/* Tab 0: Overview */
static HWND g_ov_stats = nullptr;
static HWND g_ov_tag_edit = nullptr;
static HWND g_ov_upd_lbl = nullptr;
static HWND g_ov_install_btn = nullptr;

/* Tab 1: Collections */
static HWND g_col_list = nullptr;
static HWND g_col_name = nullptr;
static HWND g_col_dim = nullptr;
static HWND g_col_metric = nullptr;

/* Tab 2: Search */
static HWND g_srch_query = nullptr;
static HWND g_srch_k = nullptr;
static HWND g_srch_out = nullptr;

/* Tab 3: Config */
static HWND g_cfg_token_edit = nullptr;
static HWND g_cfg_show_btn = nullptr;
static HWND g_cfg_url_edit = nullptr;
static HWND g_cfg_data_edit = nullptr;

enum {
  ID_TAB_0 = 100,
  ID_TAB_1 = 101,
  ID_TAB_2 = 102,
  ID_TAB_3 = 103,
  ID_BTN_OPEN_WEB = 110,
  ID_BTN_SAVE = 120,
  ID_BTN_CHECKPOINT = 121,
  ID_BTN_COMPACT = 122,
  ID_BTN_REBUILD = 123,
  ID_BTN_CHECK_UPDATE = 124,
  ID_BTN_INSTALL_UPDATE = 125,
  ID_BTN_COL_REFRESH = 130,
  ID_BTN_COL_CREATE = 131,
  ID_BTN_COL_DELETE = 132,
  ID_BTN_SRCH_RUN = 140,
  ID_BTN_SRCH_COPY = 141,
  ID_BTN_CFG_SHOW = 150,
  ID_BTN_CFG_GEN = 151,
  ID_BTN_CFG_COPY_TOK = 152,
  ID_BTN_CFG_COPY_URL = 153,
  ID_BTN_CFG_OPEN_DATA = 154,
  ID_BTN_CFG_SAVE_ENV = 155,
  ID_TIMER_STATS = 201
};

static const COLORREF CLR_NAVY = RGB(11, 60, 120);
static const COLORREF CLR_RED = RGB(220, 38, 38);
static const COLORREF CLR_BG = RGB(243, 245, 248);
static const COLORREF CLR_BORDER = RGB(213, 220, 230);
static const COLORREF CLR_WHITE = RGB(255, 255, 255);
static const COLORREF CLR_GREEN_BG = RGB(236, 253, 245);
static const COLORREF CLR_GREEN_BD = RGB(110, 231, 183);
static const COLORREF CLR_GREEN_TX = RGB(4, 120, 87);

static const char *win_metric_str(nbase_metric_t m) {
  switch (m) {
    case NBASE_METRIC_EUCLIDEAN: return "euclidean";
    case NBASE_METRIC_SQUARED_EUCLIDEAN: return "squared_euclidean";
    case NBASE_METRIC_COSINE: return "cosine";
    case NBASE_METRIC_INNER_PRODUCT: return "inner_product";
    case NBASE_METRIC_MANHATTAN: return "manhattan";
    case NBASE_METRIC_CHEBYSHEV: return "chebyshev";
    case NBASE_METRIC_HAMMING: return "hamming";
    default: return "unknown";
  }
}

static nbase_metric_t win_metric_from_idx(int idx) {
  switch (idx) {
    case 0: return NBASE_METRIC_COSINE;
    case 1: return NBASE_METRIC_EUCLIDEAN;
    case 2: return NBASE_METRIC_INNER_PRODUCT;
    case 3: return NBASE_METRIC_SQUARED_EUCLIDEAN;
    case 4: return NBASE_METRIC_MANHATTAN;
    case 5: return NBASE_METRIC_CHEBYSHEV;
    case 6: return NBASE_METRIC_HAMMING;
    default: return NBASE_METRIC_COSINE;
  }
}

static void win_rm_dir_shallow(const std::string &dir) {
  std::string pat = dir + "\\*";
  WIN32_FIND_DATAA fd;
  HANDLE h = FindFirstFileA(pat.c_str(), &fd);
  if (h != INVALID_HANDLE_VALUE) {
    do {
      if (strcmp(fd.cFileName, ".") == 0 || strcmp(fd.cFileName, "..") == 0) continue;
      std::string full = dir + "\\" + fd.cFileName;
      if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
        win_rm_dir_shallow(full);
      } else {
        DeleteFileA(full.c_str());
      }
    } while (FindNextFileA(h, &fd));
    FindClose(h);
  }
  RemoveDirectoryA(dir.c_str());
}

static std::string wide_to_utf8(const std::wstring &w) {
  if (w.empty()) return std::string();
  int len = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
  if (len <= 0) return std::string();
  std::string out(static_cast<size_t>(len), '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), &out[0], len, nullptr, nullptr);
  return out;
}

static std::wstring utf8_to_wide(const std::string &s) {
  if (s.empty()) return std::wstring();
  int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
  if (len <= 0) return std::wstring();
  std::wstring out(static_cast<size_t>(len), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), &out[0], len);
  return out;
}

static bool win_meta_iter_cb(const char *key, const nbase_meta_value_t *val, void *user_ctx) {
  auto *out = static_cast<std::string *>(user_ctx);
  if (!key || !val || !out) return true;
  if (!out->empty()) *out += "  |  ";
  *out += key;
  *out += "=";
  char tmp[64];
  switch (val->type) {
    case NBASE_META_INT64:
      snprintf(tmp, sizeof(tmp), "%lld", static_cast<long long>(val->as.i64));
      *out += tmp;
      break;
    case NBASE_META_DOUBLE:
      snprintf(tmp, sizeof(tmp), "%.6g", val->as.f64);
      *out += tmp;
      break;
    case NBASE_META_BOOL:
      *out += val->as.b ? "true" : "false";
      break;
    case NBASE_META_STRING: {
      const char *sv = val->as.str ? val->as.str : "";
      if (strlen(sv) > 96U) {
        out->append(sv, 96U);
        *out += "...";
      } else {
        *out += sv;
      }
      break;
    }
    default:
      *out += "?";
      break;
  }
  return true;
}

static void win_set_status(const char *msg) {
  if (g_lbl_status_bar) {
    SetWindowTextA(g_lbl_status_bar, msg);
  }
}

static void win_save_env_file() {
  std::string env_path = g_data_dir + "\\nbase.env";
  FILE *fp = fopen(env_path.c_str(), "wb");
  if (!fp) {
    win_set_status("Failed to write nbase.env.");
    return;
  }
  char tok[256] = {0};
  if (g_cfg_token_edit) GetWindowTextA(g_cfg_token_edit, tok, static_cast<int>(sizeof(tok)));
  fprintf(fp, "NBASE_API_KEY=%s\nNBASE_PORT=%u\nNBASE_DATA_DIR=%s\n",
          tok, static_cast<unsigned int>(g_port), g_data_dir.c_str());
  fclose(fp);
  win_set_status("Saved configuration to nbase.env.");
}

static void win_copy_text(HWND hwnd, const char *text) {
  if (!OpenClipboard(hwnd)) return;
  EmptyClipboard();
  size_t len = strlen(text) + 1U;
  HGLOBAL hmem = GlobalAlloc(GMEM_MOVEABLE, len);
  if (hmem) {
    void *ptr = GlobalLock(hmem);
    if (ptr) {
      memcpy(ptr, text, len);
      GlobalUnlock(hmem);
      SetClipboardData(CF_TEXT, hmem);
    }
  }
  CloseClipboard();
}

static std::string win_generate_token() {
  static const char hex[] = "0123456789abcdef";
  unsigned int seed = static_cast<unsigned int>(GetTickCount64() ^ reinterpret_cast<uintptr_t>(g_hwnd_main));
  std::string out;
  out.reserve(48);
  for (int i = 0; i < 48; i++) {
    seed = seed * 1664525U + 1013904223U;
    out.push_back(hex[(seed >> 16) & 0x0FU]);
  }
  return out;
}

static void win_refresh_overview() {
  if (!g_db || !g_ov_stats) return;
  nbase_stats_t st;
  memset(&st, 0, sizeof(st));
  if (nbase_stats(g_db, &st) != NBASE_OK) return;
  char buf[512];
  snprintf(buf, sizeof(buf),
           "Active Vectors : %-12llu   Dimensions : %u\r\n"
           "Total Slots    : %-12llu   Metric     : %s\r\n"
           "Tombstones     : %-12llu   HNSW Index : %s\r\n"
           "Memory Usage   : %.2f MiB       Text Docs  : %llu",
           static_cast<unsigned long long>(st.active_vectors), st.dim,
           static_cast<unsigned long long>(st.total_slots), win_metric_str(st.metric),
           static_cast<unsigned long long>(st.tombstones), st.hnsw_enabled ? "Enabled" : "Disabled",
           static_cast<double>(st.memory_bytes) / (1024.0 * 1024.0),
           static_cast<unsigned long long>(st.text_docs));
  SetWindowTextA(g_ov_stats, buf);
}

static void win_refresh_collections() {
  if (!g_col_list) return;
  SendMessageA(g_col_list, LB_RESETCONTENT, 0, 0);
  nbase_stats_t st;
  memset(&st, 0, sizeof(st));
  if (g_db && nbase_stats(g_db, &st) == NBASE_OK) {
    char row[256];
    snprintf(row, sizeof(row), "default   |  %u dim  |  %-10s  |  %llu vectors  |  loaded",
             st.dim, win_metric_str(st.metric), static_cast<unsigned long long>(st.active_vectors));
    SendMessageA(g_col_list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(row));
  }
  std::string col_dir = g_data_dir + "\\collections\\*";
  WIN32_FIND_DATAA fd;
  HANDLE h = FindFirstFileA(col_dir.c_str(), &fd);
  if (h != INVALID_HANDLE_VALUE) {
    do {
      if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
          strcmp(fd.cFileName, ".") != 0 && strcmp(fd.cFileName, "..") != 0) {
        char row[256];
        snprintf(row, sizeof(row), "%-9s |  on-disk collection (manage via Web UI or REST API)", fd.cFileName);
        SendMessageA(g_col_list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(row));
      }
    } while (FindNextFileA(h, &fd));
    FindClose(h);
  }
}

static void win_switch_tab(int tab) {
  g_active_tab = tab;
  g_ov_group.set_visible(tab == 0);
  g_col_group.set_visible(tab == 1);
  g_srch_group.set_visible(tab == 2);
  g_cfg_group.set_visible(tab == 3);

  if (tab == 0) {
    win_refresh_overview();
    win_set_status("Viewing Engine Overview & GitHub Release Updates.");
  } else if (tab == 1) {
    win_refresh_collections();
    win_set_status("Viewing Collections stored under data directory.");
  } else if (tab == 2) {
    win_set_status("Run live BM25 full-text search against the default collection.");
  } else if (tab == 3) {
    win_set_status("Editing Token, Endpoint & local Storage configuration.");
  }

  for (int i = 0; i < 4; i++) {
    if (g_tab_btns[i]) InvalidateRect(g_tab_btns[i], nullptr, TRUE);
  }
  InvalidateRect(g_hwnd_main, nullptr, TRUE);
}

static void win_paint(HWND hwnd) {
  PAINTSTRUCT ps;
  HDC hdc = BeginPaint(hwnd, &ps);
  RECT cli;
  GetClientRect(hwnd, &cli);

  FillRect(hdc, &cli, g_theme.br_bg);
  win32_ui::draw_stripe(hdc, cli.right, g_theme);

  /* White Header band */
  RECT hdr = {0, 4, cli.right, 68};
  FillRect(hdc, &hdr, g_theme.br_white);
  HPEN line_pen = CreatePen(PS_SOLID, 1, g_theme.border);
  HGDIOBJ old_pen = SelectObject(hdc, line_pen);
  MoveToEx(hdc, 0, 68, nullptr);
  LineTo(hdc, cli.right, 68);
  MoveToEx(hdc, 0, 114, nullptr);
  LineTo(hdc, cli.right, 114);
  MoveToEx(hdc, 0, cli.bottom - 28, nullptr);
  LineTo(hdc, cli.right, cli.bottom - 28);
  SelectObject(hdc, old_pen);
  DeleteObject(line_pen);

  /* Header icon & text */
  HICON hico = LoadIconA(GetModuleHandleA(nullptr), MAKEINTRESOURCEA(1));
  if (hico) DrawIconEx(hdc, 20, 18, hico, 34, 34, 0, nullptr, DI_NORMAL);
  SetBkMode(hdc, TRANSPARENT);
  HGDIOBJ old_font = SelectObject(hdc, g_theme.font_title);
  SetTextColor(hdc, g_theme.navy);
  TextOutA(hdc, 64, 16, "nbase Studio", 12);

  SelectObject(hdc, g_theme.font_mono);
  SetTextColor(hdc, g_theme.muted);
  char sub[128];
  snprintf(sub, sizeof(sub), "v%s  |  %s  |  127.0.0.1:%u",
           nbase_version(), nbase_simd_backend(), static_cast<unsigned int>(g_port));
  TextOutA(hdc, 64, 40, sub, static_cast<int>(strlen(sub)));

  RECT badge = {cli.right - 178, 21, cli.right - 20, 51};
  win32_ui::draw_badge(hdc, badge, "SERVICE RUNNING", g_theme);

  SelectObject(hdc, g_theme.font_title);
  SetTextColor(hdc, g_theme.navy);
  const char *titles[4] = {
      "Engine Overview & Administration",
      "Multi-Collection Management",
      "BM25 Full-Text Search",
      "Configuration & Token"
  };
  const char *subs[4] = {
      "Live stats, WAL persistence, HNSW rebuild, and SHA-256 verified GitHub Release updates.",
      "Inspect existing collections or create a new directory under your local data path.",
      "Run instant BM25 full-text queries directly against the embedded nbase engine.",
      "Manage Bearer API token, local HTTP endpoint, and storage directory."
  };
  TextOutA(hdc, 22, 126, titles[g_active_tab], static_cast<int>(strlen(titles[g_active_tab])));
  SelectObject(hdc, g_theme.font_ui);
  SetTextColor(hdc, g_theme.muted);
  TextOutA(hdc, 22, 150, subs[g_active_tab], static_cast<int>(strlen(subs[g_active_tab])));

  const int cw = cli.right - 44;
  if (g_active_tab == 0) {
    win32_ui::draw_card(hdc, 22, 178, cw, 162, g_theme);
    win32_ui::draw_card(hdc, 22, 356, cw, 116, g_theme);
  } else if (g_active_tab == 1 || g_active_tab == 2) {
    win32_ui::draw_card(hdc, 22, 178, cw, 294, g_theme);
  } else if (g_active_tab == 3) {
    win32_ui::draw_card(hdc, 22, 178, cw, 122, g_theme);
    win32_ui::draw_card(hdc, 22, 316, cw, 156, g_theme);
  }

  RECT ftr = {0, cli.bottom - 27, cli.right, cli.bottom};
  FillRect(hdc, &ftr, g_theme.br_white);

  SelectObject(hdc, old_font);
  EndPaint(hwnd, &ps);
}

static LRESULT CALLBACK studio_wnd_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
  switch (msg) {
    case WM_PAINT:
      win_paint(hwnd);
      return 0;
    case WM_CTLCOLORSTATIC: {
      HDC hdc = reinterpret_cast<HDC>(wParam);
      SetBkMode(hdc, TRANSPARENT);
      return reinterpret_cast<LRESULT>(g_theme.br_white);
    }
    case WM_DRAWITEM: {
      const DRAWITEMSTRUCT *dis = reinterpret_cast<const DRAWITEMSTRUCT *>(lParam);
      const bool is_tab = (dis->CtlID >= ID_TAB_0 && dis->CtlID <= ID_TAB_3);
      const bool is_primary = (dis->CtlID == ID_BTN_OPEN_WEB || (is_tab && static_cast<int>(dis->CtlID - ID_TAB_0) == g_active_tab));
      win32_ui::draw_owner_button(dis, is_primary, g_theme);
      return TRUE;
    }
    case WM_TIMER:
      if (wParam == ID_TIMER_STATS && g_active_tab == 0) {
        win_refresh_overview();
      }
      return 0;
    case WM_COMMAND: {
      int id = LOWORD(wParam);
      if (id >= ID_TAB_0 && id <= ID_TAB_3) {
        win_switch_tab(id - ID_TAB_0);
        return 0;
      }
      if (id == ID_BTN_OPEN_WEB) {
        ShellExecuteA(hwnd, "open", g_url, nullptr, nullptr, SW_SHOWNORMAL);
        win_set_status("Opened Web Studio in default browser.");
        return 0;
      }
      if (id == ID_BTN_SAVE) {
        nbase_status_t s = nbase_save(g_db, g_data_dir.c_str());
        win_set_status(s == NBASE_OK ? "Snapshot saved to disk." : nbase_strerror(s));
        win_refresh_overview();
        return 0;
      }
      if (id == ID_BTN_CHECKPOINT) {
        nbase_status_t s = nbase_wal_checkpoint(g_db);
        win_set_status(s == NBASE_OK ? "WAL checkpoint completed." : nbase_strerror(s));
        win_refresh_overview();
        return 0;
      }
      if (id == ID_BTN_COMPACT) {
        nbase_status_t s = nbase_compact(g_db);
        win_set_status(s == NBASE_OK ? "Storage compaction completed." : nbase_strerror(s));
        win_refresh_overview();
        return 0;
      }
      if (id == ID_BTN_REBUILD) {
        nbase_status_t s = nbase_rebuild_hnsw(g_db);
        win_set_status(s == NBASE_OK ? "HNSW index rebuilt." : nbase_strerror(s));
        win_refresh_overview();
        return 0;
      }
      if (id == ID_BTN_CHECK_UPDATE) {
        char tag[64] = "latest";
        if (g_ov_tag_edit) GetWindowTextA(g_ov_tag_edit, tag, static_cast<int>(sizeof(tag)));
        SetWindowTextA(g_ov_upd_lbl, "Checking GitHub releases...");
        char err[256] = {0};
        if (nbase_updater_check_tag(NBASE_UPDATE_DEFAULT_REPO, tag[0] ? tag : "latest", &g_pending_update, err, sizeof(err))) {
          g_has_update_info = (g_pending_update.asset_name[0] != '\0');
          EnableWindow(g_ov_install_btn, g_has_update_info ? TRUE : FALSE);
          char text[384];
          if (g_pending_update.update_available) {
            snprintf(text, sizeof(text), "Update available: v%s -> v%s (%s)",
                     g_pending_update.current, g_pending_update.latest, g_pending_update.asset_name);
          } else {
            snprintf(text, sizeof(text), "Current: v%s | Release: v%s (%s)",
                     g_pending_update.current, g_pending_update.latest, g_pending_update.asset_name);
          }
          SetWindowTextA(g_ov_upd_lbl, text);
          win_set_status(text);
        } else {
          g_has_update_info = false;
          EnableWindow(g_ov_install_btn, FALSE);
          SetWindowTextA(g_ov_upd_lbl, err[0] ? err : "Failed to check updates.");
          win_set_status(err[0] ? err : "Failed to check updates.");
        }
        return 0;
      }
      if (id == ID_BTN_INSTALL_UPDATE && g_has_update_info) {
        char confirm[256];
        snprintf(confirm, sizeof(confirm), "Download, verify SHA-256 and install nbase v%s?\nStudio will close while the installer runs.", g_pending_update.latest);
        if (MessageBoxA(hwnd, confirm, "nbase Studio - Install Update", MB_YESNO | MB_ICONQUESTION) == IDYES) {
          char err[256] = {0};
          if (nbase_updater_install(&g_pending_update, err, sizeof(err))) {
            DestroyWindow(hwnd);
          } else {
            MessageBoxA(hwnd, err[0] ? err : "Failed to install update.", "nbase Studio", MB_OK | MB_ICONERROR);
          }
        }
        return 0;
      }
      if (id == ID_BTN_COL_REFRESH) {
        win_refresh_collections();
        win_set_status("Refreshed collections list.");
        return 0;
      }
      if (id == ID_BTN_COL_CREATE) {
        char name[64] = {0};
        char dim_buf[16] = {0};
        GetWindowTextA(g_col_name, name, static_cast<int>(sizeof(name)));
        GetWindowTextA(g_col_dim, dim_buf, static_cast<int>(sizeof(dim_buf)));
        uint32_t dim = static_cast<uint32_t>(strtoul(dim_buf, nullptr, 10));
        int midx = g_col_metric ? static_cast<int>(SendMessageA(g_col_metric, CB_GETCURSEL, 0, 0)) : 0;
        if (!name[0] || dim == 0U || strcmp(name, "default") == 0) {
          win_set_status("Enter a valid non-default collection name and dimension.");
          return 0;
        }
        std::string cols_root = g_data_dir + "\\collections";
        CreateDirectoryA(cols_root.c_str(), nullptr);
        std::string cdir = cols_root + "\\" + name;
        CreateDirectoryA(cdir.c_str(), nullptr);
        nbase_config_t cfg = nbase_config_default(dim);
        cfg.metric = win_metric_from_idx(midx);
        nbase_db_t *tmp = nullptr;
        if (nbase_create(&cfg, &tmp) == NBASE_OK) {
          (void)nbase_save(tmp, cdir.c_str());
          nbase_close(tmp);
          SetWindowTextA(g_col_name, "");
          win_refresh_collections();
          win_set_status("Created new collection on disk.");
        } else {
          win_set_status("Failed to create collection.");
        }
        return 0;
      }
      if (id == ID_BTN_COL_DELETE) {
        int sel = g_col_list ? static_cast<int>(SendMessageA(g_col_list, LB_GETCURSEL, 0, 0)) : LB_ERR;
        if (sel <= 0) {
          win_set_status("Select a non-default collection to delete.");
          return 0;
        }
        char row[256] = {0};
        SendMessageA(g_col_list, LB_GETTEXT, sel, reinterpret_cast<LPARAM>(row));
        char cname[64] = {0};
        sscanf(row, "%63s", cname);
        if (!cname[0] || strcmp(cname, "default") == 0) {
          win_set_status("Cannot delete the default collection.");
          return 0;
        }
        char prompt[160];
        snprintf(prompt, sizeof(prompt), "Delete collection '%s' and all its files permanently?", cname);
        if (MessageBoxA(hwnd, prompt, "nbase Studio - Delete Collection", MB_YESNO | MB_ICONWARNING) == IDYES) {
          win_rm_dir_shallow(g_data_dir + "\\collections\\" + cname);
          win_refresh_collections();
          win_set_status("Deleted collection directory.");
        }
        return 0;
      }
      if (id == ID_BTN_SRCH_RUN) {
        wchar_t wquery[256] = {0};
        char kbuf[16] = "10";
        GetWindowTextW(g_srch_query, wquery, static_cast<int>(sizeof(wquery) / sizeof(wquery[0])));
        std::string query_utf8 = wide_to_utf8(wquery);
        const char *query = query_utf8.c_str();
        GetWindowTextA(g_srch_k, kbuf, static_cast<int>(sizeof(kbuf)));
        uint32_t k = static_cast<uint32_t>(strtoul(kbuf, nullptr, 10));
        if (k == 0U || k > 100U) k = 10U;
        nbase_scored_id_t results[100];
        uint32_t count = 0U;
        nbase_status_t s = nbase_search_text(g_db, query, k, nullptr, results, &count);
        if (s != NBASE_OK) {
          SetWindowTextA(g_srch_out, nbase_strerror(s));
          return 0;
        }
        std::string out;
        if (count == 0U) {
          out = "No matching documents found.";
        } else {
          for (uint32_t i = 0U; i < count; i++) {
            char line[160];
            snprintf(line, sizeof(line), "#%llu   |   score: %.5f\r\n",
                     static_cast<unsigned long long>(results[i].id), results[i].score);
            out += line;

            char tbuf[1024] = {0};
            size_t tlen = 0U;
            if (nbase_get_text(g_db, results[i].id, tbuf, sizeof(tbuf) - 1U, &tlen) == NBASE_OK && tlen > 0U) {
              out += "  Text: ";
              out.append(tbuf, tlen < sizeof(tbuf) - 1U ? tlen : sizeof(tbuf) - 1U);
              out += "\r\n";
            }

            std::string meta_line;
            if (nbase_foreach_meta(g_db, results[i].id, win_meta_iter_cb, &meta_line) == NBASE_OK && !meta_line.empty()) {
              out += "  Meta: ";
              out += meta_line;
              out += "\r\n";
            }
            out += "--------------------------------------------------------------------------\r\n";
          }
        }
        std::wstring wout = utf8_to_wide(out);
        SetWindowTextW(g_srch_out, wout.c_str());
        char smsg[96];
        snprintf(smsg, sizeof(smsg), "BM25 search returned %llu result(s).", static_cast<unsigned long long>(count));
        win_set_status(smsg);
        return 0;
      }
      if (id == ID_BTN_SRCH_COPY) {
        char out_buf[4096] = {0};
        GetWindowTextA(g_srch_out, out_buf, static_cast<int>(sizeof(out_buf)));
        win_copy_text(hwnd, out_buf);
        win_set_status("Copied search results to clipboard.");
        return 0;
      }
      if (id == ID_BTN_CFG_SAVE_ENV) {
        win_save_env_file();
        return 0;
      }
      if (id == ID_BTN_CFG_SHOW) {
        g_show_token = !g_show_token;
        SendMessageA(g_cfg_token_edit, EM_SETPASSWORDCHAR, g_show_token ? 0 : '*', 0);
        SetWindowTextA(g_cfg_show_btn, g_show_token ? "Hide" : "Show");
        InvalidateRect(g_cfg_token_edit, nullptr, TRUE);
        return 0;
      }
      if (id == ID_BTN_CFG_GEN) {
        g_api_token = win_generate_token();
        SetWindowTextA(g_cfg_token_edit, g_api_token.c_str());
        win_set_status("Generated new random API token (copy to use with clients).");
        return 0;
      }
      if (id == ID_BTN_CFG_COPY_TOK) {
        char tok[256] = {0};
        GetWindowTextA(g_cfg_token_edit, tok, static_cast<int>(sizeof(tok)));
        win_copy_text(hwnd, tok);
        win_set_status("Copied API token to clipboard.");
        return 0;
      }
      if (id == ID_BTN_CFG_COPY_URL) {
        win_copy_text(hwnd, g_url);
        win_set_status("Copied local endpoint URL to clipboard.");
        return 0;
      }
      if (id == ID_BTN_CFG_OPEN_DATA) {
        ShellExecuteA(hwnd, "open", g_data_dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        win_set_status("Opened data directory in Explorer.");
        return 0;
      }
      break;
    }
    case WM_DESTROY:
      KillTimer(hwnd, ID_TIMER_STATS);
      PostQuitMessage(0);
      return 0;
  }
  return DefWindowProcA(hwnd, msg, wParam, lParam);
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE, LPSTR, int nCmdShow) {
  uint16_t port = 1307U;
  uint32_t dim = 128U;
  const char *appdata = getenv("LOCALAPPDATA");
  g_data_dir = appdata ? (std::string(appdata) + "\\nbase\\data") : "nbase-data";
  for (int i = 1; i + 1 < __argc; i++) {
    if (strcmp(__argv[i], "--port") == 0) port = static_cast<uint16_t>(strtoul(__argv[++i], nullptr, 10));
    else if (strcmp(__argv[i], "--dim") == 0) dim = static_cast<uint32_t>(strtoul(__argv[++i], nullptr, 10));
    else if (strcmp(__argv[i], "--data-dir") == 0) g_data_dir = __argv[++i];
  }
  if (appdata) CreateDirectoryA((std::string(appdata) + "\\nbase").c_str(), nullptr);
  CreateDirectoryA(g_data_dir.c_str(), nullptr);

  std::string vec_path = g_data_dir + "\\vectors.nbv";
  FILE *fp = fopen(vec_path.c_str(), "rb");
  if (fp) {
    fclose(fp);
    if (nbase_open_wal(g_data_dir.c_str(), &g_db) != NBASE_OK) {
      MessageBoxA(nullptr, "Failed to open existing nbase WAL database.", "nbase Studio", MB_OK | MB_ICONERROR);
      return 1;
    }
  } else {
    nbase_config_t cfg = nbase_config_default(dim);
    if (nbase_create(&cfg, &g_db) != NBASE_OK || nbase_wal_enable(g_db, g_data_dir.c_str()) != NBASE_OK) {
      MessageBoxA(nullptr, "Failed to initialize nbase database.", "nbase Studio", MB_OK | MB_ICONERROR);
      return 1;
    }
  }

  nbase_http_config_t hcfg = nbase_http_config_default();
  hcfg.bind_host = "127.0.0.1";
  hcfg.port = port;
  hcfg.save_dir = g_data_dir.c_str();
  hcfg.studio_dir = nullptr;
  if (nbase_http_server_start(g_db, &hcfg, &g_srv) != NBASE_OK) {
    hcfg.port = 0U;
    if (nbase_http_server_start(g_db, &hcfg, &g_srv) != NBASE_OK) {
      nbase_close(g_db);
      MessageBoxA(nullptr, "Failed to start embedded nbase HTTP server.", "nbase Studio", MB_OK | MB_ICONERROR);
      return 1;
    }
  }
  g_port = nbase_http_server_port(g_srv);
  snprintf(g_url, sizeof(g_url), "http://127.0.0.1:%u", static_cast<unsigned int>(g_port));

  g_theme.init();

  WNDCLASSEXA wc;
  memset(&wc, 0, sizeof(wc));
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = studio_wnd_proc;
  wc.hInstance = hInst;
  wc.hIcon = LoadIconA(hInst, MAKEINTRESOURCEA(1));
  wc.hCursor = LoadCursorA(nullptr, IDC_ARROW);
  wc.hbrBackground = g_theme.br_bg;
  wc.lpszClassName = "NBaseStudioNativeWnd";
  RegisterClassExA(&wc);

  const int W = 796, H = 560;
  int sx = (GetSystemMetrics(SM_CXSCREEN) - W) / 2;
  int sy = (GetSystemMetrics(SM_CYSCREEN) - H) / 2;
  char title[128];
  snprintf(title, sizeof(title), "nbase Studio - Service Admin (v%s)", nbase_version());
  g_hwnd_main = CreateWindowExA(0, "NBaseStudioNativeWnd", title,
      WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
      sx, sy, W, H, nullptr, nullptr, hInst, nullptr);

  /* Header button */
  g_btn_open_web = win32_ui::make_button(g_hwnd_main, hInst, ID_BTN_OPEN_WEB, "Open Web UI", 474, 21, 120, 30, g_theme.font_bold, WS_VISIBLE | BS_OWNERDRAW);

  /* Horizontal Tabs */
  const char *tab_labels[4] = {"Overview", "Collections", "Search", "Configuration"};
  for (int i = 0; i < 4; i++) {
    g_tab_btns[i] = win32_ui::make_button(g_hwnd_main, hInst, ID_TAB_0 + i, tab_labels[i], 22 + i * 124, 76, 118, 30, g_theme.font_ui, WS_VISIBLE | BS_OWNERDRAW);
  }

  /* Bottom Status Bar */
  g_lbl_status_bar = win32_ui::make_label(g_hwnd_main, hInst, "Ready.", 22, H - 62, W - 56, 20, g_theme.font_ui, WS_VISIBLE | SS_LEFT);

  /* Tab 0: Overview */
  g_ov_group.add(win32_ui::make_label(g_hwnd_main, hInst, "ENGINE & PERFORMANCE", 40, 192, 260, 20, g_theme.font_bold));
  g_ov_group.add(win32_ui::make_button(g_hwnd_main, hInst, ID_BTN_SAVE, "Save Snapshot", 344, 188, 108, 26, g_theme.font_bold));
  g_ov_group.add(win32_ui::make_button(g_hwnd_main, hInst, ID_BTN_CHECKPOINT, "Checkpoint", 458, 188, 86, 26, g_theme.font_ui));
  g_ov_group.add(win32_ui::make_button(g_hwnd_main, hInst, ID_BTN_COMPACT, "Compact", 550, 188, 76, 26, g_theme.font_ui));
  g_ov_group.add(win32_ui::make_button(g_hwnd_main, hInst, ID_BTN_REBUILD, "Rebuild", 632, 188, 78, 26, g_theme.font_ui));
  g_ov_stats = g_ov_group.add(win32_ui::make_edit(g_hwnd_main, hInst, "", 40, 224, 696, 98, g_theme.font_mono, ES_MULTILINE | ES_READONLY));

  g_ov_group.add(win32_ui::make_label(g_hwnd_main, hInst, "GITHUB RELEASE UPDATES (SHA-256 VERIFIED)", 40, 370, 340, 20, g_theme.font_bold));
  g_ov_group.add(win32_ui::make_button(g_hwnd_main, hInst, ID_BTN_CHECK_UPDATE, "Check Update", 496, 366, 110, 26, g_theme.font_ui));
  g_ov_install_btn = g_ov_group.add(win32_ui::make_button(g_hwnd_main, hInst, ID_BTN_INSTALL_UPDATE, "Install Update", 612, 366, 110, 26, g_theme.font_bold, WS_DISABLED));
  g_ov_tag_edit = g_ov_group.add(win32_ui::make_edit(g_hwnd_main, hInst, "latest", 40, 404, 180, 26, g_theme.font_mono));
  g_ov_upd_lbl = g_ov_group.add(win32_ui::make_label(g_hwnd_main, hInst, "Not checked yet.", 234, 409, 488, 22, g_theme.font_ui));

  /* Tab 1: Collections */
  g_col_group.add(win32_ui::make_label(g_hwnd_main, hInst, "COLLECTIONS", 40, 192, 180, 20, g_theme.font_bold));
  g_col_group.add(win32_ui::make_button(g_hwnd_main, hInst, ID_BTN_COL_DELETE, "Delete Selected", 502, 188, 126, 26, g_theme.font_ui));
  g_col_group.add(win32_ui::make_button(g_hwnd_main, hInst, ID_BTN_COL_REFRESH, "Refresh", 636, 188, 86, 26, g_theme.font_ui));
  g_col_list = g_col_group.add(win32_ui::make_listbox(g_hwnd_main, hInst, 40, 224, 696, 170, g_theme.font_mono));
  g_col_group.add(win32_ui::make_label(g_hwnd_main, hInst, "Name:", 40, 412, 44, 20, g_theme.font_ui));
  g_col_name = g_col_group.add(win32_ui::make_edit(g_hwnd_main, hInst, "", 86, 408, 150, 26, g_theme.font_mono));
  g_col_group.add(win32_ui::make_label(g_hwnd_main, hInst, "Dim:", 246, 412, 34, 20, g_theme.font_ui));
  g_col_dim = g_col_group.add(win32_ui::make_edit(g_hwnd_main, hInst, "1024", 282, 408, 72, 26, g_theme.font_mono, ES_NUMBER));
  g_col_metric = g_col_group.add(win32_ui::make_combo(g_hwnd_main, hInst, 366, 408, 196, 180, g_theme.font_ui));
  const char *cmetrics[7] = {"cosine", "euclidean", "inner_product", "squared_euclidean", "manhattan", "chebyshev", "hamming"};
  for (int i = 0; i < 7; i++) SendMessageA(g_col_metric, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(cmetrics[i]));
  SendMessageA(g_col_metric, CB_SETCURSEL, 0, 0);
  g_col_group.add(win32_ui::make_button(g_hwnd_main, hInst, ID_BTN_COL_CREATE, "Create Collection", 574, 408, 148, 26, g_theme.font_bold));

  /* Tab 2: Search */
  g_srch_group.add(win32_ui::make_label(g_hwnd_main, hInst, "BM25 FULL-TEXT QUERY", 40, 192, 220, 20, g_theme.font_bold));
  g_srch_group.add(win32_ui::make_button(g_hwnd_main, hInst, ID_BTN_SRCH_COPY, "Copy Results", 626, 188, 110, 26, g_theme.font_ui));
  g_srch_query = g_srch_group.add(win32_ui::make_edit(g_hwnd_main, hInst, "", 40, 222, 480, 26, g_theme.font_ui));
  g_srch_group.add(win32_ui::make_label(g_hwnd_main, hInst, "Top K:", 534, 226, 44, 20, g_theme.font_ui));
  g_srch_k = g_srch_group.add(win32_ui::make_edit(g_hwnd_main, hInst, "10", 580, 222, 54, 26, g_theme.font_mono, ES_NUMBER));
  g_srch_group.add(win32_ui::make_button(g_hwnd_main, hInst, ID_BTN_SRCH_RUN, "Run Search", 644, 222, 92, 26, g_theme.font_bold));
  g_srch_out = g_srch_group.add(win32_ui::make_edit(g_hwnd_main, hInst, "", 40, 262, 696, 188, g_theme.font_mono, ES_MULTILINE | ES_READONLY | WS_VSCROLL));

  /* Tab 3: Config */
  g_cfg_group.add(win32_ui::make_label(g_hwnd_main, hInst, "TOKEN & SECRET", 40, 192, 220, 20, g_theme.font_bold));
  g_cfg_group.add(win32_ui::make_button(g_hwnd_main, hInst, ID_BTN_CFG_SAVE_ENV, "Save .env", 626, 188, 110, 26, g_theme.font_bold));
  g_cfg_group.add(win32_ui::make_label(g_hwnd_main, hInst, "NBASE_API_KEY (Bearer Token)", 40, 220, 260, 18, g_theme.font_ui));
  g_cfg_token_edit = g_cfg_group.add(win32_ui::make_edit(g_hwnd_main, hInst, "", 40, 242, 466, 26, g_theme.font_mono, ES_AUTOHSCROLL | ES_PASSWORD));
  g_cfg_show_btn = g_cfg_group.add(win32_ui::make_button(g_hwnd_main, hInst, ID_BTN_CFG_SHOW, "Show", 514, 242, 66, 26, g_theme.font_ui));
  g_cfg_group.add(win32_ui::make_button(g_hwnd_main, hInst, ID_BTN_CFG_GEN, "Generate", 586, 242, 82, 26, g_theme.font_ui));
  g_cfg_group.add(win32_ui::make_button(g_hwnd_main, hInst, ID_BTN_CFG_COPY_TOK, "Copy", 674, 242, 62, 26, g_theme.font_ui));

  g_cfg_group.add(win32_ui::make_label(g_hwnd_main, hInst, "SERVER & STORAGE", 40, 330, 220, 20, g_theme.font_bold));
  g_cfg_group.add(win32_ui::make_label(g_hwnd_main, hInst, "HTTP Endpoint", 40, 358, 120, 18, g_theme.font_ui));
  g_cfg_url_edit = g_cfg_group.add(win32_ui::make_edit(g_hwnd_main, hInst, g_url, 40, 378, 560, 26, g_theme.font_mono, ES_READONLY));
  g_cfg_group.add(win32_ui::make_button(g_hwnd_main, hInst, ID_BTN_CFG_COPY_URL, "Copy URL", 608, 378, 128, 26, g_theme.font_ui));
  g_cfg_group.add(win32_ui::make_label(g_hwnd_main, hInst, "Data Directory", 40, 412, 120, 18, g_theme.font_ui));
  g_cfg_data_edit = g_cfg_group.add(win32_ui::make_edit(g_hwnd_main, hInst, g_data_dir.c_str(), 40, 432, 560, 26, g_theme.font_mono, ES_READONLY));
  g_cfg_group.add(win32_ui::make_button(g_hwnd_main, hInst, ID_BTN_CFG_OPEN_DATA, "Open Folder", 608, 432, 128, 26, g_theme.font_ui));

  win_switch_tab(0);
  SetTimer(g_hwnd_main, ID_TIMER_STATS, 3000, nullptr);
  ShowWindow(g_hwnd_main, nCmdShow);
  UpdateWindow(g_hwnd_main);

  MSG msg;
  while (GetMessageA(&msg, nullptr, 0, 0) > 0) {
    TranslateMessage(&msg);
    DispatchMessageA(&msg);
  }

  g_theme.destroy();
  nbase_http_server_stop(g_srv);
  (void)nbase_wal_checkpoint(g_db);
  nbase_close(g_db);
  return 0;
}

#else

#include <gtk/gtk.h>
#include <sys/stat.h>

struct StudioApp {
  nbase_db_t *db = nullptr;
  nbase_http_server_t *srv = nullptr;
  uint16_t port = 0U;
  std::string url;
  std::string data_dir;

  GtkWidget *window = nullptr;
  GtkWidget *lbl_version = nullptr;
  GtkWidget *lbl_simd = nullptr;
  GtkWidget *lbl_vectors = nullptr;
  GtkWidget *lbl_dim = nullptr;
  GtkWidget *lbl_metric = nullptr;
  GtkWidget *lbl_memory = nullptr;
  GtkWidget *lbl_hnsw = nullptr;
  GtkWidget *lbl_url = nullptr;
  GtkWidget *lbl_update = nullptr;
  GtkWidget *entry_tag = nullptr;
  GtkWidget *btn_install = nullptr;
  nbase_update_info_t pending_update = {};
  bool has_update_info = false;
};

static const char *metric_str(nbase_metric_t m) {
  switch (m) {
    case NBASE_METRIC_EUCLIDEAN: return "euclidean";
    case NBASE_METRIC_SQUARED_EUCLIDEAN: return "squared_euclidean";
    case NBASE_METRIC_COSINE: return "cosine";
    case NBASE_METRIC_INNER_PRODUCT: return "inner_product";
    case NBASE_METRIC_MANHATTAN: return "manhattan";
    case NBASE_METRIC_CHEBYSHEV: return "chebyshev";
    case NBASE_METRIC_HAMMING: return "hamming";
    default: return "unknown";
  }
}

static void refresh_stats(StudioApp *app) {
  if (!app || !app->db) return;
  nbase_stats_t st;
  std::memset(&st, 0, sizeof(st));
  if (nbase_stats(app->db, &st) != NBASE_OK) return;

  char buf[128];
  std::snprintf(buf, sizeof(buf), "v%s", nbase_version());
  gtk_label_set_text(GTK_LABEL(app->lbl_version), buf);
  gtk_label_set_text(GTK_LABEL(app->lbl_simd), nbase_simd_backend());
  std::snprintf(buf, sizeof(buf), "%llu", static_cast<unsigned long long>(st.active_vectors));
  gtk_label_set_text(GTK_LABEL(app->lbl_vectors), buf);
  std::snprintf(buf, sizeof(buf), "%u", st.dim);
  gtk_label_set_text(GTK_LABEL(app->lbl_dim), buf);
  gtk_label_set_text(GTK_LABEL(app->lbl_metric), metric_str(st.metric));
  std::snprintf(buf, sizeof(buf), "%.2f MiB", static_cast<double>(st.memory_bytes) / (1024.0 * 1024.0));
  gtk_label_set_text(GTK_LABEL(app->lbl_memory), buf);
  std::snprintf(buf, sizeof(buf), "%s", st.hnsw_enabled ? "Enabled" : "Disabled");
  gtk_label_set_text(GTK_LABEL(app->lbl_hnsw), buf);
  gtk_label_set_text(GTK_LABEL(app->lbl_url), app->url.c_str());
}

static void on_refresh_clicked(GtkWidget *, gpointer data) {
  refresh_stats(static_cast<StudioApp *>(data));
}

static void on_open_web_clicked(GtkWidget *, gpointer data) {
  StudioApp *app = static_cast<StudioApp *>(data);
  std::string cmd = "xdg-open \"" + app->url + "\" >/dev/null 2>&1 &";
  int rc = std::system(cmd.c_str());
  (void)rc;
}

static void on_check_update_clicked(GtkWidget *, gpointer data) {
  StudioApp *app = static_cast<StudioApp *>(data);
  const char *tag = app->entry_tag ? gtk_entry_get_text(GTK_ENTRY(app->entry_tag)) : "latest";
  if (!tag || tag[0] == '\0') tag = "latest";
  char err[256] = {0};
  if (nbase_updater_check_tag(NBASE_UPDATE_DEFAULT_REPO, tag, &app->pending_update, err, sizeof(err))) {
    app->has_update_info = (app->pending_update.asset_name[0] != '\0');
    gtk_widget_set_sensitive(app->btn_install, app->has_update_info ? TRUE : FALSE);
    char msg[320];
    if (app->pending_update.update_available) {
      std::snprintf(msg, sizeof(msg), "Update available: v%s -> v%s (%s)",
                    app->pending_update.current, app->pending_update.latest, app->pending_update.asset_name);
    } else {
      std::snprintf(msg, sizeof(msg), "Current: v%s | Release: v%s (%s)",
                    app->pending_update.current, app->pending_update.latest, app->pending_update.asset_name);
    }
    gtk_label_set_text(GTK_LABEL(app->lbl_update), msg);
  } else {
    app->has_update_info = false;
    gtk_widget_set_sensitive(app->btn_install, FALSE);
    gtk_label_set_text(GTK_LABEL(app->lbl_update), err[0] ? err : "Update check failed");
  }
}

static void on_install_update_clicked(GtkWidget *, gpointer data) {
  StudioApp *app = static_cast<StudioApp *>(data);
  if (!app->has_update_info) return;
  GtkWidget *dlg = gtk_message_dialog_new(
      GTK_WINDOW(app->window), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_YES_NO,
      "Download, verify SHA-256 and install nbase v%s (%s)?",
      app->pending_update.latest, app->pending_update.asset_name);
  int resp = gtk_dialog_run(GTK_DIALOG(dlg));
  gtk_widget_destroy(dlg);
  if (resp != GTK_RESPONSE_YES) return;

  gtk_label_set_text(GTK_LABEL(app->lbl_update), "Downloading, verifying SHA-256 and installing...");
  char err[256] = {0};
  if (nbase_updater_install(&app->pending_update, err, sizeof(err))) {
    char msg[160];
    std::snprintf(msg, sizeof(msg), "Installed nbase v%s successfully. Restart Studio to apply.", app->pending_update.latest);
    gtk_label_set_text(GTK_LABEL(app->lbl_update), msg);
  } else {
    gtk_label_set_text(GTK_LABEL(app->lbl_update), err[0] ? err : "Update install failed");
  }
}

static GtkWidget *make_stat_row(GtkGrid *grid, int row, const char *label) {
  GtkWidget *k = gtk_label_new(label);
  gtk_widget_set_halign(k, GTK_ALIGN_START);
  gtk_style_context_add_class(gtk_widget_get_style_context(k), "dim-label");
  GtkWidget *v = gtk_label_new("—");
  gtk_widget_set_halign(v, GTK_ALIGN_START);
  gtk_label_set_selectable(GTK_LABEL(v), TRUE);
  gtk_grid_attach(grid, k, 0, row, 1, 1);
  gtk_grid_attach(grid, v, 1, row, 1, 1);
  return v;
}

static bool init_backend(StudioApp *app, uint16_t port, uint32_t dim, const std::string &dir) {
  app->data_dir = dir;
  (void)mkdir(dir.c_str(), 0755);

  std::string vec_path = dir + "/vectors.nbv";
  struct stat st;
  if (stat(vec_path.c_str(), &st) == 0) {
    if (nbase_open_wal(dir.c_str(), &app->db) != NBASE_OK) {
      return false;
    }
  } else {
    nbase_config_t cfg = nbase_config_default(dim);
    if (nbase_create(&cfg, &app->db) != NBASE_OK || nbase_wal_enable(app->db, dir.c_str()) != NBASE_OK) {
      return false;
    }
  }

  nbase_http_config_t hcfg = nbase_http_config_default();
  hcfg.bind_host = "127.0.0.1";
  hcfg.port = port;
  hcfg.save_dir = app->data_dir.c_str();
  hcfg.studio_dir = nullptr; /* Serve embedded Studio compiled directly into C binary */
  if (nbase_http_server_start(app->db, &hcfg, &app->srv) != NBASE_OK) {
    hcfg.port = 0U;
    if (nbase_http_server_start(app->db, &hcfg, &app->srv) != NBASE_OK) {
      nbase_close(app->db);
      app->db = nullptr;
      return false;
    }
  }
  app->port = nbase_http_server_port(app->srv);
  char url_buf[64];
  std::snprintf(url_buf, sizeof(url_buf), "http://127.0.0.1:%u", static_cast<unsigned int>(app->port));
  app->url = url_buf;
  return true;
}

int main(int argc, char **argv) {
  uint16_t port = 1307U;
  uint32_t dim = 128U;
  const char *home = std::getenv("HOME");
  std::string data_dir = home ? (std::string(home) + "/.local/share/nbase") : "./nbase-data";
  for (int i = 1; i + 1 < argc; i++) {
    if (std::strcmp(argv[i], "--port") == 0) {
      port = static_cast<uint16_t>(std::strtoul(argv[++i], nullptr, 10));
    } else if (std::strcmp(argv[i], "--dim") == 0) {
      dim = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
    } else if (std::strcmp(argv[i], "--data-dir") == 0) {
      data_dir = argv[++i];
    }
  }

  StudioApp app;
  if (!init_backend(&app, port, dim, data_dir)) {
    std::fprintf(stderr, "Failed to initialize nbase Studio backend at %s\n", data_dir.c_str());
    return 1;
  }

  gtk_init(&argc, &argv);

  app.window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
  char title[128];
  std::snprintf(title, sizeof(title), "nbase Studio v%s", nbase_version());
  gtk_window_set_title(GTK_WINDOW(app.window), title);
  gtk_window_set_default_size(GTK_WINDOW(app.window), 480, 360);
  gtk_container_set_border_width(GTK_CONTAINER(app.window), 18);

  if (std::FILE *f = std::fopen("assets/nbase-256.png", "rb")) {
    std::fclose(f);
    gtk_window_set_icon_from_file(GTK_WINDOW(app.window), "assets/nbase-256.png", nullptr);
  } else {
    gtk_window_set_icon_from_file(GTK_WINDOW(app.window), "/usr/share/icons/hicolor/256x256/apps/nbase.png", nullptr);
  }

  GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
  gtk_container_add(GTK_CONTAINER(app.window), vbox);

  GtkWidget *header_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
  const char *icon_path = nullptr;
  if (std::FILE *f = std::fopen("assets/nbase-256.png", "rb")) {
    std::fclose(f);
    icon_path = "assets/nbase-256.png";
  } else if (std::FILE *f2 = std::fopen("/usr/share/icons/hicolor/256x256/apps/nbase.png", "rb")) {
    std::fclose(f2);
    icon_path = "/usr/share/icons/hicolor/256x256/apps/nbase.png";
  }
  if (icon_path) {
    GdkPixbuf *pb = gdk_pixbuf_new_from_file_at_scale(icon_path, 42, 42, TRUE, nullptr);
    if (pb) {
      GtkWidget *img = gtk_image_new_from_pixbuf(pb);
      g_object_unref(pb);
      gtk_box_pack_start(GTK_BOX(header_box), img, FALSE, FALSE, 0);
    }
  }
  GtkWidget *heading = gtk_label_new(nullptr);
  gtk_label_set_markup(GTK_LABEL(heading), "<span size='large' weight='bold'>nbase Studio (Native C++17)</span>");
  gtk_widget_set_halign(heading, GTK_ALIGN_START);
  gtk_box_pack_start(GTK_BOX(header_box), heading, TRUE, TRUE, 0);
  gtk_box_pack_start(GTK_BOX(vbox), header_box, FALSE, FALSE, 0);

  GtkWidget *grid = gtk_grid_new();
  gtk_grid_set_column_spacing(GTK_GRID(grid), 20);
  gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
  app.lbl_version = make_stat_row(GTK_GRID(grid), 0, "Engine version:");
  app.lbl_simd = make_stat_row(GTK_GRID(grid), 1, "SIMD backend:");
  app.lbl_vectors = make_stat_row(GTK_GRID(grid), 2, "Active vectors:");
  app.lbl_dim = make_stat_row(GTK_GRID(grid), 3, "Default dimension:");
  app.lbl_metric = make_stat_row(GTK_GRID(grid), 4, "Default metric:");
  app.lbl_memory = make_stat_row(GTK_GRID(grid), 5, "Memory usage:");
  app.lbl_hnsw = make_stat_row(GTK_GRID(grid), 6, "HNSW index:");
  app.lbl_url = make_stat_row(GTK_GRID(grid), 7, "Local endpoint:");
  gtk_box_pack_start(GTK_BOX(vbox), grid, TRUE, TRUE, 0);

  GtkWidget *upd_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
  GtkWidget *lbl_tag = gtk_label_new("Release tag:");
  app.entry_tag = gtk_entry_new();
  gtk_entry_set_text(GTK_ENTRY(app.entry_tag), "latest");
  gtk_entry_set_placeholder_text(GTK_ENTRY(app.entry_tag), "latest or v1.28.0");
  GtkWidget *btn_upd = gtk_button_new_with_label("Check Update");
  app.btn_install = gtk_button_new_with_label("Install Update");
  gtk_widget_set_sensitive(app.btn_install, FALSE);
  gtk_box_pack_start(GTK_BOX(upd_row), lbl_tag, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(upd_row), app.entry_tag, TRUE, TRUE, 0);
  gtk_box_pack_start(GTK_BOX(upd_row), btn_upd, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(upd_row), app.btn_install, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(vbox), upd_row, FALSE, FALSE, 0);

  app.lbl_update = gtk_label_new("GitHub release status: not checked yet");
  gtk_widget_set_halign(app.lbl_update, GTK_ALIGN_START);
  gtk_label_set_line_wrap(GTK_LABEL(app.lbl_update), TRUE);
  gtk_box_pack_start(GTK_BOX(vbox), app.lbl_update, FALSE, FALSE, 0);

  GtkWidget *btns = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
  GtkWidget *btn_open = gtk_button_new_with_label("Open Web Studio");
  GtkWidget *btn_ref = gtk_button_new_with_label("Refresh");
  gtk_box_pack_start(GTK_BOX(btns), btn_open, TRUE, TRUE, 0);
  gtk_box_pack_start(GTK_BOX(btns), btn_ref, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(vbox), btns, FALSE, FALSE, 0);

  g_signal_connect(btn_open, "clicked", G_CALLBACK(on_open_web_clicked), &app);
  g_signal_connect(btn_ref, "clicked", G_CALLBACK(on_refresh_clicked), &app);
  g_signal_connect(btn_upd, "clicked", G_CALLBACK(on_check_update_clicked), &app);
  g_signal_connect(app.btn_install, "clicked", G_CALLBACK(on_install_update_clicked), &app);
  g_signal_connect(app.window, "destroy", G_CALLBACK(gtk_main_quit), nullptr);

  refresh_stats(&app);
  gtk_widget_show_all(app.window);
  gtk_main();

  nbase_http_server_stop(app.srv);
  (void)nbase_wal_checkpoint(app.db);
  nbase_close(app.db);
  return 0;
}

#endif
