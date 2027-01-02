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

inline void insert_collection_table_row(
    GtkWidget *list,
    const nbase_studio_cli::CollectionTableCells &cells) {
  const char *arr[5] = {
      cells.name.c_str(),
      cells.type_dim.c_str(),
      cells.records.c_str(),
      cells.storage.c_str(),
      cells.state.c_str()};
  GtkWidget *row = ui::make_table_row(arr, 5U, false, cells.active);
  gtk_list_box_insert(GTK_LIST_BOX(list), row, -1);
}

inline void sync_filter_chips(State &s, size_t visible) {
  const size_t cnts[3] = {s.col_counts.all, s.col_counts.vector, s.col_counts.table};
  const size_t active_ci = static_cast<size_t>(nbase_studio_cli::collection_filter_index(s.col_filter));
  for (size_t i = 0U; i < s.col_chips.size() && i < 3U; i++) {
    ui::set_chip_text(
        s.col_chips[i], nbase_studio_cli::collection_filter_chip_label(static_cast<int>(i)), cnts[i]);
  }
  if (!s.col_chips.empty()) {
    ui::set_active_chip(s.col_chips.data(), s.col_chips.size(), active_ci);
  }
  if (s.col_match_lbl) {
    std::string mlbl = std::to_string(visible) + " / " + std::to_string(s.col_counts.all) + " collections";
    gtk_label_set_text(GTK_LABEL(s.col_match_lbl), mlbl.c_str());
  }
  if (s.col_filter_tag_slot) {
    const auto ftag = nbase_studio_cli::format_collection_filter_tag(
        s.col_filter, visible, s.col_counts.all);
    ui::set_tag(s.col_filter_tag_slot, ftag.label.c_str(), ftag.tone);
  }
}

inline void refresh(State &s) {
  if (!s.col_list) return;
  clear_listbox(s.col_list);
  s.col_names.clear();
  s.col_counts = {};

  nbase_stats_t st;
  std::memset(&st, 0, sizeof(st));
  if (s.db && nbase_stats(s.db, &st) == NBASE_OK) {
    nbase_studio_cli::tally_collection_filter_counts(false, &s.col_counts);
    if (nbase_studio_cli::collection_matches_filter(false, s.col_filter)) {
      struct stat sb;
      std::string def_nbv = s.data_dir + "/vectors.nbv";
      uint64_t def_bytes = (stat(def_nbv.c_str(), &sb) == 0) ? static_cast<uint64_t>(sb.st_size) : 0ULL;
      const auto cells = nbase_studio_cli::format_collection_table_cells(
          "default", false, st.dim, engine::metric_str(st.metric), st.active_vectors,
          def_bytes, false, s.active_collection == "default");
      insert_collection_table_row(s.col_list, cells);
      s.col_names.emplace_back("default");
    }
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
        nbase_studio_cli::RelTableHeaderInfo rel;
        nbase_studio_cli::CollectionTableCells cells;
        bool is_table = false;
        if (nbase_studio_cli::inspect_rel_table_dir(full, rel)) {
          is_table = true;
          cells = nbase_studio_cli::format_collection_table_cells(
              ent->d_name, true, 0U, nullptr, rel.active_rows, rel.size_bytes,
              rel.wal_bytes > 16ULL, s.active_collection == ent->d_name);
        } else if (read_nbv_header(full, hdr, mb)) {
          const uint64_t vbytes = static_cast<uint64_t>(mb * 1024.0 * 1024.0);
          cells = nbase_studio_cli::format_collection_table_cells(
              ent->d_name, false, hdr.dim, engine::metric_str(static_cast<nbase_metric_t>(hdr.metric)),
              hdr.active_count, vbytes, false, s.active_collection == ent->d_name);
        } else {
          cells = nbase_studio_cli::format_collection_table_cells(
              ent->d_name, false, 0U, nullptr, 0ULL, 0ULL, false,
              s.active_collection == ent->d_name);
        }
        nbase_studio_cli::tally_collection_filter_counts(is_table, &s.col_counts);
        if (nbase_studio_cli::collection_matches_filter(is_table, s.col_filter)) {
          insert_collection_table_row(s.col_list, cells);
          s.col_names.emplace_back(ent->d_name);
        }
      }
    }
    closedir(dir);
  }
  sync_filter_chips(s, s.col_names.size());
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
  s->set_active_collection_avatar();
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
    s->set_status(err.empty() ? "Failed to inspect collection." : err.c_str(), "err");
    return;
  }
  ui::show_info_dialog(s->window, title.c_str(), body);
  s->set_status(("Inspected collection '" + cname + "'.").c_str(), "ok");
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
  if (idx < 0 || static_cast<size_t>(idx) >= s->col_names.size()) {
    s->set_status("Select a non-default collection to delete.");
    return;
  }
  const std::string cname = s->col_names[static_cast<size_t>(idx)];
  if (cname == "default") {
    s->set_status("Select a non-default collection to delete.");
    return;
  }
  if (cname == s->active_collection) {
    s->set_status("Cannot delete the active collection. Switch to 'default' first.");
    return;
  }
  const auto confirm = nbase_studio_cli::confirm_delete_collection_copy(cname);
  if (ui::confirm_dialog(
          s->window, confirm.title.c_str(), confirm.message.c_str(), confirm.confirm_label, true)) {
    std::string dmsg;
    if (nbase_studio_cli::delete_collection_ui(
            s->data_dir, cname, s->active_collection, s->srv, dmsg)) {
      refresh(*s);
    }
    s->set_status(dmsg.c_str());
  }
}

inline void on_chip_clicked(GtkWidget *btn, gpointer data) {
  auto *s = static_cast<State *>(data);
  if (!s || !btn) return;
  int picked = -1;
  for (size_t i = 0U; i < s->col_chips.size(); i++) {
    if (s->col_chips[i] == btn) {
      picked = static_cast<int>(i);
      break;
    }
  }
  if (picked < 0) return;
  s->col_filter = nbase_studio_cli::parse_collection_filter_index(picked);
  refresh(*s);
  s->set_status(
      nbase_studio_cli::format_collection_filter_status(
          s->col_names.size(), s->col_counts.all, s->col_filter).c_str());
}

inline GtkWidget *build(State &s) {
  GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
  GtkWidget *btn_switch = ui::make_button("Set Active", true);
  GtkWidget *btn_insp = ui::make_button("Inspect");
  GtkWidget *btn_exp = ui::make_button("Export NDJSON");
  GtkWidget *btn_maint = ui::make_button("Maintain");
  GtkWidget *btn_open = ui::make_button("Open Web");
  GtkWidget *btn_del = ui::make_danger_button("Delete Selected");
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
  const char *const chip_labels[3] = {
      nbase_studio_cli::collection_filter_chip_label(0),
      nbase_studio_cli::collection_filter_chip_label(1),
      nbase_studio_cli::collection_filter_chip_label(2)};
  GtkWidget *chip_group = ui::make_chip_group(chip_labels, 3U, 0U, &s.col_chips);
  for (size_t ci = 0U; ci < s.col_chips.size(); ci++) {
    g_signal_connect(s.col_chips[ci], "clicked", G_CALLBACK(on_chip_clicked), &s);
  }
  s.col_match_lbl = gtk_label_new("0 / 0 collections");
  ui::add_class(s.col_match_lbl, "nb-muted");
  s.col_filter_tag_slot = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
  GtkWidget *col_meta_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
  gtk_box_pack_start(GTK_BOX(col_meta_box), s.col_filter_tag_slot, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(col_meta_box), s.col_match_lbl, FALSE, FALSE, 0);
  sync_filter_chips(s, 0U);
  gtk_box_pack_start(GTK_BOX(card), ui::make_toolbar(chip_group, col_meta_box), FALSE, FALSE, 0);
  size_t col_hdr_cnt = 0U;
  const char *const *col_hdr = nbase_studio_cli::collections_table_columns(&col_hdr_cnt);
  gtk_box_pack_start(GTK_BOX(card), ui::make_table_row(col_hdr, col_hdr_cnt, true, false), FALSE, FALSE, 0);
  GtkWidget *scroll = gtk_scrolled_window_new(nullptr, nullptr);
  gtk_widget_set_vexpand(scroll, TRUE);
  gtk_widget_set_size_request(scroll, -1, 180);
  s.col_list = gtk_list_box_new();
  gtk_container_add(GTK_CONTAINER(scroll), s.col_list);
  gtk_box_pack_start(GTK_BOX(card), scroll, TRUE, TRUE, 0);

  GtkWidget *form = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
  s.col_name_entry = ui::make_input("collection-name", nullptr, true, false, true);
  s.col_dim_entry = ui::make_input(nullptr, "1024", true, false, true);
  gtk_widget_set_size_request(s.col_dim_entry, 80, -1);
  size_t cmetrics_cnt = 0U;
  const char *const *cmetrics = nbase_studio_cli::collection_metric_options(&cmetrics_cnt);
  s.col_metric_combo = ui::make_select(cmetrics, cmetrics_cnt, 0);
  GtkWidget *btn_create = ui::make_button("Create Collection", true);
  g_signal_connect(btn_create, "clicked", G_CALLBACK(on_create), &s);

  gtk_box_pack_start(GTK_BOX(form), gtk_label_new("Name:"), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(form), s.col_name_entry, TRUE, TRUE, 0);
  gtk_box_pack_start(GTK_BOX(form), gtk_label_new("Dim:"), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(form), s.col_dim_entry, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(form), s.col_metric_combo, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(form), btn_create, FALSE, FALSE, 0);
  gtk_box_pack_start(
      GTK_BOX(card),
      ui::make_divider(nbase_studio_cli::studio_section_copy().collections_create_divider),
      FALSE, FALSE, 2);
  gtk_box_pack_start(GTK_BOX(card), ui::make_toolbar(form, nullptr), FALSE, FALSE, 0);

  return card;
}

}  // namespace linux_studio::tabs::collections

#endif  // !_WIN32
#endif  // NBASE_LINUX_STUDIO_COLLECTIONS_TAB_HPP
