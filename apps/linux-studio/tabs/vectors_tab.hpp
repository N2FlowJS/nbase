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

static constexpr uint32_t PAGE_SIZE = 25U;

inline void inspect_id(State &s, uint64_t id) {
  if (!s.db || !s.vec_detail_view) return;
  nbase_stats_t st;
  std::memset(&st, 0, sizeof(st));
  if (nbase_stats(s.db, &st) != NBASE_OK) return;

  GtkTextBuffer *buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(s.vec_detail_view));
  if (!nbase_contains(s.db, id)) {
    std::string miss = "Vector #" + std::to_string(id) + " not found.";
    gtk_text_buffer_set_text(buf, miss.c_str(), -1);
    s.set_status(miss.c_str());
    return;
  }

  std::string out;
  char hdr[128];
  std::snprintf(hdr, sizeof(hdr), "ID:       #%llu\nDim:      %u\n",
                static_cast<unsigned long long>(id), st.dim);
  out += hdr;

  if (st.dim > 0U && st.dim <= 65536U) {
    std::vector<float> vec(st.dim, 0.0f);
    if (nbase_get(s.db, id, vec.data(), st.dim) == NBASE_OK) {
      out += "Vector:   [";
      uint32_t show = st.dim < 8U ? st.dim : 8U;
      for (uint32_t i = 0U; i < show; i++) {
        char fbuf[32];
        std::snprintf(fbuf, sizeof(fbuf), "%s%.4f", i == 0U ? "" : ", ", vec[i]);
        out += fbuf;
      }
      if (st.dim > show) out += ", ...";
      out += "]\n";
    }
  }

  char tbuf[2048] = {0};
  size_t tlen = 0U;
  if (nbase_get_text(s.db, id, tbuf, sizeof(tbuf) - 1U, &tlen) == NBASE_OK && tlen > 0U) {
    out += "\nText:\n";
    out.append(tbuf, tlen < sizeof(tbuf) - 1U ? tlen : sizeof(tbuf) - 1U);
    out += "\n";
  }

  std::string meta_line;
  if (nbase_foreach_meta(s.db, id, engine::meta_iter_cb, &meta_line) == NBASE_OK && !meta_line.empty()) {
    out += "\nMetadata:\n";
    out += meta_line;
    out += "\n";
  }

  gtk_text_buffer_set_text(buf, out.c_str(), -1);
  char idbuf[32];
  std::snprintf(idbuf, sizeof(idbuf), "%llu", static_cast<unsigned long long>(id));
  gtk_entry_set_text(GTK_ENTRY(s.vec_id_entry), idbuf);
  char smsg[96];
  std::snprintf(smsg, sizeof(smsg), "Loaded vector #%llu.", static_cast<unsigned long long>(id));
  s.set_status(smsg);
}

inline void refresh_list(State &s) {
  if (!s.db || !s.vec_list) return;
  GList *children = gtk_container_get_children(GTK_CONTAINER(s.vec_list));
  for (GList *it = children; it != nullptr; it = it->next) {
    gtk_widget_destroy(GTK_WIDGET(it->data));
  }
  g_list_free(children);
  s.vec_ids.clear();

  uint64_t ids[PAGE_SIZE] = {0};
  uint32_t count = 0U;
  uint64_t total = 0U;
  if (nbase_list_ids(s.db, s.vec_offset, PAGE_SIZE, ids, &count, &total) != NBASE_OK) {
    s.set_status("Failed to list vector IDs.");
    return;
  }
  s.vec_total = total;
  for (uint32_t i = 0U; i < count; i++) {
    char row[48];
    std::snprintf(row, sizeof(row), "%llu", static_cast<unsigned long long>(ids[i]));
    GtkWidget *lbl = gtk_label_new(row);
    gtk_widget_set_halign(lbl, GTK_ALIGN_START);
    gtk_widget_set_margin_start(lbl, 8);
    gtk_widget_set_margin_top(lbl, 4);
    gtk_widget_set_margin_bottom(lbl, 4);
    ui::add_class(lbl, "nb-mono");
    gtk_list_box_insert(GTK_LIST_BOX(s.vec_list), lbl, -1);
    s.vec_ids.push_back(ids[i]);
  }
  gtk_widget_show_all(s.vec_list);

  char smsg[128];
  std::snprintf(smsg, sizeof(smsg), "Showing %u IDs (offset %llu / total %llu).",
                count, static_cast<unsigned long long>(s.vec_offset),
                static_cast<unsigned long long>(total));
  s.set_status(smsg);
}

inline void on_row_selected(GtkListBox *, GtkListBoxRow *row, gpointer data) {
  auto *s = static_cast<State *>(data);
  if (!row) return;
  int idx = gtk_list_box_row_get_index(row);
  if (idx >= 0 && static_cast<size_t>(idx) < s->vec_ids.size()) {
    inspect_id(*s, s->vec_ids[static_cast<size_t>(idx)]);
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
    s->set_status("Enter a uint64 vector ID to look up.");
    return;
  }
  inspect_id(*s, std::strtoull(txt, nullptr, 10));
}

inline void on_copy(GtkWidget *, gpointer data) {
  auto *s = static_cast<State *>(data);
  GtkTextBuffer *buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(s->vec_detail_view));
  GtkTextIter start, end;
  gtk_text_buffer_get_bounds(buf, &start, &end);
  gchar *text = gtk_text_buffer_get_text(buf, &start, &end, FALSE);
  if (text) {
    ui::copy_to_clipboard(text);
    g_free(text);
    s->set_status("Copied vector details to clipboard.");
  }
}

inline void on_delete(GtkWidget *, gpointer data) {
  auto *s = static_cast<State *>(data);
  if (!s->db) { s->set_status("Database handle is not initialized."); return; }
  const char *txt = gtk_entry_get_text(GTK_ENTRY(s->vec_id_entry));
  if (!txt || !txt[0]) {
    s->set_status("Enter or select a vector ID to delete.");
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
      gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(s->vec_detail_view)), "", -1);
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

  GtkWidget *card = ui::make_card("VECTOR BROWSER (DEFAULT)", actions);

  GtkWidget *top_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
  s.vec_id_entry = gtk_entry_new();
  gtk_entry_set_placeholder_text(GTK_ENTRY(s.vec_id_entry), "Vector ID (uint64)");
  ui::add_class(s.vec_id_entry, "nb-mono");
  GtkWidget *btn_lookup = ui::make_button("Lookup ID", true);
  GtkWidget *btn_copy = ui::make_button("Copy Detail");
  g_signal_connect(btn_lookup, "clicked", G_CALLBACK(on_lookup), &s);
  g_signal_connect(btn_copy, "clicked", G_CALLBACK(on_copy), &s);
  g_signal_connect(s.vec_id_entry, "activate", G_CALLBACK(on_lookup), &s);
  gtk_box_pack_start(GTK_BOX(top_row), s.vec_id_entry, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(top_row), btn_lookup, FALSE, FALSE, 0);
  gtk_box_pack_end(GTK_BOX(top_row), btn_copy, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(card), top_row, FALSE, FALSE, 0);

  GtkWidget *split = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
  gtk_widget_set_vexpand(split, TRUE);

  GtkWidget *sc_left = gtk_scrolled_window_new(nullptr, nullptr);
  gtk_widget_set_size_request(sc_left, 220, 210);
  s.vec_list = gtk_list_box_new();
  g_signal_connect(s.vec_list, "row-selected", G_CALLBACK(on_row_selected), &s);
  gtk_container_add(GTK_CONTAINER(sc_left), s.vec_list);
  gtk_box_pack_start(GTK_BOX(split), sc_left, FALSE, FALSE, 0);

  GtkWidget *sc_right = gtk_scrolled_window_new(nullptr, nullptr);
  gtk_widget_set_hexpand(sc_right, TRUE);
  s.vec_detail_view = gtk_text_view_new();
  gtk_text_view_set_editable(GTK_TEXT_VIEW(s.vec_detail_view), FALSE);
  gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(s.vec_detail_view), GTK_WRAP_WORD_CHAR);
  gtk_text_view_set_left_margin(GTK_TEXT_VIEW(s.vec_detail_view), 10);
  gtk_text_view_set_top_margin(GTK_TEXT_VIEW(s.vec_detail_view), 8);
  ui::add_class(s.vec_detail_view, "nb-mono");
  gtk_container_add(GTK_CONTAINER(sc_right), s.vec_detail_view);
  gtk_box_pack_start(GTK_BOX(split), sc_right, TRUE, TRUE, 0);

  gtk_box_pack_start(GTK_BOX(card), split, TRUE, TRUE, 0);
  return card;
}

}  // namespace linux_studio::tabs::vectors

#endif  // !_WIN32
#endif  // NBASE_LINUX_STUDIO_VECTORS_TAB_HPP
