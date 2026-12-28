#ifndef NBASE_LINUX_STUDIO_MAIN_HPP
#define NBASE_LINUX_STUDIO_MAIN_HPP

#ifndef _WIN32

#include <sys/stat.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>

#include "../studio_cli.hpp"
#include "components/ui.hpp"
#include "lib/engine.hpp"
#include "state.hpp"
#include "tabs/collections_tab.hpp"
#include "tabs/config_tab.hpp"
#include "tabs/overview_tab.hpp"
#include "tabs/search_tab.hpp"
#include "tabs/vectors_tab.hpp"

namespace linux_studio {

static State g_state;
static std::atomic<int> g_stage_id{0};
static char g_stage_buf[128] = "1/4 Loading snapshot files...";

inline void on_startup_stage(const char *stage, void *ctx) {
  (void)ctx;
  if (!stage) return;
  std::snprintf(g_stage_buf, sizeof(g_stage_buf), "%s", stage);
  g_stage_id.fetch_add(1);
}

inline std::string theme_conf_path() {
  const char *home = std::getenv("HOME");
  return home ? (std::string(home) + "/.config/nbase/studio.conf") : "";
}

inline bool load_dark_mode_pref() {
  std::string p = theme_conf_path();
  if (p.empty()) return false;
  FILE *fp = std::fopen(p.c_str(), "r");
  if (!fp) return false;
  char line[64] = {0};
  bool dark = false;
  while (std::fgets(line, sizeof(line), fp)) {
    if (std::strncmp(line, "dark_mode=1", 11) == 0) dark = true;
    else if (std::strncmp(line, "dark_mode=0", 11) == 0) dark = false;
  }
  std::fclose(fp);
  return dark;
}

inline void save_dark_mode_pref(bool dark) {
  const char *home = std::getenv("HOME");
  if (!home) return;
  mkdir((std::string(home) + "/.config").c_str(), 0755);
  mkdir((std::string(home) + "/.config/nbase").c_str(), 0755);
  FILE *fp = std::fopen(theme_conf_path().c_str(), "w");
  if (!fp) return;
  std::fprintf(fp, "dark_mode=%d\n", dark ? 1 : 0);
  std::fclose(fp);
}

inline double file_size_mb(const std::string &path) {
  struct stat sb;
  if (stat(path.c_str(), &sb) != 0) return 0.0;
  return static_cast<double>(sb.st_size) / (1024.0 * 1024.0);
}

inline void switch_tab(int tab) {
  static const char *NAMES[5] = {"overview", "collections", "vectors", "search", "config"};
  static const char *TITLES[5] = {
      "Engine Overview & Administration",
      "Multi-Collection Management",
      "Vector Records Browser",
      "BM25 Full-Text Search",
      "Configuration & Token"
  };
  static const char *SUBS[5] = {
      "Live stats, WAL persistence, HNSW rebuild, and SHA-256 verified GitHub Release updates.",
      "Inspect existing collections or create a new directory under your local data path.",
      "Paginate IDs, inspect vector values, UTF-8 text, and metadata, or delete records.",
      "Run instant BM25 full-text queries directly against the embedded nbase engine.",
      "Manage Bearer API token, local HTTP endpoint, and storage directory."
  };
  if (tab < 0 || tab >= 5) return;
  g_state.active_tab = tab;
  gtk_stack_set_visible_child_name(GTK_STACK(g_state.stack), NAMES[tab]);
  gtk_label_set_text(GTK_LABEL(g_state.lbl_page_title), TITLES[tab]);
  gtk_label_set_text(GTK_LABEL(g_state.lbl_page_sub), SUBS[tab]);

  for (int i = 0; i < 5; i++) {
    GtkStyleContext *ctx = gtk_widget_get_style_context(g_state.tab_btns[i]);
    gtk_style_context_remove_class(ctx, "nb-tab");
    gtk_style_context_remove_class(ctx, "nb-tab-active");
    gtk_style_context_add_class(ctx, i == tab ? "nb-tab-active" : "nb-tab");
  }

  if (tab == 0) {
    tabs::overview::refresh(g_state);
    g_state.set_status("Viewing Engine Overview & GitHub Release Updates.");
  } else if (tab == 1) {
    tabs::collections::refresh(g_state);
    g_state.set_status("Viewing Collections stored under data directory.");
  } else if (tab == 2) {
    tabs::vectors::refresh_list(g_state);
  } else if (tab == 3) {
    g_state.set_status("Run live BM25 full-text search against the default collection.");
  } else {
    g_state.set_status("Editing Token, Endpoint & local Storage configuration.");
  }
}

inline void on_tab_clicked(GtkWidget *, gpointer data) {
  switch_tab(GPOINTER_TO_INT(data));
}

inline void on_open_web(GtkWidget *, gpointer) {
  ui::open_url(g_state.url);
  g_state.set_status("Opened Web Studio in default browser.");
}

inline void on_toggle_theme(GtkWidget *, gpointer) {
  g_state.dark_mode = !g_state.dark_mode;
  GtkStyleContext *ctx = gtk_widget_get_style_context(g_state.window);
  if (g_state.dark_mode) {
    gtk_style_context_add_class(ctx, "nb-dark");
    gtk_button_set_label(GTK_BUTTON(g_state.btn_theme), "Light");
    g_state.set_status("Switched to Dark theme.");
  } else {
    gtk_style_context_remove_class(ctx, "nb-dark");
    gtk_button_set_label(GTK_BUTTON(g_state.btn_theme), "Dark");
    g_state.set_status("Switched to Light theme.");
  }
  save_dark_mode_pref(g_state.dark_mode);
}

inline gboolean on_stats_timer(gpointer) {
  if (g_state.active_tab == 0) {
    tabs::overview::refresh(g_state);
  }
  return G_SOURCE_CONTINUE;
}

inline int run(int argc, char **argv) {
  const char *home = std::getenv("HOME");
  const std::string default_dir = home ? (std::string(home) + "/.local/share/nbase") : "./nbase-data";
  nbase_studio_cli::StudioCliOptions cli_opts;
  std::string cli_err;
  if (!nbase_studio_cli::parse_studio_args(argc, argv, default_dir, cli_opts, cli_err)) {
    std::fprintf(stderr, "nbase-studio: %s\n", cli_err.c_str());
    return 1;
  }
  if (cli_opts.show_help) {
    nbase_studio_cli::print_usage(argc > 0 ? argv[0] : "nbase-studio");
    return 0;
  }
  if (cli_opts.show_version) {
    nbase_studio_cli::print_version();
    return 0;
  }
  if (cli_opts.dump_status) {
    return nbase_studio_cli::dump_status(cli_opts);
  }
  const uint16_t port = cli_opts.port;
  const uint32_t dim = cli_opts.dim;
  g_state.data_dir = cli_opts.data_dir;
  if (home) {
    mkdir((std::string(home) + "/.local").c_str(), 0755);
    mkdir((std::string(home) + "/.local/share").c_str(), 0755);
  }
  mkdir(g_state.data_dir.c_str(), 0755);

  gtk_init(&argc, &argv);
  g_state.dark_mode = load_dark_mode_pref();
  ui::apply_theme_css();

  /* Show instant GTK3 Splash / Loading screen while opening WAL database asynchronously */
  GtkWidget *splash = gtk_window_new(GTK_WINDOW_TOPLEVEL);
  gtk_window_set_title(GTK_WINDOW(splash), "nbase Studio");
  gtk_window_set_decorated(GTK_WINDOW(splash), FALSE);
  gtk_window_set_position(GTK_WINDOW(splash), GTK_WIN_POS_CENTER);
  gtk_window_set_default_size(GTK_WINDOW(splash), 480, 170);
  if (g_state.dark_mode) ui::add_class(splash, "nb-dark");
  GtkWidget *sroot = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
  GtkWidget *sstripe = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
  GtkWidget *ss1 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
  GtkWidget *ss2 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
  ui::add_class(ss1, "nb-stripe-navy");
  ui::add_class(ss2, "nb-stripe-red");
  gtk_widget_set_size_request(ss2, 120, 4);
  gtk_box_pack_start(GTK_BOX(sstripe), ss1, TRUE, TRUE, 0);
  gtk_box_pack_end(GTK_BOX(sstripe), ss2, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(sroot), sstripe, FALSE, FALSE, 0);
  GtkWidget *sbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
  gtk_widget_set_margin_start(sbox, 28);
  gtk_widget_set_margin_end(sbox, 28);
  gtk_widget_set_margin_top(sbox, 18);
  gtk_widget_set_margin_bottom(sbox, 18);
  GtkWidget *stitle = gtk_label_new("nbase Studio");
  ui::add_class(stitle, "nb-title");
  char ssub_buf[128];
  std::snprintf(ssub_buf, sizeof(ssub_buf), "v%s  |  " NBASE_COMPANY_NAME "  |  Pure C11 Vector & BM25 Engine", nbase_version());
  GtkWidget *ssub = gtk_label_new(ssub_buf);
  ui::add_class(ssub, "nb-sub");
  char fbuf[256];
  std::snprintf(fbuf, sizeof(fbuf),
                "nbv %.1fMB | nbi %.1fMB | nbm %.1fMB | bm25 %.1fMB | wal %.1fMB",
                file_size_mb(g_state.data_dir + "/vectors.nbv"),
                file_size_mb(g_state.data_dir + "/hnsw.nbi"),
                file_size_mb(g_state.data_dir + "/meta.nbm"),
                file_size_mb(g_state.data_dir + "/bm25.nbbm"),
                file_size_mb(g_state.data_dir + "/wal.nbw"));
  GtkWidget *sfiles = gtk_label_new(fbuf);
  ui::add_class(sfiles, "nb-mono");
  GtkWidget *srow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
  gtk_widget_set_halign(srow, GTK_ALIGN_CENTER);
  GtkWidget *spinner = gtk_spinner_new();
  gtk_spinner_start(GTK_SPINNER(spinner));
  GtkWidget *smsg = gtk_label_new("1/4 Loading snapshot files...");
  gtk_box_pack_start(GTK_BOX(srow), spinner, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(srow), smsg, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(sbox), stitle, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(sbox), ssub, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(sbox), srow, FALSE, FALSE, 4);
  gtk_box_pack_start(GTK_BOX(sbox), sfiles, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(sroot), sbox, TRUE, TRUE, 0);
  gtk_container_add(GTK_CONTAINER(splash), sroot);
  gtk_widget_show_all(splash);
  while (gtk_events_pending()) gtk_main_iteration();

  std::atomic<bool> load_done{false};
  std::atomic<bool> needs_hnsw_rebuild{false};
  std::atomic<int> load_err{0};
  std::atomic<int> load_status{static_cast<int>(NBASE_OK)};
  std::string data_dir_copy = g_state.data_dir;
  nbase_db_t *loaded_db = nullptr;
  nbase_set_startup_stage_cb(on_startup_stage, nullptr);
  std::thread loader([&, data_dir_copy, dim]() {
    std::string vec_path = data_dir_copy + "/vectors.nbv";
    FILE *fp = std::fopen(vec_path.c_str(), "rb");
    if (fp) {
      std::fclose(fp);
      bool need_rb = false;
      nbase_status_t st = nbase_open_wal_fast(data_dir_copy.c_str(), &loaded_db, &need_rb);
      if (need_rb) needs_hnsw_rebuild.store(true);
      load_status.store(static_cast<int>(st));
      if (st != NBASE_OK) load_err.store(1);
    } else {
      nbase_config_t cfg = nbase_config_default(dim);
      nbase_status_t st = nbase_create(&cfg, &loaded_db);
      if (st == NBASE_OK) st = nbase_wal_enable(loaded_db, data_dir_copy.c_str());
      load_status.store(static_cast<int>(st));
      if (st != NBASE_OK) load_err.store(2);
    }
    load_done.store(true);
  });

  gint64 t_start = g_get_monotonic_time();
  gint64 last_upd = 0;
  while (!load_done.load()) {
    while (gtk_events_pending()) gtk_main_iteration();
    gint64 now = g_get_monotonic_time();
    if (now - last_upd >= 150000) {
      last_upd = now;
      char pmsg[192];
      std::snprintf(pmsg, sizeof(pmsg), "%s (%.1fs)",
                    g_stage_buf,
                    static_cast<double>(now - t_start) / 1000000.0);
      gtk_label_set_text(GTK_LABEL(smsg), pmsg);
    }
    usleep(16000);
  }
  loader.join();
  nbase_set_startup_stage_cb(nullptr, nullptr);

  if (load_err.load() != 0 || !loaded_db) {
    gtk_widget_destroy(splash);
    nbase_status_t st = static_cast<nbase_status_t>(load_status.load());
    char err_msg[640];
    std::snprintf(err_msg, sizeof(err_msg),
                  "Startup phase: %s\nData dir: %s\nError code: %d (%s)",
                  load_err.load() == 1 ? "Open existing WAL database" : "Create new WAL database",
                  g_state.data_dir.c_str(),
                  static_cast<int>(st),
                  nbase_strerror(st));
    std::fprintf(stderr, "nbase-studio: %s\n", err_msg);
    GtkWidget *dlg = gtk_message_dialog_new(nullptr, GTK_DIALOG_MODAL, GTK_MESSAGE_ERROR,
                                            GTK_BUTTONS_OK, "%s", err_msg);
    gtk_dialog_run(GTK_DIALOG(dlg));
    gtk_widget_destroy(dlg);
    return 1;
  }
  g_state.db = loaded_db;

  nbase_http_config_t hcfg = nbase_http_config_default();
  hcfg.bind_host = "127.0.0.1";
  hcfg.port = port;
  hcfg.save_dir = g_state.data_dir.c_str();
  if (nbase_http_server_start(g_state.db, &hcfg, &g_state.srv) != NBASE_OK) {
    hcfg.port = 0U;
    if (nbase_http_server_start(g_state.db, &hcfg, &g_state.srv) != NBASE_OK) {
      gtk_widget_destroy(splash);
      nbase_close(g_state.db);
      std::fprintf(stderr, "nbase-studio: failed to start embedded HTTP server\n");
      return 1;
    }
  }
  g_state.port = nbase_http_server_port(g_state.srv);
  char ubuf[64];
  std::snprintf(ubuf, sizeof(ubuf), "http://127.0.0.1:%u", static_cast<unsigned int>(g_state.port));
  g_state.url = ubuf;
  gtk_widget_destroy(splash);

  char title[128];
  std::snprintf(title, sizeof(title), "nbase Studio v%s - " NBASE_COMPANY_NAME, nbase_version());
  g_state.window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
  gtk_window_set_title(GTK_WINDOW(g_state.window), title);
  gtk_window_set_default_size(GTK_WINDOW(g_state.window), 920, 640);
  if (g_state.dark_mode) ui::add_class(g_state.window, "nb-dark");
  {
    const char *home = std::getenv("HOME");
    std::string local_icon = home ? (std::string(home) + "/.local/share/icons/hicolor/256x256/apps/nbase-studio.png") : "";
    const char *candidates[] = {
        local_icon.c_str(),
        "assets/nbase-256.png",
        "/usr/share/icons/hicolor/256x256/apps/nbase.png",
        "/usr/local/share/icons/hicolor/256x256/apps/nbase.png",
        nullptr};
    for (int i = 0; candidates[i]; i++) {
      if (candidates[i][0] != '\0' && access(candidates[i], R_OK) == 0) {
        gtk_window_set_icon_from_file(GTK_WINDOW(g_state.window), candidates[i], nullptr);
        break;
      }
    }
  }
  g_signal_connect(g_state.window, "destroy", G_CALLBACK(gtk_main_quit), nullptr);

  GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
  gtk_container_add(GTK_CONTAINER(g_state.window), root);

  /* Top corporate stripe (75% navy / 25% red) */
  GtkWidget *stripe = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
  GtkWidget *s1 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
  GtkWidget *s2 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
  ui::add_class(s1, "nb-stripe-navy");
  ui::add_class(s2, "nb-stripe-red");
  gtk_box_pack_start(GTK_BOX(stripe), s1, TRUE, TRUE, 0);
  gtk_widget_set_size_request(s2, 200, 4);
  gtk_box_pack_end(GTK_BOX(stripe), s2, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(root), stripe, FALSE, FALSE, 0);

  /* Header */
  GtkWidget *hdr = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
  ui::add_class(hdr, "nb-header");
  GtkWidget *brand = gtk_box_new(GTK_ORIENTATION_VERTICAL, 1);
  GtkWidget *lbl_t = gtk_label_new("nbase Studio");
  gtk_widget_set_halign(lbl_t, GTK_ALIGN_START);
  ui::add_class(lbl_t, "nb-title");
  char sub[128];
  std::snprintf(sub, sizeof(sub), "v%s  |  %s  |  127.0.0.1:%u",
                nbase_version(), nbase_simd_backend(), static_cast<unsigned int>(g_state.port));
  GtkWidget *lbl_sub = gtk_label_new(sub);
  gtk_widget_set_halign(lbl_sub, GTK_ALIGN_START);
  ui::add_class(lbl_sub, "nb-sub");
  gtk_box_pack_start(GTK_BOX(brand), lbl_t, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(brand), lbl_sub, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(hdr), brand, TRUE, TRUE, 0);

  GtkWidget *btn_web = ui::make_button("Open Web UI", true);
  g_signal_connect(btn_web, "clicked", G_CALLBACK(on_open_web), nullptr);
  g_state.btn_theme = ui::make_button(g_state.dark_mode ? "Light" : "Dark");
  g_signal_connect(g_state.btn_theme, "clicked", G_CALLBACK(on_toggle_theme), nullptr);
  GtkWidget *badge = gtk_label_new("SERVICE RUNNING");
  ui::add_class(badge, "nb-badge");
  gtk_box_pack_end(GTK_BOX(hdr), badge, FALSE, FALSE, 0);
  gtk_box_pack_end(GTK_BOX(hdr), g_state.btn_theme, FALSE, FALSE, 0);
  gtk_box_pack_end(GTK_BOX(hdr), btn_web, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(root), hdr, FALSE, FALSE, 0);

  /* Tab bar */
  GtkWidget *tabbar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
  ui::add_class(tabbar, "nb-tabbar");
  const char *labels[5] = {"Overview", "Collections", "Vectors", "Search", "Configuration"};
  for (int i = 0; i < 5; i++) {
    g_state.tab_btns[i] = gtk_button_new_with_label(labels[i]);
    ui::add_class(g_state.tab_btns[i], "nb-tab");
    g_signal_connect(g_state.tab_btns[i], "clicked", G_CALLBACK(on_tab_clicked), GINT_TO_POINTER(i));
    gtk_box_pack_start(GTK_BOX(tabbar), g_state.tab_btns[i], FALSE, FALSE, 0);
  }
  gtk_box_pack_start(GTK_BOX(root), tabbar, FALSE, FALSE, 0);

  /* Main content area */
  GtkWidget *main_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
  gtk_widget_set_margin_start(main_box, 20);
  gtk_widget_set_margin_end(main_box, 20);
  gtk_widget_set_margin_top(main_box, 14);
  gtk_widget_set_margin_bottom(main_box, 14);
  gtk_box_pack_start(GTK_BOX(root), main_box, TRUE, TRUE, 0);

  g_state.lbl_page_title = gtk_label_new("");
  gtk_widget_set_halign(g_state.lbl_page_title, GTK_ALIGN_START);
  ui::add_class(g_state.lbl_page_title, "nb-page-title");
  g_state.lbl_page_sub = gtk_label_new("");
  gtk_widget_set_halign(g_state.lbl_page_sub, GTK_ALIGN_START);
  ui::add_class(g_state.lbl_page_sub, "nb-page-sub");
  gtk_box_pack_start(GTK_BOX(main_box), g_state.lbl_page_title, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(main_box), g_state.lbl_page_sub, FALSE, FALSE, 0);

  g_state.stack = gtk_stack_new();
  gtk_stack_add_named(GTK_STACK(g_state.stack), tabs::overview::build(g_state), "overview");
  gtk_stack_add_named(GTK_STACK(g_state.stack), tabs::collections::build(g_state), "collections");
  gtk_stack_add_named(GTK_STACK(g_state.stack), tabs::vectors::build(g_state), "vectors");
  gtk_stack_add_named(GTK_STACK(g_state.stack), tabs::search::build(g_state), "search");
  gtk_stack_add_named(GTK_STACK(g_state.stack), tabs::config::build(g_state), "config");
  gtk_box_pack_start(GTK_BOX(main_box), g_state.stack, TRUE, TRUE, 0);

  /* Footer status bar */
  GtkWidget *ftr = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
  ui::add_class(ftr, "nb-footer");
  g_state.lbl_status = gtk_label_new("Ready.");
  gtk_widget_set_halign(g_state.lbl_status, GTK_ALIGN_START);
  GtkWidget *ftr_dev = gtk_label_new(NBASE_COMPANY_NAME "  |  " NBASE_LICENSE_NAME);
  gtk_widget_set_halign(ftr_dev, GTK_ALIGN_END);
  gtk_box_pack_start(GTK_BOX(ftr), g_state.lbl_status, TRUE, TRUE, 0);
  gtk_box_pack_end(GTK_BOX(ftr), ftr_dev, FALSE, FALSE, 0);
  gtk_box_pack_end(GTK_BOX(root), ftr, FALSE, FALSE, 0);

  engine::load_env_file(g_state);
  if (!g_state.api_token.empty() && g_state.cfg_token_entry) {
    gtk_entry_set_text(GTK_ENTRY(g_state.cfg_token_entry), g_state.api_token.c_str());
  }
  g_state.emb_models = studio_emb::load_models(g_state.data_dir);
  tabs::config::refresh_emb_combos(g_state);

  switch_tab(0);
  guint timer_id = g_timeout_add(3000, on_stats_timer, nullptr);
  gtk_widget_show_all(g_state.window);

  /* Optional background HNSW rebuild + WAL checkpoint after UI is live */
  std::thread bg_maint;
  std::atomic<bool> bg_stop{false};
  if (needs_hnsw_rebuild.load()) {
    g_state.set_status("Background: rebuilding HNSW index & checkpointing WAL...");
    bg_maint = std::thread([&bg_stop]() {
      if (bg_stop.load() || !g_state.db) return;
      (void)nbase_rebuild_hnsw_mt(g_state.db, 0);
      if (bg_stop.load() || !g_state.db) return;
      (void)nbase_wal_checkpoint(g_state.db);
      g_idle_add([](gpointer) -> gboolean {
        g_state.set_status("Background HNSW rebuild & WAL checkpoint complete.");
        if (g_state.active_tab == 0) tabs::overview::refresh(g_state);
        return G_SOURCE_REMOVE;
      }, nullptr);
    });
  }

  gtk_main();

  bg_stop.store(true);
  if (bg_maint.joinable()) bg_maint.join();
  g_source_remove(timer_id);
  nbase_http_server_stop(g_state.srv);
  (void)nbase_wal_checkpoint(g_state.db);
  nbase_close(g_state.db);
  return 0;
}

}  // namespace linux_studio

#endif  // !_WIN32
#endif  // NBASE_LINUX_STUDIO_MAIN_HPP
