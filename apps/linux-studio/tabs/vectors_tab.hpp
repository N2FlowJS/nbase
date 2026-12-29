#ifndef NBASE_LINUX_STUDIO_VECTORS_TAB_HPP
#define NBASE_LINUX_STUDIO_VECTORS_TAB_HPP

#ifndef _WIN32

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "components/ui.hpp"
#include "lib/engine.hpp"
#include "state.hpp"

namespace linux_studio::tabs::vectors {

static constexpr uint32_t PAGE_SIZE = 20U;

inline std::string build_detail_text(State &s, uint64_t id) {
  nbase_stats_t st;
  std::memset(&st, 0, sizeof(st));
  if (!s.db || nbase_stats(s.db, &st) != NBASE_OK) return "Database unavailable.";
  if (!nbase_contains(s.db, id)) return "Vector #" + std::to_string(id) + " not found.";

  std::string out;
  char hdr[128];
  std::snprintf(hdr, sizeof(hdr), "ID:       #%llu\nDim:      %u\n",
                static_cast<unsigned long long>(id), st.dim);
  out += hdr;

  if (st.dim > 0U && st.dim <= 65536U) {
    std::vector<float> vec(st.dim, 0.0f);
    if (nbase_get(s.db, id, vec.data(), st.dim) == NBASE_OK) {
      out += "Vector:   [";
      uint32_t show = st.dim < 12U ? st.dim : 12U;
      for (uint32_t i = 0U; i < show; i++) {
        char fbuf[32];
        std::snprintf(fbuf, sizeof(fbuf), "%s%.4f", i == 0U ? "" : ", ", vec[i]);
        out += fbuf;
      }
      if (st.dim > show) out += ", ...";
      out += "]\n";
    }
  }

  std::vector<char> tbuf(8192, '\0');
  size_t tlen = 0U;
  if (nbase_get_text(s.db, id, tbuf.data(), tbuf.size() - 1U, &tlen) == NBASE_OK && tlen > 0U) {
    size_t use = tlen < tbuf.size() - 1U ? tlen : tbuf.size() - 1U;
    out += "\nText:\n";
    out.append(tbuf.data(), use);
    if (tlen >= tbuf.size() - 1U) out += " ...";
    out += "\n";
  }

  std::string meta_line;
  if (nbase_foreach_meta(s.db, id, engine::meta_iter_cb, &meta_line) == NBASE_OK && !meta_line.empty()) {
    out += "\nMetadata:\n";
    out += meta_line;
    out += "\n";
  }
  return out;
}

inline void add_vector_card(State &s, uint64_t id, uint32_t dim) {
  GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 3);
  ui::add_class(card, "nb-result-card");

  /* Row 1: #ID left + short vector preview right */
  GtkWidget *top = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
  char id_buf[48];
  std::snprintf(id_buf, sizeof(id_buf), "#%llu", static_cast<unsigned long long>(id));
  GtkWidget *lbl_id = gtk_label_new(id_buf);
  gtk_widget_set_halign(lbl_id, GTK_ALIGN_START);
  ui::add_class(lbl_id, "nb-result-id");
  gtk_box_pack_start(GTK_BOX(top), lbl_id, FALSE, FALSE, 0);

  if (dim > 0U && dim <= 65536U) {
    std::vector<float> vec(dim, 0.0f);
    if (nbase_get(s.db, id, vec.data(), dim) == NBASE_OK) {
      std::string pv = "[";
      uint32_t show = dim < 5U ? dim : 5U;
      for (uint32_t i = 0U; i < show; i++) {
        char fbuf[24];
        std::snprintf(fbuf, sizeof(fbuf), "%s%.3f", i == 0U ? "" : ", ", vec[i]);
        pv += fbuf;
      }
      if (dim > show) pv += ", …";
      pv += "]";
      GtkWidget *lbl_pv = gtk_label_new(pv.c_str());
      ui::add_class(lbl_pv, "nb-score-badge");
      gtk_box_pack_end(GTK_BOX(top), lbl_pv, FALSE, FALSE, 0);
    }
  }
  gtk_box_pack_start(GTK_BOX(card), top, FALSE, FALSE, 0);

  /* Row 2: Text preview */
  char tbuf[1024] = {0};
  size_t tlen = 0U;
  if (nbase_get_text(s.db, id, tbuf, sizeof(tbuf) - 1U, &tlen) == NBASE_OK && tlen > 0U) {
    std::string tstr(tbuf, tlen < sizeof(tbuf) - 1U ? tlen : sizeof(tbuf) - 1U);
    for (char &c : tstr) {
      if (c == '\r' || c == '\n' || c == '\t') c = ' ';
    }
    GtkWidget *lbl_txt = gtk_label_new(tstr.c_str());
    gtk_widget_set_halign(lbl_txt, GTK_ALIGN_START);
    gtk_label_set_ellipsize(GTK_LABEL(lbl_txt), PANGO_ELLIPSIZE_END);
    gtk_label_set_max_width_chars(GTK_LABEL(lbl_txt), 95);
    ui::add_class(lbl_txt, "nb-result-text");
    gtk_box_pack_start(GTK_BOX(card), lbl_txt, FALSE, FALSE, 0);
  }

  /* Row 3: Metadata summary */
  std::string meta_line;
  if (nbase_foreach_meta(s.db, id, engine::meta_iter_cb, &meta_line) == NBASE_OK && !meta_line.empty()) {
    GtkWidget *lbl_meta = gtk_label_new(meta_line.c_str());
    gtk_widget_set_halign(lbl_meta, GTK_ALIGN_START);
    gtk_label_set_ellipsize(GTK_LABEL(lbl_meta), PANGO_ELLIPSIZE_END);
    gtk_label_set_max_width_chars(GTK_LABEL(lbl_meta), 95);
    ui::add_class(lbl_meta, "nb-result-meta");
    gtk_box_pack_start(GTK_BOX(card), lbl_meta, FALSE, FALSE, 0);
  } else {
    GtkWidget *lbl_meta = gtk_label_new("(no metadata) — double-click to inspect");
    gtk_widget_set_halign(lbl_meta, GTK_ALIGN_START);
    ui::add_class(lbl_meta, "nb-result-meta");
    gtk_box_pack_start(GTK_BOX(card), lbl_meta, FALSE, FALSE, 0);
  }

  gtk_list_box_insert(GTK_LIST_BOX(s.vec_list), card, -1);
}

inline void clear_list(State &s) {
  if (!s.vec_list) return;
  GList *children = gtk_container_get_children(GTK_CONTAINER(s.vec_list));
  for (GList *it = children; it != nullptr; it = it->next) {
    gtk_widget_destroy(GTK_WIDGET(it->data));
  }
  g_list_free(children);
  s.vec_ids.clear();
}

inline void update_placeholder(State &s, bool lookup_missing) {
  if (!s.vec_list) return;
  const auto ec = nbase_studio_cli::vectors_empty_state_copy(lookup_missing);
  gtk_list_box_set_placeholder(
      GTK_LIST_BOX(s.vec_list),
      ui::make_empty_state(ec.title, ec.description));
}

inline void refresh_list(State &s) {
  if (!s.db || !s.vec_list) return;
  clear_list(s);
  update_placeholder(s, false);

  nbase_stats_t st;
  std::memset(&st, 0, sizeof(st));
  if (nbase_stats(s.db, &st) != NBASE_OK) return;

  uint64_t ids[PAGE_SIZE] = {0};
  uint32_t count = 0U;
  uint64_t total = 0U;
  if (nbase_list_ids(s.db, s.vec_offset, PAGE_SIZE, ids, &count, &total) != NBASE_OK) {
    s.set_status("Failed to list vector IDs.");
    return;
  }
  s.vec_total = total;
  for (uint32_t i = 0U; i < count; i++) {
    add_vector_card(s, ids[i], st.dim);
    s.vec_ids.push_back(ids[i]);
  }
  gtk_widget_show_all(s.vec_list);

  char smsg[128];
  std::snprintf(smsg, sizeof(smsg), "Showing %u of %llu vector(s) (offset %llu). Double-click a card to inspect.",
                count, static_cast<unsigned long long>(total), static_cast<unsigned long long>(s.vec_offset));
  s.set_status(smsg);
}

inline void on_row_selected(GtkListBox *, GtkListBoxRow *row, gpointer data) {
  auto *s = static_cast<State *>(data);
  if (!row) return;
  int idx = gtk_list_box_row_get_index(row);
  if (idx >= 0 && static_cast<size_t>(idx) < s->vec_ids.size()) {
    char idbuf[32];
    std::snprintf(idbuf, sizeof(idbuf), "%llu", static_cast<unsigned long long>(s->vec_ids[static_cast<size_t>(idx)]));
    gtk_entry_set_text(GTK_ENTRY(s->vec_id_entry), idbuf);
  }
}

inline void on_row_activated(GtkListBox *, GtkListBoxRow *row, gpointer data) {
  auto *s = static_cast<State *>(data);
  if (!row) return;
  int idx = gtk_list_box_row_get_index(row);
  if (idx >= 0 && static_cast<size_t>(idx) < s->vec_ids.size()) {
    uint64_t id = s->vec_ids[static_cast<size_t>(idx)];
    ui::show_info_dialog(s->window, "nbase Studio - Vector Detail", build_detail_text(*s, id));
  }
}

inline void on_prev(GtkWidget *, gpointer data) {
  auto *s = static_cast<State *>(data);
  s->vec_offset = (s->vec_offset >= PAGE_SIZE) ? (s->vec_offset - PAGE_SIZE) : 0ULL;
  refresh_list(*s);
}

inline void on_next(GtkWidget *, gpointer data) {
  auto *s = static_cast<State *>(data);
  if (s->vec_offset + PAGE_SIZE < s->vec_total) s->vec_offset += PAGE_SIZE;
  refresh_list(*s);
}

inline void on_refresh(GtkWidget *, gpointer data) {
  refresh_list(*static_cast<State *>(data));
}

inline void on_lookup(GtkWidget *, gpointer data) {
  auto *s = static_cast<State *>(data);
  const char *txt = gtk_entry_get_text(GTK_ENTRY(s->vec_id_entry));
  if (!txt || !txt[0]) {
    refresh_list(*s);
    return;
  }
  uint64_t id = std::strtoull(txt, nullptr, 10);
  nbase_stats_t st;
  std::memset(&st, 0, sizeof(st));
  if (!s->db || nbase_stats(s->db, &st) != NBASE_OK) return;
  clear_list(*s);
  if (!nbase_contains(s->db, id)) {
    update_placeholder(*s, true);
    std::string miss = "Vector #" + std::to_string(id) + " not found.";
    s->set_status(miss.c_str(), "err");
    return;
  }
  update_placeholder(*s, false);
  add_vector_card(*s, id, st.dim);
  s->vec_ids.push_back(id);
  gtk_widget_show_all(s->vec_list);
  char smsg[96];
  std::snprintf(smsg, sizeof(smsg), "Found vector #%llu.", static_cast<unsigned long long>(id));
  s->set_status(smsg, "ok");
}

inline void on_copy(GtkWidget *, gpointer data) {
  auto *s = static_cast<State *>(data);
  const char *txt = gtk_entry_get_text(GTK_ENTRY(s->vec_id_entry));
  if (!txt || !txt[0]) {
    s->set_status("Select or enter a vector ID first.");
    return;
  }
  ui::copy_to_clipboard(build_detail_text(*s, std::strtoull(txt, nullptr, 10)));
  s->set_status("Copied vector details to clipboard.", "ok");
}

inline void on_delete(GtkWidget *, gpointer data) {
  auto *s = static_cast<State *>(data);
  if (!s->db) { s->set_status("Database handle is not initialized."); return; }
  const char *txt = gtk_entry_get_text(GTK_ENTRY(s->vec_id_entry));
  if (!txt || !txt[0]) {
    s->set_status("Select or enter a vector ID to delete.");
    return;
  }
  uint64_t vid = std::strtoull(txt, nullptr, 10);
  char prompt[128];
  std::snprintf(prompt, sizeof(prompt), "Delete vector #%llu permanently?", static_cast<unsigned long long>(vid));
  GtkWidget *dlg = gtk_message_dialog_new(
      GTK_WINDOW(s->window), GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING, GTK_BUTTONS_YES_NO, "%s", prompt);
  gint resp = gtk_dialog_run(GTK_DIALOG(dlg));
  gtk_widget_destroy(dlg);
  if (resp == GTK_RESPONSE_YES) {
    nbase_status_t st = nbase_delete(s->db, vid);
    if (st == NBASE_OK) {
      refresh_list(*s);
      s->set_status("Vector deleted.");
    } else {
      s->set_status(nbase_strerror(st));
    }
  }
}

inline GtkWidget *build(State &s) {
  GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
  GtkWidget *btn_prev = ui::make_button("Prev");
  GtkWidget *btn_next = ui::make_button("Next");
  GtkWidget *btn_ref = ui::make_button("Refresh");
  GtkWidget *btn_del = ui::make_button("Delete ID");
  g_signal_connect(btn_prev, "clicked", G_CALLBACK(on_prev), &s);
  g_signal_connect(btn_next, "clicked", G_CALLBACK(on_next), &s);
  g_signal_connect(btn_ref, "clicked", G_CALLBACK(on_refresh), &s);
  g_signal_connect(btn_del, "clicked", G_CALLBACK(on_delete), &s);
  gtk_box_pack_start(GTK_BOX(actions), btn_prev, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(actions), btn_next, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(actions), btn_ref, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(actions), btn_del, FALSE, FALSE, 0);

  GtkWidget *card = ui::make_card("VECTOR RECORDS (DEFAULT)", actions);

  GtkWidget *top_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
  s.vec_id_entry = gtk_entry_new();
  gtk_entry_set_placeholder_text(GTK_ENTRY(s.vec_id_entry), "Lookup by ID (uint64)…");
  ui::add_class(s.vec_id_entry, "nb-mono");
  GtkWidget *btn_lookup = ui::make_button("Find", true);
  GtkWidget *btn_copy = ui::make_button("Copy Detail");
  g_signal_connect(btn_lookup, "clicked", G_CALLBACK(on_lookup), &s);
  g_signal_connect(btn_copy, "clicked", G_CALLBACK(on_copy), &s);
  g_signal_connect(s.vec_id_entry, "activate", G_CALLBACK(on_lookup), &s);
  gtk_box_pack_start(GTK_BOX(top_row), s.vec_id_entry, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(top_row), btn_lookup, FALSE, FALSE, 0);
  gtk_box_pack_end(GTK_BOX(top_row), btn_copy, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(card), top_row, FALSE, FALSE, 0);

  GtkWidget *scroll = gtk_scrolled_window_new(nullptr, nullptr);
  gtk_widget_set_vexpand(scroll, TRUE);
  gtk_widget_set_size_request(scroll, -1, 240);
  s.vec_list = gtk_list_box_new();
  gtk_list_box_set_activate_on_single_click(GTK_LIST_BOX(s.vec_list), FALSE);
  update_placeholder(s, false);
  g_signal_connect(s.vec_list, "row-selected", G_CALLBACK(on_row_selected), &s);
  g_signal_connect(s.vec_list, "row-activated", G_CALLBACK(on_row_activated), &s);
  gtk_container_add(GTK_CONTAINER(scroll), s.vec_list);
  gtk_box_pack_start(GTK_BOX(card), scroll, TRUE, TRUE, 0);

  return card;
}

}  // namespace linux_studio::tabs::vectors

#endif  // !_WIN32
#endif  // NBASE_LINUX_STUDIO_VECTORS_TAB_HPP
