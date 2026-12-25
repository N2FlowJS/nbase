#ifndef NBASE_LINUX_STUDIO_CONFIG_TAB_HPP
#define NBASE_LINUX_STUDIO_CONFIG_TAB_HPP

#ifndef _WIN32

#include <string>

#include "components/ui.hpp"
#include "lib/engine.hpp"
#include "state.hpp"

namespace linux_studio::tabs::config {

inline void on_toggle_show(GtkWidget *, gpointer data) {
  auto *s = static_cast<State *>(data);
  s->show_token = !s->show_token;
  gtk_entry_set_visibility(GTK_ENTRY(s->cfg_token_entry), s->show_token ? TRUE : FALSE);
  gtk_button_set_label(GTK_BUTTON(s->cfg_show_btn), s->show_token ? "Hide" : "Show");
}

inline void on_generate(GtkWidget *, gpointer data) {
  auto *s = static_cast<State *>(data);
  s->api_token = engine::generate_token();
  gtk_entry_set_text(GTK_ENTRY(s->cfg_token_entry), s->api_token.c_str());
  s->set_status("Generated new random API token (copy or save to nbase.env).");
}

inline void on_copy_token(GtkWidget *, gpointer data) {
  auto *s = static_cast<State *>(data);
  const char *tok = gtk_entry_get_text(GTK_ENTRY(s->cfg_token_entry));
  ui::copy_to_clipboard(tok ? tok : "");
  s->set_status("Copied API token to clipboard.");
}

inline void on_copy_curl(GtkWidget *, gpointer data) {
  auto *s = static_cast<State *>(data);
  const char *tok = gtk_entry_get_text(GTK_ENTRY(s->cfg_token_entry));
  std::string cmd = (tok && tok[0])
                        ? (std::string("curl -sS -H \"Authorization: Bearer ") + tok + "\" " + s->url + "/stats")
                        : (std::string("curl -sS ") + s->url + "/health");
  ui::copy_to_clipboard(cmd);
  s->set_status("Copied cURL command to clipboard.");
}

inline void on_save_env(GtkWidget *, gpointer data) {
  engine::save_env_file(*static_cast<State *>(data));
}

inline void on_copy_url(GtkWidget *, gpointer data) {
  auto *s = static_cast<State *>(data);
  ui::copy_to_clipboard(s->url);
  s->set_status("Copied local endpoint URL to clipboard.");
}

inline void on_open_data(GtkWidget *, gpointer data) {
  auto *s = static_cast<State *>(data);
  ui::open_url(s->data_dir);
  s->set_status("Opened data directory.");
}

inline GtkWidget *build(State &s) {
  GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);

  /* Card 1: Token & Secret */
  GtkWidget *t_actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
  GtkWidget *btn_curl = ui::make_button("Copy cURL");
  GtkWidget *btn_save = ui::make_button("Save .env", true);
  g_signal_connect(btn_curl, "clicked", G_CALLBACK(on_copy_curl), &s);
  g_signal_connect(btn_save, "clicked", G_CALLBACK(on_save_env), &s);
  gtk_box_pack_start(GTK_BOX(t_actions), btn_curl, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(t_actions), btn_save, FALSE, FALSE, 0);

  GtkWidget *card1 = ui::make_card("TOKEN & SECRET", t_actions);
  GtkWidget *lbl_tok = gtk_label_new("NBASE_API_KEY (Bearer Token)");
  gtk_widget_set_halign(lbl_tok, GTK_ALIGN_START);
  ui::add_class(lbl_tok, "nb-kv-label");
  gtk_box_pack_start(GTK_BOX(card1), lbl_tok, FALSE, FALSE, 0);

  GtkWidget *tok_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
  s.cfg_token_entry = gtk_entry_new();
  gtk_entry_set_visibility(GTK_ENTRY(s.cfg_token_entry), FALSE);
  ui::add_class(s.cfg_token_entry, "nb-mono");
  s.cfg_show_btn = ui::make_button("Show");
  GtkWidget *btn_gen = ui::make_button("Generate");
  GtkWidget *btn_cp = ui::make_button("Copy");
  g_signal_connect(s.cfg_show_btn, "clicked", G_CALLBACK(on_toggle_show), &s);
  g_signal_connect(btn_gen, "clicked", G_CALLBACK(on_generate), &s);
  g_signal_connect(btn_cp, "clicked", G_CALLBACK(on_copy_token), &s);
  gtk_box_pack_start(GTK_BOX(tok_row), s.cfg_token_entry, TRUE, TRUE, 0);
  gtk_box_pack_start(GTK_BOX(tok_row), s.cfg_show_btn, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(tok_row), btn_gen, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(tok_row), btn_cp, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(card1), tok_row, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(page), card1, FALSE, FALSE, 0);

  /* Card 2: Server & Storage */
  GtkWidget *card2 = ui::make_card("SERVER & STORAGE");
  GtkWidget *lbl_u = gtk_label_new("HTTP Endpoint");
  gtk_widget_set_halign(lbl_u, GTK_ALIGN_START);
  ui::add_class(lbl_u, "nb-kv-label");
  gtk_box_pack_start(GTK_BOX(card2), lbl_u, FALSE, FALSE, 0);

  GtkWidget *u_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
  s.cfg_url_entry = gtk_entry_new();
  gtk_editable_set_editable(GTK_EDITABLE(s.cfg_url_entry), FALSE);
  gtk_entry_set_text(GTK_ENTRY(s.cfg_url_entry), s.url.c_str());
  ui::add_class(s.cfg_url_entry, "nb-mono");
  GtkWidget *btn_cpu = ui::make_button("Copy URL");
  g_signal_connect(btn_cpu, "clicked", G_CALLBACK(on_copy_url), &s);
  gtk_box_pack_start(GTK_BOX(u_row), s.cfg_url_entry, TRUE, TRUE, 0);
  gtk_box_pack_start(GTK_BOX(u_row), btn_cpu, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(card2), u_row, FALSE, FALSE, 0);

  GtkWidget *lbl_d = gtk_label_new("Data Directory");
  gtk_widget_set_halign(lbl_d, GTK_ALIGN_START);
  ui::add_class(lbl_d, "nb-kv-label");
  gtk_box_pack_start(GTK_BOX(card2), lbl_d, FALSE, FALSE, 0);

  GtkWidget *d_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
  s.cfg_data_entry = gtk_entry_new();
  gtk_editable_set_editable(GTK_EDITABLE(s.cfg_data_entry), FALSE);
  gtk_entry_set_text(GTK_ENTRY(s.cfg_data_entry), s.data_dir.c_str());
  ui::add_class(s.cfg_data_entry, "nb-mono");
  GtkWidget *btn_open = ui::make_button("Open Folder");
  g_signal_connect(btn_open, "clicked", G_CALLBACK(on_open_data), &s);
  gtk_box_pack_start(GTK_BOX(d_row), s.cfg_data_entry, TRUE, TRUE, 0);
  gtk_box_pack_start(GTK_BOX(d_row), btn_open, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(card2), d_row, FALSE, FALSE, 0);

  gtk_box_pack_start(GTK_BOX(page), card2, FALSE, FALSE, 0);
  return page;
}

}  // namespace linux_studio::tabs::config

#endif  // !_WIN32
#endif  // NBASE_LINUX_STUDIO_CONFIG_TAB_HPP
