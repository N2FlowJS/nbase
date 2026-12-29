#ifndef NBASE_LINUX_STUDIO_SEARCH_TAB_HPP
#define NBASE_LINUX_STUDIO_SEARCH_TAB_HPP

#ifndef _WIN32

#include <cstdio>
#include <cstdlib>
#include <string>

#include "../../studio_cli.hpp"
#include "components/ui.hpp"
#include "lib/engine.hpp"
#include "state.hpp"

namespace linux_studio::tabs::search {

inline std::string format_item(const SearchResultItem &item) {
  char hdr[128];
  std::snprintf(hdr, sizeof(hdr), "#%llu   |   score: %.5f\n",
                static_cast<unsigned long long>(item.id), item.score);
  std::string out = hdr;
  if (!item.text.empty()) {
    out += item.text;
    out += "\n";
  }
  if (!item.meta.empty()) {
    out += "Metadata: ";
    out += item.meta;
    out += "\n";
  }
  return out;
}

inline void clear_list(State &s) {
  if (!s.srch_list) return;
  GList *children = gtk_container_get_children(GTK_CONTAINER(s.srch_list));
  for (GList *it = children; it != nullptr; it = it->next) {
    gtk_widget_destroy(GTK_WIDGET(it->data));
  }
  g_list_free(children);
}

inline void update_placeholder(State &s, bool has_query) {
  if (!s.srch_list) return;
  const auto ec = nbase_studio_cli::search_empty_state_copy(has_query);
  gtk_list_box_set_placeholder(
      GTK_LIST_BOX(s.srch_list),
      ui::make_empty_state(ec.title, ec.description));
}

inline void add_result_card(State &s, const SearchResultItem &item) {
  GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
  ui::add_class(card, "nb-result-card");

  /* Row 1: #ID left + score badge right */
  GtkWidget *top = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
  char id_buf[48];
  std::snprintf(id_buf, sizeof(id_buf), "#%llu", static_cast<unsigned long long>(item.id));
  GtkWidget *lbl_id = gtk_label_new(id_buf);
  gtk_widget_set_halign(lbl_id, GTK_ALIGN_START);
  ui::add_class(lbl_id, "nb-result-id");

  char score_buf[48];
  std::snprintf(score_buf, sizeof(score_buf), "score: %.5f", item.score);
  GtkWidget *lbl_score = gtk_label_new(score_buf);
  ui::add_class(lbl_score, "nb-score-badge");

  gtk_box_pack_start(GTK_BOX(top), lbl_id, TRUE, TRUE, 0);
  gtk_box_pack_end(GTK_BOX(top), lbl_score, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(card), top, FALSE, FALSE, 0);

  /* Row 2: text preview (ellipsized cleanly, never overflows) */
  if (!item.text.empty()) {
    GtkWidget *lbl_txt = gtk_label_new(item.text.c_str());
    gtk_widget_set_halign(lbl_txt, GTK_ALIGN_START);
    gtk_label_set_ellipsize(GTK_LABEL(lbl_txt), PANGO_ELLIPSIZE_END);
    gtk_label_set_max_width_chars(GTK_LABEL(lbl_txt), 95);
    ui::add_class(lbl_txt, "nb-result-text");
    gtk_box_pack_start(GTK_BOX(card), lbl_txt, FALSE, FALSE, 0);
  }

  /* Row 3: metadata summary */
  const char *meta_str = item.meta.empty() ? "(no metadata) — double-click to inspect" : item.meta.c_str();
  GtkWidget *lbl_meta = gtk_label_new(meta_str);
  gtk_widget_set_halign(lbl_meta, GTK_ALIGN_START);
  gtk_label_set_ellipsize(GTK_LABEL(lbl_meta), PANGO_ELLIPSIZE_END);
  gtk_label_set_max_width_chars(GTK_LABEL(lbl_meta), 95);
  ui::add_class(lbl_meta, "nb-result-meta");
  gtk_box_pack_start(GTK_BOX(card), lbl_meta, FALSE, FALSE, 0);

  gtk_list_box_insert(GTK_LIST_BOX(s.srch_list), card, -1);
}

inline void on_row_activated(GtkListBox *, GtkListBoxRow *row, gpointer data) {
  auto *s = static_cast<State *>(data);
  if (!row) return;
  int idx = gtk_list_box_row_get_index(row);
  if (idx >= 0 && static_cast<size_t>(idx) < s->srch_items.size()) {
    ui::show_info_dialog(s->window, "nbase Studio - Search Result",
                         format_item(s->srch_items[static_cast<size_t>(idx)]));
  }
}

inline void on_clear(GtkWidget *, gpointer data) {
  auto *s = static_cast<State *>(data);
  gtk_entry_set_text(GTK_ENTRY(s->srch_query_entry), "");
  s->srch_items.clear();
  clear_list(*s);
  update_placeholder(*s, false);
  gtk_label_set_text(GTK_LABEL(s->srch_count_lbl), "0 RESULTS");
  s->set_status("Search cleared.", "neutral");
}

inline void on_copy(GtkWidget *, gpointer data) {
  auto *s = static_cast<State *>(data);
  std::string all;
  for (const auto &item : s->srch_items) {
    all += format_item(item);
    all += "--------------------------------------------------------------------------\n";
  }
  ui::copy_to_clipboard(all);
  s->set_status("Copied search results to clipboard.");
}

inline void on_run(GtkWidget *, gpointer data) {
  auto *s = static_cast<State *>(data);
  if (!s->db) { s->set_status("Database handle is not initialized.", "err"); return; }
  const char *query = gtk_entry_get_text(GTK_ENTRY(s->srch_query_entry));
  const char *kbuf = gtk_entry_get_text(GTK_ENTRY(s->srch_k_entry));
  uint32_t k = static_cast<uint32_t>(std::strtoul(kbuf ? kbuf : "10", nullptr, 10));
  if (k == 0U || k > 100U) k = 10U;

  int mode = s->srch_mode_combo ? gtk_combo_box_get_active(GTK_COMBO_BOX(s->srch_mode_combo)) : 0;
  int ridx = s->srch_rerank_combo ? gtk_combo_box_get_active(GTK_COMBO_BOX(s->srch_rerank_combo)) : 0;
  bool rerank_mmr = (ridx == 1);
  std::vector<float> qvec;
  if (mode == 1 || mode == 2) {
    int eidx = s->srch_emb_combo ? gtk_combo_box_get_active(GTK_COMBO_BOX(s->srch_emb_combo)) - 1 : -1;
    if (eidx < 0 || static_cast<size_t>(eidx) >= s->emb_models.size()) {
      s->set_status("Select a saved embedding model (configure under Configuration tab).", "err");
      return;
    }
    double ms = 0.0;
    std::string err;
    if (!studio_emb::fetch_embedding(s->emb_models[static_cast<size_t>(eidx)], query ? query : "", qvec, ms, err)) {
      s->set_status(err.empty() ? "Embedding failed." : err.c_str(), "err");
      return;
    }
  }

  std::vector<nbase_scored_id_t> results;
  std::string serr;
  bool ok = nbase_studio_cli::run_studio_search(
      s->db,
      mode,
      query ? query : "",
      qvec.empty() ? nullptr : qvec.data(),
      static_cast<uint32_t>(qvec.size()),
      k,
      rerank_mmr,
      0.5f,
      results,
      serr);
  s->srch_items.clear();
  clear_list(*s);
  update_placeholder(*s, true);
  if (!ok) {
    s->set_status(serr.empty() ? "Search failed." : serr.c_str(), "err");
    return;
  }

  uint32_t count = static_cast<uint32_t>(results.size());
  for (uint32_t i = 0U; i < count; i++) {
    SearchResultItem item;
    item.id = results[i].id;
    item.score = results[i].score;

    char tbuf[1024] = {0};
    size_t tlen = 0U;
    if (nbase_get_text(s->db, results[i].id, tbuf, sizeof(tbuf) - 1U, &tlen) == NBASE_OK && tlen > 0U) {
      item.text.assign(tbuf, tlen < sizeof(tbuf) - 1U ? tlen : sizeof(tbuf) - 1U);
      for (char &c : item.text) {
        if (c == '\r' || c == '\n' || c == '\t') c = ' ';
      }
    }

    std::string meta_line;
    if (nbase_foreach_meta(s->db, results[i].id, engine::meta_iter_cb, &meta_line) == NBASE_OK && !meta_line.empty()) {
      item.meta = std::move(meta_line);
    }
    add_result_card(*s, item);
    s->srch_items.push_back(std::move(item));
  }
  gtk_widget_show_all(s->srch_list);

  char cnt[48];
  std::snprintf(cnt, sizeof(cnt), "%u RESULTS", static_cast<unsigned int>(count));
  gtk_label_set_text(GTK_LABEL(s->srch_count_lbl), cnt);

  const char *mode_name = (mode == 2) ? "Hybrid" : ((mode == 1) ? "Vector" : "BM25");
  char smsg[144];
  std::snprintf(smsg, sizeof(smsg), "%s search%s returned %u result(s). Click/Enter or double-click a card to inspect.",
                mode_name, rerank_mmr ? " (MMR diversity)" : "", static_cast<unsigned int>(count));
  s->set_status(smsg, count > 0U ? "ok" : "neutral");
}

inline GtkWidget *build(State &s) {
  GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
  s.srch_count_lbl = gtk_label_new("0 RESULTS");
  ui::add_class(s.srch_count_lbl, "nb-kv-label");
  GtkWidget *btn_clear = ui::make_button("Clear");
  GtkWidget *btn_copy = ui::make_button("Copy Results");
  g_signal_connect(btn_clear, "clicked", G_CALLBACK(on_clear), &s);
  g_signal_connect(btn_copy, "clicked", G_CALLBACK(on_copy), &s);
  gtk_box_pack_start(GTK_BOX(actions), s.srch_count_lbl, FALSE, FALSE, 6);
  gtk_box_pack_start(GTK_BOX(actions), btn_clear, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(actions), btn_copy, FALSE, FALSE, 0);

  GtkWidget *card = ui::make_card("BM25 FULL-TEXT QUERY", actions);

  GtkWidget *mrow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
  s.srch_mode_combo = gtk_combo_box_text_new();
  gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(s.srch_mode_combo), "BM25 Text");
  gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(s.srch_mode_combo), "Vector (Embed)");
  gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(s.srch_mode_combo), "Hybrid (RRF)");
  gtk_combo_box_set_active(GTK_COMBO_BOX(s.srch_mode_combo), 0);
  s.srch_emb_combo = gtk_combo_box_text_new();
  gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(s.srch_emb_combo), "(Select model)");
  gtk_combo_box_set_active(GTK_COMBO_BOX(s.srch_emb_combo), 0);
  s.srch_rerank_combo = gtk_combo_box_text_new();
  gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(s.srch_rerank_combo), "Standard");
  gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(s.srch_rerank_combo), "Diversity (MMR)");
  gtk_combo_box_set_active(GTK_COMBO_BOX(s.srch_rerank_combo), 0);
  gtk_box_pack_start(GTK_BOX(mrow), gtk_label_new("Mode:"), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(mrow), s.srch_mode_combo, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(mrow), gtk_label_new("Model:"), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(mrow), s.srch_emb_combo, TRUE, TRUE, 0);
  gtk_box_pack_start(GTK_BOX(mrow), gtk_label_new("Rerank:"), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(mrow), s.srch_rerank_combo, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(card), mrow, FALSE, FALSE, 0);

  GtkWidget *qrow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
  s.srch_query_entry = gtk_entry_new();
  gtk_entry_set_placeholder_text(GTK_ENTRY(s.srch_query_entry), "Enter BM25 full-text query...");
  s.srch_k_entry = gtk_entry_new();
  gtk_entry_set_text(GTK_ENTRY(s.srch_k_entry), "10");
  gtk_widget_set_size_request(s.srch_k_entry, 58, -1);
  ui::add_class(s.srch_k_entry, "nb-mono");
  GtkWidget *btn_run = ui::make_button("Run Search", true);
  g_signal_connect(btn_run, "clicked", G_CALLBACK(on_run), &s);
  g_signal_connect(s.srch_query_entry, "activate", G_CALLBACK(on_run), &s);
  gtk_box_pack_start(GTK_BOX(qrow), s.srch_query_entry, TRUE, TRUE, 0);
  gtk_box_pack_start(GTK_BOX(qrow), gtk_label_new("Top K:"), FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(qrow), s.srch_k_entry, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(qrow), btn_run, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(card), qrow, FALSE, FALSE, 0);

  GtkWidget *scroll = gtk_scrolled_window_new(nullptr, nullptr);
  gtk_widget_set_vexpand(scroll, TRUE);
  gtk_widget_set_size_request(scroll, -1, 210);
  s.srch_list = gtk_list_box_new();
  gtk_list_box_set_activate_on_single_click(GTK_LIST_BOX(s.srch_list), FALSE);
  update_placeholder(s, false);
  g_signal_connect(s.srch_list, "row-activated", G_CALLBACK(on_row_activated), &s);
  gtk_container_add(GTK_CONTAINER(scroll), s.srch_list);
  gtk_box_pack_start(GTK_BOX(card), scroll, TRUE, TRUE, 0);

  return card;
}

}  // namespace linux_studio::tabs::search

#endif  // !_WIN32
#endif  // NBASE_LINUX_STUDIO_SEARCH_TAB_HPP
