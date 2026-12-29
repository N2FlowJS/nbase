#ifndef NBASE_LINUX_STUDIO_COLLECTIONS_TAB_HPP
#define NBASE_LINUX_STUDIO_COLLECTIONS_TAB_HPP

#ifndef _WIN32

#include <dirent.h>
#include <sys/stat.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "../../studio_cli.hpp"
#include "components/ui.hpp"
#include "lib/engine.hpp"
#include "state.hpp"

namespace linux_studio::tabs::collections {

inline void clear_listbox(GtkWidget *list) {
  if (!list) return;
  GList *children = gtk_container_get_children(GTK_CONTAINER(list));
  for (GList *it = children; it != nullptr; it = it->next) {
    gtk_widget_destroy(GTK_WIDGET(it->data));
  }
  g_list_free(children);
}

struct NbvHeaderLite {
  char magic[8];
  uint32_t version;
  uint32_t dim;
  uint32_t metric;
  uint32_t flags;
  uint64_t slot_count;
  uint64_t active_count;
};

inline bool read_nbv_header(const std::string &dir, NbvHeaderLite &out, double &size_mb) {
  std::string path = dir + "/vectors.nbv";
  struct stat sb;
  size_mb = (stat(path.c_str(), &sb) == 0) ? (static_cast<double>(sb.st_size) / (1024.0 * 1024.0)) : 0.0;
  FILE *fp = std::fopen(path.c_str(), "rb");
  if (!fp) return false;
  size_t n = std::fread(&out, 1, sizeof(out), fp);
  std::fclose(fp);
  return n == sizeof(out) && std::memcmp(out.magic, "NBASEVC1", 8) == 0;
}

inline void refresh(State &s) {
  if (!s.col_list) return;
  clear_listbox(s.col_list);
  s.col_names.clear();

  nbase_stats_t st;
  std::memset(&st, 0, sizeof(st));
  if (s.db && nbase_stats(s.db, &st) == NBASE_OK) {
    struct stat sb;
    std::string def_nbv = s.data_dir + "/vectors.nbv";
    double mb = (stat(def_nbv.c_str(), &sb) == 0) ? (static_cast<double>(sb.st_size) / (1024.0 * 1024.0)) : 0.0;
    char row[256];
    std::snprintf(row, sizeof(row), "%-16s |  %4u dim  |  %-12s  |  %8llu vecs  |  %6.2f MB  |  %s",
                  "default", st.dim, engine::metric_str(st.metric),
                  static_cast<unsigned long long>(st.active_vectors), mb,
                  s.active_collection == "default" ? "active" : "on-disk");
    GtkWidget *lbl = gtk_label_new(row);
    gtk_widget_set_halign(lbl, GTK_ALIGN_START);
    gtk_widget_set_margin_start(lbl, 8);
    gtk_widget_set_margin_top(lbl, 5);
    gtk_widget_set_margin_bottom(lbl, 5);
    ui::add_class(lbl, "nb-mono");
    gtk_list_box_insert(GTK_LIST_BOX(s.col_list), lbl, -1);
    s.col_names.emplace_back("default");
  }

  std::string col_dir = s.data_dir + "/collections";
  DIR *dir = opendir(col_dir.c_str());
  if (dir) {
    struct dirent *ent;
    while ((ent = readdir(dir)) != nullptr) {
      if (std::strcmp(ent->d_name, ".") == 0 || std::strcmp(ent->d_name, "..") == 0) continue;
      std::string full = col_dir + "/" + ent->d_name;
      struct stat sb;
      if (stat(full.c_str(), &sb) == 0 && S_ISDIR(sb.st_mode)) {
        NbvHeaderLite hdr;
        std::memset(&hdr, 0, sizeof(hdr));
        double mb = 0.0;
        char row[512];
        nbase_studio_cli::RelTableHeaderInfo rel;
        if (nbase_studio_cli::inspect_rel_table_dir(full, rel)) {
          const std::string tsz = nbase_studio_cli::format_size_human(rel.size_bytes);
          const char *wtag = (rel.wal_bytes > 16ULL) ? " [+WAL]" : "";
          std::snprintf(row, sizeof(row), "%-16s |  table (dim: 0)  |  %8llu rows  |  %s%s  |  %s",
                        ent->d_name, static_cast<unsigned long long>(rel.active_rows),
                        tsz.c_str(), wtag,
                        s.active_collection == ent->d_name ? "active" : "on-disk");
        } else if (read_nbv_header(full, hdr, mb)) {
          const std::string vsz = nbase_studio_cli::format_size_human(static_cast<uint64_t>(mb * 1024.0 * 1024.0));
          std::snprintf(row, sizeof(row), "%-16s |  %4u dim  |  %-12s  |  %8llu vecs  |  %s  |  %s",
                        ent->d_name, hdr.dim, engine::metric_str(static_cast<nbase_metric_t>(hdr.metric)),
                        static_cast<unsigned long long>(hdr.active_count), vsz.c_str(),
                        s.active_collection == ent->d_name ? "active" : "on-disk");
        } else {
          std::snprintf(row, sizeof(row), "%-16s |  on-disk collection (initializing)", ent->d_name);
        }
        GtkWidget *lbl = gtk_label_new(row);
        gtk_widget_set_halign(lbl, GTK_ALIGN_START);
        gtk_widget_set_margin_start(lbl, 8);
        gtk_widget_set_margin_top(lbl, 5);
        gtk_widget_set_margin_bottom(lbl, 5);
        ui::add_class(lbl, "nb-mono");
        gtk_list_box_insert(GTK_LIST_BOX(s.col_list), lbl, -1);
        s.col_names.emplace_back(ent->d_name);
      }
    }
    closedir(dir);
  }
  gtk_widget_show_all(s.col_list);
}

inline void on_switch(GtkWidget *, gpointer data) {
  auto *s = static_cast<State *>(data);
  GtkListBoxRow *row = gtk_list_box_get_selected_row(GTK_LIST_BOX(s->col_list));
  int idx = row ? gtk_list_box_row_get_index(row) : -1;
  if (idx < 0 || static_cast<size_t>(idx) >= s->col_names.size()) {
    s->set_status("Select a collection to activate.");
    return;
  }
  const std::string cname = s->col_names[static_cast<size_t>(idx)];
  if (cname == s->active_collection) {
    s->set_status("Collection is already active.");
    return;
  }
  std::string target_dir = (cname == "default") ? s->data_dir : (s->data_dir + "/collections/" + cname);
  nbase_studio_cli::RelTableHeaderInfo rel;
  if (cname != "default" && nbase_studio_cli::inspect_rel_table_dir(target_dir, rel)) {
    std::string tmsg = "Table collection '" + cname + "' (dim: 0, " +
                       std::to_string(static_cast<unsigned long long>(rel.active_rows)) +
                       " rows) is served via /api/collections/" + cname + "/rows*.";
    s->set_status(tmsg.c_str());
    return;
  }
  nbase_db_t *new_db = nullptr;
  bool dummy_rebuild = false;
  if (nbase_open_wal_fast(target_dir.c_str(), &new_db, &dummy_rebuild) != NBASE_OK || !new_db) {
    s->set_status("Failed to open collection.");
    return;
  }
  if (s->srv) {
    nbase_http_server_stop(s->srv);
    s->srv = nullptr;
  }
  if (s->db) {
    (void)nbase_wal_checkpoint(s->db);
    nbase_close(s->db);
  }
  s->db = new_db;
  s->active_collection = cname;
  nbase_http_config_t hcfg = nbase_http_config_default();
  hcfg.bind_host = "127.0.0.1";
  hcfg.port = s->port;
  hcfg.save_dir = target_dir.c_str();
  if (nbase_http_server_start(s->db, &hcfg, &s->srv) == NBASE_OK) {
    s->port = nbase_http_server_port(s->srv);
  }
  refresh(*s);
  std::string msg = "Active workspace collection: " + cname;
  s->set_status(msg.c_str());
}

inline void on_maintain(GtkWidget *, gpointer data) {
  auto *s = static_cast<State *>(data);
  GtkListBoxRow *row = gtk_list_box_get_selected_row(GTK_LIST_BOX(s->col_list));
  int idx = row ? gtk_list_box_row_get_index(row) : -1;
  if (idx < 0 || static_cast<size_t>(idx) >= s->col_names.size()) {
    s->set_status("Select a collection to maintain.");
    return;
  }
  const std::string &cname = s->col_names[static_cast<size_t>(idx)];
  std::string msg;
  const bool ok = nbase_studio_cli::maintain_collection_ui(
      s->data_dir, cname, s->active_collection, s->db, s->srv, msg);
  if (ok) refresh(*s);
  s->set_status(msg.c_str());
}

inline void on_inspect(GtkWidget *, gpointer data) {
  auto *s = static_cast<State *>(data);
  GtkListBoxRow *row = gtk_list_box_get_selected_row(GTK_LIST_BOX(s->col_list));
  int idx = row ? gtk_list_box_row_get_index(row) : -1;
  if (idx < 0 || static_cast<size_t>(idx) >= s->col_names.size()) {
    s->set_status("Select a collection to inspect.");
    return;
  }
  const std::string &cname = s->col_names[static_cast<size_t>(idx)];
  std::string title, body, err;
  if (!nbase_studio_cli::inspect_collection_ui(
          s->data_dir, cname, s->active_collection, s->db, 20U, title, body, err)) {
    s->set_status(err.empty() ? "Failed to inspect collection." : err.c_str());
    return;
  }
  GtkWidget *dlg = gtk_dialog_new_with_buttons(
      title.c_str(),
      GTK_WINDOW(s->window),
      GTK_DIALOG_MODAL,
      "_Close", GTK_RESPONSE_CLOSE,
      nullptr);
  gtk_window_set_default_size(GTK_WINDOW(dlg), 680, 420);
  GtkWidget *content = gtk_dialog_get_content_area(GTK_DIALOG(dlg));
  GtkWidget *sw = gtk_scrolled_window_new(nullptr, nullptr);
  gtk_widget_set_hexpand(sw, TRUE);
  gtk_widget_set_vexpand(sw, TRUE);
  GtkWidget *tv = gtk_text_view_new();
  gtk_text_view_set_editable(GTK_TEXT_VIEW(tv), FALSE);
  gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(tv), FALSE);
  ui::add_class(tv, "nb-mono");
  gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(tv)), body.c_str(), -1);
  gtk_container_add(GTK_CONTAINER(sw), tv);
  gtk_box_pack_start(GTK_BOX(content), sw, TRUE, TRUE, 8);
  gtk_widget_show_all(dlg);
  gtk_dialog_run(GTK_DIALOG(dlg));
  gtk_widget_destroy(dlg);
  s->set_status(("Inspected collection '" + cname + "'.").c_str());
}

inline void on_export(GtkWidget *, gpointer data) {
  auto *s = static_cast<State *>(data);
  GtkListBoxRow *row = gtk_list_box_get_selected_row(GTK_LIST_BOX(s->col_list));
  int idx = row ? gtk_list_box_row_get_index(row) : -1;
  if (idx < 0 || static_cast<size_t>(idx) >= s->col_names.size()) {
    s->set_status("Select a collection to export.");
    return;
  }
  const std::string &cname = s->col_names[static_cast<size_t>(idx)];
  GtkWidget *dlg = gtk_file_chooser_dialog_new(
      "Export Collection as NDJSON",
      GTK_WINDOW(s->window),
      GTK_FILE_CHOOSER_ACTION_SAVE,
      "_Cancel", GTK_RESPONSE_CANCEL,
      "_Export", GTK_RESPONSE_ACCEPT,
      nullptr);
  gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(dlg), TRUE);
  gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(dlg), (cname + ".ndjson").c_str());
  GtkFileFilter *flt = gtk_file_filter_new();
  gtk_file_filter_set_name(flt, "NDJSON Files (*.ndjson)");
  gtk_file_filter_add_pattern(flt, "*.ndjson");
  gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(dlg), flt);

  std::string out_path;
  if (gtk_dialog_run(GTK_DIALOG(dlg)) == GTK_RESPONSE_ACCEPT) {
    char *fname = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dlg));
    if (fname && fname[0] != '\0') out_path = fname;
    if (fname) g_free(fname);
  }
  gtk_widget_destroy(dlg);
  if (out_path.empty()) return;

  uint64_t exported = 0ULL;
  std::string msg;
  (void)nbase_studio_cli::export_collection_ndjson_ui(
      s->data_dir, cname, s->active_collection, s->db, out_path, exported, msg);
  s->set_status(msg.c_str());
}

inline void on_open_web(GtkWidget *, gpointer data) {
  auto *s = static_cast<State *>(data);
  ui::open_url(s->url + "/#collections");
  s->set_status("Opened Collections page in Web Studio.");
}

inline void on_refresh(GtkWidget *, gpointer data) {
  auto *s = static_cast<State *>(data);
  refresh(*s);
  s->set_status("Refreshed collections list.");
}

inline void on_create(GtkWidget *, gpointer data) {
  auto *s = static_cast<State *>(data);
  const char *name = gtk_entry_get_text(GTK_ENTRY(s->col_name_entry));
  const char *dim_s = gtk_entry_get_text(GTK_ENTRY(s->col_dim_entry));
  unsigned long parsed_dim = 0;
  if (!nbase_studio_cli::parse_uint_range(dim_s, 0UL, 65536UL, &parsed_dim)) {
    s->set_status("Dimension must be 0 (table) or 1..65536 (vector).");
    return;
  }
  const uint32_t dim = static_cast<uint32_t>(parsed_dim);
  const int midx = gtk_combo_box_get_active(GTK_COMBO_BOX(s->col_metric_combo));
  std::string cerr;
  if (nbase_studio_cli::create_collection_dir(
          s->data_dir, name, dim, engine::metric_from_idx(midx), cerr)) {
    gtk_entry_set_text(GTK_ENTRY(s->col_name_entry), "");
    refresh(*s);
    s->set_status(dim == 0U ? "Created dim=0 table collection on disk." : "Created vector collection on disk.");
  } else {
    s->set_status(cerr.empty() ? "Failed to create collection." : cerr.c_str());
  }
}

inline void on_delete(GtkWidget *, gpointer data) {
  auto *s = static_cast<State *>(data);
  GtkListBoxRow *row = gtk_list_box_get_selected_row(GTK_LIST_BOX(s->col_list));
  int idx = row ? gtk_list_box_row_get_index(row) : -1;
  if (idx <= 0 || static_cast<size_t>(idx) >= s->col_names.size()) {
    s->set_status("Select a non-default collection to delete.");
    return;
  }
  const std::string &cname = s->col_names[static_cast<size_t>(idx)];
  if (cname == s->active_collection) {
    s->set_status("Cannot delete the active collection. Switch to 'default' first.");
    return;
  }
  char prompt[160];
  std::snprintf(prompt, sizeof(prompt), "Delete collection '%s' and all its files permanently?", cname.c_str());
  GtkWidget *dlg = gtk_message_dialog_new(
      GTK_WINDOW(s->window), GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING, GTK_BUTTONS_YES_NO, "%s", prompt);
  gint resp = gtk_dialog_run(GTK_DIALOG(dlg));
  gtk_widget_destroy(dlg);
  if (resp == GTK_RESPONSE_YES) {
    std::string dmsg;
    if (nbase_studio_cli::delete_collection_ui(
            s->data_dir, cname, s->active_collection, s->srv, dmsg)) {
      refresh(*s);
    }
    s->set_status(dmsg.c_str());
  }
}

inline GtkWidget *build(State &s) {
  GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
  GtkWidget *btn_switch = ui::make_button("Set Active", true);
  GtkWidget *btn_insp = ui::make_button("Inspect");
  GtkWidget *btn_exp = ui::make_button("Export NDJSON");
  GtkWidget *btn_maint = ui::make_button("Maintain");
  GtkWidget *btn_open = ui::make_button("Open Web");
  GtkWidget *btn_del = ui::make_button("Delete Selected");
  GtkWidget *btn_ref = ui::make_button("Refresh");
  g_signal_connect(btn_switch, "clicked", G_CALLBACK(on_switch), &s);
  g_signal_connect(btn_insp, "clicked", G_CALLBACK(on_inspect), &s);
  g_signal_connect(btn_exp, "clicked", G_CALLBACK(on_export), &s);
  g_signal_connect(btn_maint, "clicked", G_CALLBACK(on_maintain), &s);
  g_signal_connect(btn_open, "clicked", G_CALLBACK(on_open_web), &s);
  g_signal_connect(btn_del, "clicked", G_CALLBACK(on_delete), &s);
  g_signal_connect(btn_ref, "clicked", G_CALLBACK(on_refresh), &s);
  gtk_box_pack_start(GTK_BOX(actions), btn_switch, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(actions), btn_insp, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(actions), btn_exp, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(actions), btn_maint, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(actions), btn_open, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(actions), btn_del, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(actions), btn_ref, FALSE, FALSE, 0);

  GtkWidget *card = ui::make_card("COLLECTIONS", actions);
  GtkWidget *scroll = gtk_scrolled_window_new(nullptr, nullptr);
  gtk_widget_set_vexpand(scroll, TRUE);
  gtk_widget_set_size_request(scroll, -1, 180);
  s.col_list = gtk_list_box_new();
  gtk_container_add(GTK_CONTAINER(scroll), s.col_list);
  gtk_box_pack_start(GTK_BOX(card), scroll, TRUE, TRUE, 0);

  GtkWidget *form = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
  s.col_name_entry = gtk_entry_new();
  gtk_entry_set_placeholder_text(GTK_ENTRY(s.col_name_entry), "collection-name");
  ui::add_class(s.col_name_entry, "nb-mono");
  s.col_dim_entry = gtk_entry_new();
  gtk_entry_set_text(GTK_ENTRY(s.col_dim_entry), "1024");
  gtk_widget_set_size_request(s.col_dim_entry, 80, -1);
  ui::add_class(s.col_dim_entry, "nb-mono");
  s.col_metric_combo = gtk_combo_box_text_new();
  const char *cmetrics[7] = {"cosine", "euclidean", "inner_product", "squared_euclidean", "manhattan", "chebyshev", "hamming"};
  for (const char *m : cmetrics) gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(s.col_metric_combo), m);
  gtk_combo_box_set_active(GTK_COMBO_BOX(s.col_metric_combo), 0);
  GtkWidget *btn_create = ui::make_button("Create Collection", true);
  g_signal_connect(btn_create, "clicked", G_CALLBACK(on_create), &s);

  gtk_box_pack_start(GTK_BOX(form), gtk_label_new("Name:"), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(form), s.col_name_entry, TRUE, TRUE, 0);
  gtk_box_pack_start(GTK_BOX(form), gtk_label_new("Dim:"), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(form), s.col_dim_entry, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(form), s.col_metric_combo, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(form), btn_create, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(card), form, FALSE, FALSE, 0);

  return card;
}

}  // namespace linux_studio::tabs::collections

#endif  // !_WIN32
#endif  // NBASE_LINUX_STUDIO_COLLECTIONS_TAB_HPP
