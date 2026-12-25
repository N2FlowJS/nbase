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

static nbase_db_t *g_db = nullptr;
static nbase_http_server_t *g_srv = nullptr;
static uint16_t g_port = 1307U;
static char g_url[64] = "http://127.0.0.1:1307";
static std::string g_data_dir;
static HFONT g_font_ui = nullptr;
static HFONT g_font_title = nullptr;
static HWND g_lbl_stats = nullptr;
static HWND g_lbl_update = nullptr;
static HWND g_tag_edit = nullptr;
static HWND g_install_btn = nullptr;
static nbase_update_info_t g_pending_update;
static bool g_has_update_info = false;

enum {
  ID_BTN_OPEN = 101,
  ID_BTN_CHECK_UPDATE = 102,
  ID_BTN_INSTALL_UPDATE = 103,
  ID_BTN_QUIT = 104,
  ID_EDIT_TAG = 105,
  ID_BTN_REFRESH = 106,
  ID_BTN_COPY_URL = 107,
  ID_BTN_OPEN_DATA = 108,
  ID_TIMER_STATS = 201
};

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

static void win_refresh_stats() {
  if (!g_db || !g_lbl_stats) return;
  nbase_stats_t st;
  memset(&st, 0, sizeof(st));
  if (nbase_stats(g_db, &st) != NBASE_OK) return;
  char buf[512];
  snprintf(buf, sizeof(buf),
           "Engine:    v%s (%s)\r\n"
           "Vectors:   %llu active  |  %u dim  |  %s\r\n"
           "Memory:    %.2f MiB  |  HNSW: %s\r\n"
           "Endpoint:  %s\r\n"
           "Data dir:  %s",
           nbase_version(), nbase_simd_backend(),
           static_cast<unsigned long long>(st.active_vectors), st.dim, win_metric_str(st.metric),
           static_cast<double>(st.memory_bytes) / (1024.0 * 1024.0),
           st.hnsw_enabled ? "Enabled" : "Disabled",
           g_url, g_data_dir.c_str());
  SetWindowTextA(g_lbl_stats, buf);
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

static void apply_font(HWND child, HFONT font) {
  if (child && font) {
    SendMessageA(child, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
  }
}

static LRESULT CALLBACK studio_wnd_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
  switch (msg) {
    case WM_TIMER:
      if (wParam == ID_TIMER_STATS) {
        win_refresh_stats();
        return 0;
      }
      break;
    case WM_COMMAND:
      if (LOWORD(wParam) == ID_BTN_OPEN) {
        ShellExecuteA(hwnd, "open", g_url, nullptr, nullptr, SW_SHOWNORMAL);
        return 0;
      }
      if (LOWORD(wParam) == ID_BTN_REFRESH) {
        win_refresh_stats();
        return 0;
      }
      if (LOWORD(wParam) == ID_BTN_COPY_URL) {
        win_copy_text(hwnd, g_url);
        if (g_lbl_update) SetWindowTextA(g_lbl_update, "Copied local endpoint URL to clipboard.");
        return 0;
      }
      if (LOWORD(wParam) == ID_BTN_OPEN_DATA) {
        ShellExecuteA(hwnd, "open", g_data_dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        return 0;
      }
      if (LOWORD(wParam) == ID_BTN_CHECK_UPDATE) {
        char tag[64] = "latest";
        if (g_tag_edit) {
          GetWindowTextA(g_tag_edit, tag, static_cast<int>(sizeof(tag)));
        }
        if (g_lbl_update) SetWindowTextA(g_lbl_update, "Checking GitHub releases...");
        char err[256] = {0};
        if (nbase_updater_check_tag(NBASE_UPDATE_DEFAULT_REPO, tag[0] ? tag : "latest", &g_pending_update, err, sizeof(err))) {
          g_has_update_info = (g_pending_update.asset_name[0] != '\0');
          if (g_install_btn) EnableWindow(g_install_btn, g_has_update_info ? TRUE : FALSE);
          char text[384];
          if (g_pending_update.update_available) {
            snprintf(text, sizeof(text), "Update available: v%s -> v%s (%s)",
                     g_pending_update.current, g_pending_update.latest, g_pending_update.asset_name);
          } else {
            snprintf(text, sizeof(text), "Current: v%s | Release: v%s (%s)",
                     g_pending_update.current, g_pending_update.latest, g_pending_update.asset_name);
          }
          if (g_lbl_update) SetWindowTextA(g_lbl_update, text);
        } else {
          g_has_update_info = false;
          if (g_install_btn) EnableWindow(g_install_btn, FALSE);
          if (g_lbl_update) SetWindowTextA(g_lbl_update, err[0] ? err : "Failed to check updates.");
        }
        return 0;
      }
      if (LOWORD(wParam) == ID_BTN_INSTALL_UPDATE && g_has_update_info) {
        char confirm[256];
        snprintf(confirm, sizeof(confirm), "Download, verify SHA-256 and install nbase v%s?\nStudio will close while the installer runs.", g_pending_update.latest);
        if (MessageBoxA(hwnd, confirm, "nbase Studio - Install Release", MB_YESNO | MB_ICONQUESTION) == IDYES) {
          char err[256] = {0};
          if (nbase_updater_install(&g_pending_update, err, sizeof(err))) {
            DestroyWindow(hwnd);
          } else {
            MessageBoxA(hwnd, err[0] ? err : "Failed to install update.", "nbase Studio - Update Error", MB_OK | MB_ICONERROR);
          }
        }
        return 0;
      }
      if (LOWORD(wParam) == ID_BTN_QUIT) {
        DestroyWindow(hwnd);
        return 0;
      }
      break;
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
    if (strcmp(__argv[i], "--port") == 0) {
      port = static_cast<uint16_t>(strtoul(__argv[++i], nullptr, 10));
    } else if (strcmp(__argv[i], "--dim") == 0) {
      dim = static_cast<uint32_t>(strtoul(__argv[++i], nullptr, 10));
    } else if (strcmp(__argv[i], "--data-dir") == 0) {
      g_data_dir = __argv[++i];
    }
  }
  if (appdata) {
    CreateDirectoryA((std::string(appdata) + "\\nbase").c_str(), nullptr);
  }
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
  hcfg.studio_dir = nullptr; /* Use embedded Studio compiled directly into C binary */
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

  g_font_ui = CreateFontA(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                          OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                          DEFAULT_PITCH | FF_SWISS, "Segoe UI");
  g_font_title = CreateFontA(-18, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                             OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                             DEFAULT_PITCH | FF_SWISS, "Segoe UI");

  WNDCLASSEXA wc;
  memset(&wc, 0, sizeof(wc));
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = studio_wnd_proc;
  wc.hInstance = hInst;
  wc.hIcon = LoadIconA(hInst, MAKEINTRESOURCEA(1));
  wc.hCursor = LoadCursorA(nullptr, IDC_ARROW);
  wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
  wc.lpszClassName = "NBaseStudioWnd";
  RegisterClassExA(&wc);

  const int w = 520, h = 345;
  int sx = (GetSystemMetrics(SM_CXSCREEN) - w) / 2;
  int sy = (GetSystemMetrics(SM_CYSCREEN) - h) / 2;

  char title[128];
  snprintf(title, sizeof(title), "nbase Studio v%s", nbase_version());
  HWND hwnd = CreateWindowExA(
      0, "NBaseStudioWnd", title,
      WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
      sx, sy, w, h,
      nullptr, nullptr, hInst, nullptr);

  HWND h_title = CreateWindowExA(0, "STATIC", "nbase Studio (Native C++17)", WS_CHILD | WS_VISIBLE, 22, 16, 460, 26, hwnd, nullptr, hInst, nullptr);
  apply_font(h_title, g_font_title);

  g_lbl_stats = CreateWindowExA(WS_EX_CLIENTEDGE, "STATIC", "", WS_CHILD | WS_VISIBLE | SS_LEFT, 22, 50, 460, 96, hwnd, nullptr, hInst, nullptr);
  apply_font(g_lbl_stats, g_font_ui);

  HWND h_tag_lbl = CreateWindowExA(0, "STATIC", "Release tag:", WS_CHILD | WS_VISIBLE, 22, 164, 78, 22, hwnd, nullptr, hInst, nullptr);
  apply_font(h_tag_lbl, g_font_ui);

  g_tag_edit = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", "latest", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 102, 160, 146, 26, hwnd, reinterpret_cast<HMENU>(static_cast<intptr_t>(ID_EDIT_TAG)), hInst, nullptr);
  apply_font(g_tag_edit, g_font_ui);

  HWND b_chk = CreateWindowExA(0, "BUTTON", "Check Update", WS_CHILD | WS_VISIBLE, 258, 159, 108, 28, hwnd, reinterpret_cast<HMENU>(static_cast<intptr_t>(ID_BTN_CHECK_UPDATE)), hInst, nullptr);
  apply_font(b_chk, g_font_ui);

  g_install_btn = CreateWindowExA(0, "BUTTON", "Install Update", WS_CHILD | WS_VISIBLE | WS_DISABLED, 374, 159, 108, 28, hwnd, reinterpret_cast<HMENU>(static_cast<intptr_t>(ID_BTN_INSTALL_UPDATE)), hInst, nullptr);
  apply_font(g_install_btn, g_font_ui);

  g_lbl_update = CreateWindowExA(0, "STATIC", "GitHub release status: not checked yet", WS_CHILD | WS_VISIBLE, 22, 196, 460, 22, hwnd, nullptr, hInst, nullptr);
  apply_font(g_lbl_update, g_font_ui);

  HWND b_open = CreateWindowExA(0, "BUTTON", "Open Web Studio", WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON, 22, 230, 142, 34, hwnd, reinterpret_cast<HMENU>(static_cast<intptr_t>(ID_BTN_OPEN)), hInst, nullptr);
  HWND b_ref = CreateWindowExA(0, "BUTTON", "Refresh", WS_CHILD | WS_VISIBLE, 172, 230, 76, 34, hwnd, reinterpret_cast<HMENU>(static_cast<intptr_t>(ID_BTN_REFRESH)), hInst, nullptr);
  HWND b_copy = CreateWindowExA(0, "BUTTON", "Copy URL", WS_CHILD | WS_VISIBLE, 256, 230, 82, 34, hwnd, reinterpret_cast<HMENU>(static_cast<intptr_t>(ID_BTN_COPY_URL)), hInst, nullptr);
  HWND b_data = CreateWindowExA(0, "BUTTON", "Data Dir", WS_CHILD | WS_VISIBLE, 346, 230, 70, 34, hwnd, reinterpret_cast<HMENU>(static_cast<intptr_t>(ID_BTN_OPEN_DATA)), hInst, nullptr);
  HWND b_quit = CreateWindowExA(0, "BUTTON", "Quit", WS_CHILD | WS_VISIBLE, 424, 230, 58, 34, hwnd, reinterpret_cast<HMENU>(static_cast<intptr_t>(ID_BTN_QUIT)), hInst, nullptr);
  apply_font(b_open, g_font_ui);
  apply_font(b_ref, g_font_ui);
  apply_font(b_copy, g_font_ui);
  apply_font(b_data, g_font_ui);
  apply_font(b_quit, g_font_ui);

  win_refresh_stats();
  SetTimer(hwnd, ID_TIMER_STATS, 3000, nullptr);

  ShowWindow(hwnd, nCmdShow);
  UpdateWindow(hwnd);

  ShellExecuteA(hwnd, "open", g_url, nullptr, nullptr, SW_SHOWNORMAL);

  MSG msg;
  while (GetMessageA(&msg, nullptr, 0, 0) > 0) {
    TranslateMessage(&msg);
    DispatchMessageA(&msg);
  }

  if (g_font_ui) DeleteObject(g_font_ui);
  if (g_font_title) DeleteObject(g_font_title);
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
  gtk_entry_set_placeholder_text(GTK_ENTRY(app.entry_tag), "latest or v1.27.0");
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
