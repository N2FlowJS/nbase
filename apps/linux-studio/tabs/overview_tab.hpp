#ifndef NBASE_LINUX_STUDIO_OVERVIEW_TAB_HPP
#define NBASE_LINUX_STUDIO_OVERVIEW_TAB_HPP

#ifndef _WIN32

#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>

#include "components/ui.hpp"
#include "lib/engine.hpp"
#include "state.hpp"

namespace linux_studio::tabs::overview {

inline void fmt_micros(char *out, size_t len, uint64_t us) {
  if (us >= 1000ULL) {
    std::snprintf(out, len, "%.2f ms", static_cast<double>(us) / 1000.0);
  } else {
    std::snprintf(out, len, "%llu us", static_cast<unsigned long long>(us));
  }
}

inline void refresh(State &s) {
  if (!s.db || !s.ov_stat_val[0]) return;
  nbase_stats_t st;
  std::memset(&st, 0, sizeof(st));
  if (nbase_stats(s.db, &st) != NBASE_OK) return;

  char vbuf[128], sbuf[160];
  std::snprintf(vbuf, sizeof(vbuf), "%llu", static_cast<unsigned long long>(st.active_vectors));
  std::snprintf(sbuf, sizeof(sbuf), "Slots: %llu · Tombstones: %llu",
                static_cast<unsigned long long>(st.total_slots),
                static_cast<unsigned long long>(st.tombstones));
  gtk_label_set_text(GTK_LABEL(s.ov_stat_val[0]), vbuf);
  gtk_label_set_text(GTK_LABEL(s.ov_stat_sub[0]), sbuf);

  std::snprintf(vbuf, sizeof(vbuf), "%u", st.dim);
  std::snprintf(sbuf, sizeof(sbuf), "Metric: %s", engine::metric_str(st.metric));
  gtk_label_set_text(GTK_LABEL(s.ov_stat_val[1]), vbuf);
  gtk_label_set_text(GTK_LABEL(s.ov_stat_sub[1]), sbuf);

  std::snprintf(vbuf, sizeof(vbuf), "%.2f MiB", static_cast<double>(st.memory_bytes) / (1024.0 * 1024.0));
  gtk_label_set_text(GTK_LABEL(s.ov_stat_val[2]), vbuf);
  gtk_label_set_text(GTK_LABEL(s.ov_stat_sub[2]), st.mmap_backed ? "mmap-backed" : "in-memory");

  std::snprintf(vbuf, sizeof(vbuf), "%llu", static_cast<unsigned long long>(st.text_docs));
  if (st.hnsw_enabled) {
    if (st.hnsw_max_level < 0) {
      std::snprintf(sbuf, sizeof(sbuf), "HNSW: empty (%llu nodes)",
                    static_cast<unsigned long long>(st.hnsw_active_nodes));
    } else {
      std::snprintf(sbuf, sizeof(sbuf), "HNSW: L%d (%llu nodes)",
                    st.hnsw_max_level, static_cast<unsigned long long>(st.hnsw_active_nodes));
    }
  } else {
    std::snprintf(sbuf, sizeof(sbuf), "HNSW: off");
  }
  gtk_label_set_text(GTK_LABEL(s.ov_stat_val[3]), vbuf);
  gtk_label_set_text(GTK_LABEL(s.ov_stat_sub[3]), sbuf);

  const auto kv = nbase_studio_cli::format_overview_kv(st);
  gtk_label_set_text(GTK_LABEL(s.ov_lat_val[0]), kv.hnsw_nodes.c_str());
  gtk_label_set_text(GTK_LABEL(s.ov_lat_val[1]), kv.hnsw_deleted.c_str());
  gtk_label_set_text(GTK_LABEL(s.ov_lat_val[2]), kv.cache_capacity.c_str());

  double hit_pct = 0.0;
  double slot_pct = 0.0;
  nbase_studio_cli::compute_overview_rates(st, hit_pct, slot_pct);
  ui::set_progress_bar(s.ov_cache_bar, s.ov_cache_val_lbl, hit_pct);
  std::snprintf(sbuf, sizeof(sbuf), "%llu hits / %llu misses",
                static_cast<unsigned long long>(st.cache_hits),
                static_cast<unsigned long long>(st.cache_misses));
  gtk_label_set_text(GTK_LABEL(s.ov_cache_lbl), sbuf);

  ui::set_progress_bar(s.ov_slot_bar, s.ov_slot_val_lbl, slot_pct);
  std::snprintf(sbuf, sizeof(sbuf), "%llu / %llu active slots",
                static_cast<unsigned long long>(st.active_vectors),
                static_cast<unsigned long long>(st.total_slots));
  gtk_label_set_text(GTK_LABEL(s.ov_slot_lbl), sbuf);

  const uint64_t twal = nbase_studio_cli::inspect_data_dir(s.data_dir).table_wal_bytes;
  const auto hd = nbase_studio_cli::summarize_header_health_status(true, &st, twal);
  s.set_header_health(hd.label.c_str(), hd.tone);
  s.set_active_collection_avatar();
  s.overview_loaded = true;
  if (s.ov_skeleton_slot) {
    gtk_widget_hide(s.ov_skeleton_slot);
  }
  if (s.ov_alert_slot) {
    const auto alert = nbase_studio_cli::format_overview_alert(st, twal);
    ui::set_alert(s.ov_alert_slot, alert.title.c_str(), alert.description.c_str(), alert.tone.c_str());
  }
  if (s.ov_timeline_slot) {
    const auto tl = nbase_studio_cli::build_studio_timeline(
        s.srv != nullptr,
        s.active_collection,
        static_cast<size_t>(st.active_vectors),
        s.upd_stage);
    ui::set_timeline(s.ov_timeline_slot, tl);
  }
}

inline void on_save(GtkWidget *, gpointer data) {
  auto *s = static_cast<State *>(data);
  if (!s->db) { s->set_status("Database handle is not initialized.", "err"); return; }
  nbase_status_t st = nbase_save(s->db, s->data_dir.c_str());
  s->set_status(st == NBASE_OK ? "Snapshot saved to disk." : nbase_strerror(st),
                nbase_studio_cli::status_tone_from_code(st));
  refresh(*s);
}

inline void on_checkpoint(GtkWidget *, gpointer data) {
  auto *s = static_cast<State *>(data);
  if (!s->db) { s->set_status("Database handle is not initialized.", "err"); return; }
  nbase_status_t st = nbase_wal_checkpoint(s->db);
  s->set_status(st == NBASE_OK ? "WAL checkpoint completed." : nbase_strerror(st),
                nbase_studio_cli::status_tone_from_code(st));
  refresh(*s);
}

inline void on_compact(GtkWidget *, gpointer data) {
  auto *s = static_cast<State *>(data);
  if (!s->db) { s->set_status("Database handle is not initialized.", "err"); return; }
  nbase_status_t st = nbase_compact(s->db);
  s->set_status(st == NBASE_OK ? "Storage compaction completed." : nbase_strerror(st),
                nbase_studio_cli::status_tone_from_code(st));
  refresh(*s);
}

inline void on_rebuild(GtkWidget *, gpointer data) {
  auto *s = static_cast<State *>(data);
  if (!s->db) { s->set_status("Database handle is not initialized.", "err"); return; }
  nbase_status_t st = nbase_rebuild_hnsw(s->db);
  s->set_status(st == NBASE_OK ? "HNSW index rebuilt." : nbase_strerror(st),
                nbase_studio_cli::status_tone_from_code(st));
  refresh(*s);
}

inline void on_clear_cache(GtkWidget *, gpointer data) {
  auto *s = static_cast<State *>(data);
  if (!s->db) { s->set_status("Database handle is not initialized.", "err"); return; }
  nbase_status_t st = nbase_cache_clear(s->db);
  s->set_status(st == NBASE_OK ? "Query cache cleared." : nbase_strerror(st),
                nbase_studio_cli::status_tone_from_code(st));
  refresh(*s);
}

inline void on_check_update(GtkWidget *btn, gpointer data) {
  static std::atomic<bool> busy{false};
  if (busy.exchange(true)) return;
  auto *s = static_cast<State *>(data);
  const char *tag_raw = s->ov_tag_entry ? gtk_entry_get_text(GTK_ENTRY(s->ov_tag_entry)) : "latest";
  std::string tag = (tag_raw && tag_raw[0]) ? std::string(tag_raw) : std::string("latest");
  gtk_label_set_text(GTK_LABEL(s->ov_upd_lbl), "Checking GitHub releases...");
  s->set_update_stepper("checking", true);
  if (btn) gtk_widget_set_sensitive(btn, FALSE);
  gtk_widget_set_sensitive(s->ov_install_btn, FALSE);

  struct CheckResult {
    State *s;
    GtkWidget *btn;
    bool ok;
    nbase_update_info_t info;
    char err[256];
  };
  std::thread([s, btn, tag]() {
    auto *res = new CheckResult{};
    res->s = s;
    res->btn = btn;
    res->ok = nbase_updater_check_tag(NBASE_UPDATE_DEFAULT_REPO, tag.c_str(), &res->info, res->err, sizeof(res->err));
    g_idle_add([](gpointer p) -> gboolean {
      auto *r = static_cast<CheckResult *>(p);
      busy.store(false);
      if (r->btn) gtk_widget_set_sensitive(r->btn, TRUE);
      if (r->ok) {
        r->s->pending_update = r->info;
        r->s->has_update_info = (r->info.asset_name[0] != '\0');
        gtk_widget_set_sensitive(r->s->ov_install_btn, r->s->has_update_info ? TRUE : FALSE);
        char text[384];
        if (r->info.update_available) {
          std::snprintf(text, sizeof(text), "Update available: v%s -> v%s (%s)",
                        r->info.current, r->info.latest, r->info.asset_name);
        } else {
          std::snprintf(text, sizeof(text), "Current: v%s | Release: v%s (%s)",
                        r->info.current, r->info.latest, r->info.asset_name);
        }
        gtk_label_set_text(GTK_LABEL(r->s->ov_upd_lbl), text);
        r->s->set_update_stepper(r->info.update_available ? "update_available" : "up_to_date", false);
        r->s->set_status(text, "ok");
      } else {
        r->s->has_update_info = false;
        gtk_widget_set_sensitive(r->s->ov_install_btn, FALSE);
        const char *msg = r->err[0] ? r->err : "Failed to check updates.";
        gtk_label_set_text(GTK_LABEL(r->s->ov_upd_lbl), msg);
        r->s->set_update_stepper("error", false);
        r->s->set_status(msg, "err");
      }
      delete r;
      return G_SOURCE_REMOVE;
    }, res);
  }).detach();
}

inline void on_install_update(GtkWidget *, gpointer data) {
  auto *s = static_cast<State *>(data);
  if (!s->has_update_info) return;
  char prompt[256];
  std::snprintf(prompt, sizeof(prompt),
                "Download, verify SHA-256 and install nbase v%s?\nStudio will close while the installer runs.",
                s->pending_update.latest);
  GtkWidget *dlg = gtk_message_dialog_new(
      GTK_WINDOW(s->window), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_YES_NO, "%s", prompt);
  gint resp = gtk_dialog_run(GTK_DIALOG(dlg));
  gtk_widget_destroy(dlg);
  if (resp == GTK_RESPONSE_YES) {
    char err[256] = {0};
    if (nbase_updater_install(&s->pending_update, err, sizeof(err))) {
      gtk_main_quit();
    } else {
      s->set_update_stepper("error");
      ui::show_info_dialog(s->window, "nbase Studio - Update Error", err[0] ? err : "Failed to install update.");
    }
  }
}

inline GtkWidget *make_stat_card(State &s, int idx, const char *label) {
  GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
  ui::add_class(card, "nb-stat-card");
  GtkWidget *lbl = gtk_label_new(label);
  gtk_widget_set_halign(lbl, GTK_ALIGN_START);
  ui::add_class(lbl, "nb-stat-label");
  s.ov_stat_val[idx] = gtk_label_new("—");
  gtk_widget_set_halign(s.ov_stat_val[idx], GTK_ALIGN_START);
  ui::add_class(s.ov_stat_val[idx], "nb-stat-val");
  s.ov_stat_sub[idx] = gtk_label_new("—");
  gtk_widget_set_halign(s.ov_stat_sub[idx], GTK_ALIGN_START);
  ui::add_class(s.ov_stat_sub[idx], "nb-stat-sub");
  gtk_box_pack_start(GTK_BOX(card), lbl, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(card), s.ov_stat_val[idx], FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(card), s.ov_stat_sub[idx], FALSE, FALSE, 0);
  return card;
}

inline GtkWidget *build(State &s) {
  GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);

  /* Row 1: 4 KPI Stat Cards (matches Web Studio 1:1) */
  GtkWidget *grid = gtk_grid_new();
  gtk_grid_set_column_spacing(GTK_GRID(grid), 10);
  gtk_grid_set_column_homogeneous(GTK_GRID(grid), TRUE);
  const char *stat_labels[4] = {"ACTIVE VECTORS", "DIMENSIONS", "MEMORY FOOTPRINT", "TEXT DOCUMENTS"};
  for (int i = 0; i < 4; i++) {
    gtk_grid_attach(GTK_GRID(grid), make_stat_card(s, i, stat_labels[i]), i, 0, 1, 1);
  }
  gtk_box_pack_start(GTK_BOX(page), grid, FALSE, FALSE, 0);

  /* Card 2: Persistence, Cache & Latency */
  GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
  s.ov_col_avatar_slot = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
  s.set_active_collection_avatar();
  GtkWidget *btn_save = ui::make_button("Save Snapshot", true);
  GtkWidget *btn_ckpt = ui::make_button("Checkpoint");
  GtkWidget *btn_comp = ui::make_button("Compact");
  GtkWidget *btn_reb = ui::make_button("Rebuild HNSW");
  GtkWidget *btn_clr = ui::make_danger_button("Clear Cache");
  g_signal_connect(btn_save, "clicked", G_CALLBACK(on_save), &s);
  g_signal_connect(btn_ckpt, "clicked", G_CALLBACK(on_checkpoint), &s);
  g_signal_connect(btn_comp, "clicked", G_CALLBACK(on_compact), &s);
  g_signal_connect(btn_reb, "clicked", G_CALLBACK(on_rebuild), &s);
  g_signal_connect(btn_clr, "clicked", G_CALLBACK(on_clear_cache), &s);
  gtk_box_pack_start(GTK_BOX(actions), s.ov_col_avatar_slot, FALSE, FALSE, 2);
  gtk_box_pack_start(GTK_BOX(actions), btn_save, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(actions), btn_ckpt, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(actions), btn_comp, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(actions), btn_reb, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(actions), btn_clr, FALSE, FALSE, 0);

  GtkWidget *card1 = ui::make_card("PERSISTENCE, CACHE & LATENCY", actions);

  GtkWidget *lat_grid = gtk_grid_new();
  gtk_grid_set_column_spacing(GTK_GRID(lat_grid), 10);
  gtk_grid_set_column_homogeneous(GTK_GRID(lat_grid), TRUE);
  const char *lat_labels[3] = {"HNSW NODES", "HNSW DELETED", "CACHE CAPACITY"};
  for (int i = 0; i < 3; i++) {
    gtk_grid_attach(GTK_GRID(lat_grid), ui::make_kv_item(lat_labels[i], "—", &s.ov_lat_val[i]), i, 0, 1, 1);
  }
  gtk_box_pack_start(GTK_BOX(card1), lat_grid, FALSE, FALSE, 0);

  GtkWidget *bars = gtk_grid_new();
  gtk_grid_set_column_spacing(GTK_GRID(bars), 16);
  gtk_grid_set_column_homogeneous(GTK_GRID(bars), TRUE);

  GtkWidget *cb = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
  gtk_box_pack_start(GTK_BOX(cb), ui::make_progress_bar("Cache Hit Rate", 0.0, &s.ov_cache_bar, &s.ov_cache_val_lbl),
                     FALSE, FALSE, 0);
  s.ov_cache_lbl = gtk_label_new("0 hits / 0 misses");
  gtk_widget_set_halign(s.ov_cache_lbl, GTK_ALIGN_START);
  ui::add_class(s.ov_cache_lbl, "nb-kv-label");
  gtk_box_pack_start(GTK_BOX(cb), s.ov_cache_lbl, FALSE, FALSE, 0);
  gtk_grid_attach(GTK_GRID(bars), cb, 0, 0, 1, 1);

  GtkWidget *sb = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
  gtk_box_pack_start(GTK_BOX(sb), ui::make_progress_bar("Slot Utilization", 0.0, &s.ov_slot_bar, &s.ov_slot_val_lbl),
                     FALSE, FALSE, 0);
  s.ov_slot_lbl = gtk_label_new("0 / 0 active slots");
  gtk_widget_set_halign(s.ov_slot_lbl, GTK_ALIGN_START);
  ui::add_class(s.ov_slot_lbl, "nb-kv-label");
  gtk_box_pack_start(GTK_BOX(sb), s.ov_slot_lbl, FALSE, FALSE, 0);
  gtk_grid_attach(GTK_GRID(bars), sb, 1, 0, 1, 1);
  gtk_box_pack_start(GTK_BOX(card1), bars, FALSE, FALSE, 0);

  gtk_box_pack_start(GTK_BOX(page), card1, FALSE, FALSE, 0);

  /* Card 3: GitHub Release Updates */
  GtkWidget *upd_actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
  GtkWidget *btn_chk = ui::make_button("Check Update");
  s.ov_install_btn = ui::make_button("Install Update", true);
  gtk_widget_set_sensitive(s.ov_install_btn, FALSE);
  g_signal_connect(btn_chk, "clicked", G_CALLBACK(on_check_update), &s);
  g_signal_connect(s.ov_install_btn, "clicked", G_CALLBACK(on_install_update), &s);
  gtk_box_pack_start(GTK_BOX(upd_actions), btn_chk, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(upd_actions), s.ov_install_btn, FALSE, FALSE, 0);

  GtkWidget *card2 = ui::make_card("GITHUB RELEASE UPDATES (SHA-256 VERIFIED)", upd_actions);
  GtkWidget *upd_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
  s.ov_tag_entry = ui::make_input("latest or v1.33.0", "latest", true, false, true);
  gtk_widget_set_size_request(s.ov_tag_entry, 180, -1);
  s.ov_upd_lbl = gtk_label_new("Not checked yet.");
  gtk_widget_set_halign(s.ov_upd_lbl, GTK_ALIGN_START);
  gtk_label_set_ellipsize(GTK_LABEL(s.ov_upd_lbl), PANGO_ELLIPSIZE_END);
  gtk_box_pack_start(GTK_BOX(upd_row), s.ov_tag_entry, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(upd_row), s.ov_upd_lbl, TRUE, TRUE, 0);
  gtk_box_pack_start(GTK_BOX(card2), upd_row, FALSE, FALSE, 0);
  s.ov_upd_stepper_slot = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
  s.ov_upd_spinner_slot = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
  s.set_update_stepper(s.upd_stage.c_str(), s.upd_busy);
  gtk_box_pack_start(GTK_BOX(card2), s.ov_upd_stepper_slot, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(card2), s.ov_upd_spinner_slot, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(page), card2, FALSE, FALSE, 0);

  s.ov_skeleton_slot = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
  GtkWidget *sk_card = ui::make_skeleton_card(2U, 10);
  gtk_widget_show_all(sk_card);
  gtk_box_pack_start(GTK_BOX(s.ov_skeleton_slot), sk_card, FALSE, FALSE, 0);
  gtk_widget_set_no_show_all(s.ov_skeleton_slot, TRUE);
  if (!s.overview_loaded) gtk_widget_show(s.ov_skeleton_slot);
  gtk_box_pack_start(GTK_BOX(page), s.ov_skeleton_slot, FALSE, FALSE, 0);

  s.ov_alert_slot = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
  gtk_box_pack_start(GTK_BOX(page), s.ov_alert_slot, FALSE, FALSE, 0);

  GtkWidget *tl_card = ui::make_card("RECENT ACTIVITY");
  s.ov_timeline_slot = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
  ui::set_timeline(
      s.ov_timeline_slot,
      nbase_studio_cli::build_studio_timeline(
          s.srv != nullptr, s.active_collection, 0U, s.upd_stage));
  gtk_box_pack_start(GTK_BOX(tl_card), s.ov_timeline_slot, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(page), tl_card, FALSE, FALSE, 0);

  return page;
}

}  // namespace linux_studio::tabs::overview

#endif  // !_WIN32
#endif  // NBASE_LINUX_STUDIO_OVERVIEW_TAB_HPP
