#ifndef NBASE_LINUX_STUDIO_OVERVIEW_TAB_HPP
#define NBASE_LINUX_STUDIO_OVERVIEW_TAB_HPP

#ifndef _WIN32

#include <cstdio>
#include <cstring>

#include "components/ui.hpp"
#include "lib/engine.hpp"
#include "state.hpp"

namespace linux_studio::tabs::overview {

inline void refresh(State &s) {
  if (!s.db || !s.ov_stats_view) return;
  nbase_stats_t st;
  std::memset(&st, 0, sizeof(st));
  if (nbase_stats(s.db, &st) != NBASE_OK) return;
  const uint64_t total_lookups = st.cache_hits + st.cache_misses;
  const unsigned int hit_pct = total_lookups > 0ULL
                                   ? static_cast<unsigned int>((st.cache_hits * 100ULL) / total_lookups)
                                   : 0U;
  const unsigned int slot_pct = st.total_slots > 0ULL
                                    ? static_cast<unsigned int>((st.active_vectors * 100ULL) / st.total_slots)
                                    : 0U;
  char buf[768];
  std::snprintf(buf, sizeof(buf),
                "Active Vectors : %-12llu   Dimensions : %u\n"
                "Total Slots    : %-12llu   Metric     : %s   (util %u%%)\n"
                "Tombstones     : %-12llu   HNSW Index : %s (max L%u)\n"
                "Memory Usage   : %.2f MiB       Text Docs  : %llu\n"
                "Query Cache    : %llu hits / %llu misses (%u%% hit rate)   Storage: %s",
                static_cast<unsigned long long>(st.active_vectors), st.dim,
                static_cast<unsigned long long>(st.total_slots), engine::metric_str(st.metric), slot_pct,
                static_cast<unsigned long long>(st.tombstones),
                st.hnsw_enabled ? "Enabled" : "Disabled", st.hnsw_max_level,
                static_cast<double>(st.memory_bytes) / (1024.0 * 1024.0),
                static_cast<unsigned long long>(st.text_docs),
                static_cast<unsigned long long>(st.cache_hits),
                static_cast<unsigned long long>(st.cache_misses), hit_pct,
                st.mmap_backed ? "mmap" : "memory");
  gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(s.ov_stats_view)), buf, -1);
}

inline void on_save(GtkWidget *, gpointer data) {
  auto *s = static_cast<State *>(data);
  if (!s->db) { s->set_status("Database handle is not initialized."); return; }
  nbase_status_t st = nbase_save(s->db, s->data_dir.c_str());
  s->set_status(st == NBASE_OK ? "Snapshot saved to disk." : nbase_strerror(st));
  refresh(*s);
}

inline void on_checkpoint(GtkWidget *, gpointer data) {
  auto *s = static_cast<State *>(data);
  if (!s->db) { s->set_status("Database handle is not initialized."); return; }
  nbase_status_t st = nbase_wal_checkpoint(s->db);
  s->set_status(st == NBASE_OK ? "WAL checkpoint completed." : nbase_strerror(st));
  refresh(*s);
}

inline void on_compact(GtkWidget *, gpointer data) {
  auto *s = static_cast<State *>(data);
  if (!s->db) { s->set_status("Database handle is not initialized."); return; }
  nbase_status_t st = nbase_compact(s->db);
  s->set_status(st == NBASE_OK ? "Storage compaction completed." : nbase_strerror(st));
  refresh(*s);
}

inline void on_rebuild(GtkWidget *, gpointer data) {
  auto *s = static_cast<State *>(data);
  if (!s->db) { s->set_status("Database handle is not initialized."); return; }
  nbase_status_t st = nbase_rebuild_hnsw(s->db);
  s->set_status(st == NBASE_OK ? "HNSW index rebuilt." : nbase_strerror(st));
  refresh(*s);
}

inline void on_clear_cache(GtkWidget *, gpointer data) {
  auto *s = static_cast<State *>(data);
  if (!s->db) { s->set_status("Database handle is not initialized."); return; }
  nbase_status_t st = nbase_cache_clear(s->db);
  s->set_status(st == NBASE_OK ? "Query cache cleared." : nbase_strerror(st));
  refresh(*s);
}

inline void on_check_update(GtkWidget *, gpointer data) {
  auto *s = static_cast<State *>(data);
  const char *tag = s->ov_tag_entry ? gtk_entry_get_text(GTK_ENTRY(s->ov_tag_entry)) : "latest";
  if (!tag || !tag[0]) tag = "latest";
  gtk_label_set_text(GTK_LABEL(s->ov_upd_lbl), "Checking GitHub releases...");
  char err[256] = {0};
  if (nbase_updater_check_tag(NBASE_UPDATE_DEFAULT_REPO, tag, &s->pending_update, err, sizeof(err))) {
    s->has_update_info = (s->pending_update.asset_name[0] != '\0');
    gtk_widget_set_sensitive(s->ov_install_btn, s->has_update_info ? TRUE : FALSE);
    char text[384];
    if (s->pending_update.update_available) {
      std::snprintf(text, sizeof(text), "Update available: v%s -> v%s (%s)",
                    s->pending_update.current, s->pending_update.latest, s->pending_update.asset_name);
    } else {
      std::snprintf(text, sizeof(text), "Current: v%s | Release: v%s (%s)",
                    s->pending_update.current, s->pending_update.latest, s->pending_update.asset_name);
    }
    gtk_label_set_text(GTK_LABEL(s->ov_upd_lbl), text);
    s->set_status(text);
  } else {
    s->has_update_info = false;
    gtk_widget_set_sensitive(s->ov_install_btn, FALSE);
    const char *msg = err[0] ? err : "Failed to check updates.";
    gtk_label_set_text(GTK_LABEL(s->ov_upd_lbl), msg);
    s->set_status(msg);
  }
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
      ui::show_info_dialog(s->window, "nbase Studio - Update Error", err[0] ? err : "Failed to install update.");
    }
  }
}

inline GtkWidget *build(State &s) {
  GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);

  /* Card 1: Engine & Performance */
  GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
  GtkWidget *btn_save = ui::make_button("Save", true);
  GtkWidget *btn_ckpt = ui::make_button("Checkpoint");
  GtkWidget *btn_comp = ui::make_button("Compact");
  GtkWidget *btn_reb = ui::make_button("Rebuild");
  GtkWidget *btn_clr = ui::make_button("Clear Cache");
  g_signal_connect(btn_save, "clicked", G_CALLBACK(on_save), &s);
  g_signal_connect(btn_ckpt, "clicked", G_CALLBACK(on_checkpoint), &s);
  g_signal_connect(btn_comp, "clicked", G_CALLBACK(on_compact), &s);
  g_signal_connect(btn_reb, "clicked", G_CALLBACK(on_rebuild), &s);
  g_signal_connect(btn_clr, "clicked", G_CALLBACK(on_clear_cache), &s);
  gtk_box_pack_start(GTK_BOX(actions), btn_save, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(actions), btn_ckpt, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(actions), btn_comp, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(actions), btn_reb, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(actions), btn_clr, FALSE, FALSE, 0);

  GtkWidget *card1 = ui::make_card("ENGINE & PERFORMANCE", actions);
  s.ov_stats_view = gtk_text_view_new();
  gtk_text_view_set_editable(GTK_TEXT_VIEW(s.ov_stats_view), FALSE);
  gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(s.ov_stats_view), FALSE);
  gtk_text_view_set_left_margin(GTK_TEXT_VIEW(s.ov_stats_view), 10);
  gtk_text_view_set_top_margin(GTK_TEXT_VIEW(s.ov_stats_view), 8);
  gtk_text_view_set_bottom_margin(GTK_TEXT_VIEW(s.ov_stats_view), 8);
  gtk_widget_set_size_request(s.ov_stats_view, -1, 118);
  ui::add_class(s.ov_stats_view, "nb-mono");
  GtkWidget *frame = gtk_frame_new(nullptr);
  gtk_container_add(GTK_CONTAINER(frame), s.ov_stats_view);
  gtk_box_pack_start(GTK_BOX(card1), frame, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(page), card1, FALSE, FALSE, 0);

  /* Card 2: GitHub Release Updates */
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
  s.ov_tag_entry = gtk_entry_new();
  gtk_entry_set_text(GTK_ENTRY(s.ov_tag_entry), "latest");
  gtk_entry_set_placeholder_text(GTK_ENTRY(s.ov_tag_entry), "latest or v1.30.0");
  gtk_widget_set_size_request(s.ov_tag_entry, 180, -1);
  ui::add_class(s.ov_tag_entry, "nb-mono");
  s.ov_upd_lbl = gtk_label_new("Not checked yet.");
  gtk_widget_set_halign(s.ov_upd_lbl, GTK_ALIGN_START);
  gtk_label_set_ellipsize(GTK_LABEL(s.ov_upd_lbl), PANGO_ELLIPSIZE_END);
  gtk_box_pack_start(GTK_BOX(upd_row), s.ov_tag_entry, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(upd_row), s.ov_upd_lbl, TRUE, TRUE, 0);
  gtk_box_pack_start(GTK_BOX(card2), upd_row, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(page), card2, FALSE, FALSE, 0);

  return page;
}

}  // namespace linux_studio::tabs::overview

#endif  // !_WIN32
#endif  // NBASE_LINUX_STUDIO_OVERVIEW_TAB_HPP
