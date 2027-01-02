#ifndef NBASE_LINUX_STUDIO_CONFIG_TAB_HPP
#define NBASE_LINUX_STUDIO_CONFIG_TAB_HPP

#ifndef _WIN32

#include <cstdio>
#include <cstdlib>
#include <string>

#include "agent_mcp_installer.h"
#include "components/ui.hpp"
#include "lib/engine.hpp"
#include "state.hpp"

namespace linux_studio::tabs::config {

inline void refresh_emb_combos(State &s) {
  auto refill = [&](GtkWidget *combo, bool keep_first_none) {
    if (!combo) return;
    int prev = gtk_combo_box_get_active(GTK_COMBO_BOX(combo));
    gtk_combo_box_text_remove_all(GTK_COMBO_BOX_TEXT(combo));
    if (keep_first_none) {
      gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(combo), "(Select model)");
    }
    for (const auto &m : s.emb_models) {
      std::string label = m.name + " (" + m.model + ")";
      gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(combo), label.c_str());
    }
    if (keep_first_none) {
      if (prev >= 0 && static_cast<size_t>(prev) <= s.emb_models.size()) {
        gtk_combo_box_set_active(GTK_COMBO_BOX(combo), prev);
      } else {
        gtk_combo_box_set_active(GTK_COMBO_BOX(combo), s.emb_models.empty() ? 0 : 1);
      }
    } else if (!s.emb_models.empty()) {
      gtk_combo_box_set_active(GTK_COMBO_BOX(combo),
                               (prev >= 0 && static_cast<size_t>(prev) < s.emb_models.size()) ? prev : 0);
    }
  };
  refill(s.cfg_emb_combo, false);
  refill(s.srch_emb_combo, true);
}

inline void refresh_curl_preview(State &s) {
  const char *tok = s.cfg_token_entry ? gtk_entry_get_text(GTK_ENTRY(s.cfg_token_entry)) : "";
  const std::string cmd = nbase_studio_cli::build_curl_quickstart(s.url, tok ? tok : "");
  if (s.cfg_curl_tv) {
    gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(s.cfg_curl_tv)), cmd.c_str(), -1);
  }
  if (s.cfg_copy_curl_btn) {
    ui::set_copy_button_text(s.cfg_copy_curl_btn, cmd.c_str());
  }
  if (s.cfg_copy_tok_btn) {
    ui::set_copy_button_text(s.cfg_copy_tok_btn, tok ? tok : "");
  }
}

inline void on_token_changed(GtkEditable *, gpointer data) {
  auto *s = static_cast<State *>(data);
  if (s) refresh_curl_preview(*s);
}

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
  refresh_curl_preview(*s);
  s->set_status("Generated new random API token (copy or save to nbase.env).", "ok");
}

inline void on_copy_token(GtkWidget *, gpointer data) {
  auto *s = static_cast<State *>(data);
  if (s) s->set_status("Copied API token to clipboard.", "ok");
}

inline void on_copy_curl(GtkWidget *, gpointer data) {
  auto *s = static_cast<State *>(data);
  if (s) s->set_status("Copied cURL command to clipboard.", "ok");
}

inline void on_save_env(GtkWidget *, gpointer data) {
  engine::save_env_file(*static_cast<State *>(data));
}

inline void on_copy_url(GtkWidget *, gpointer data) {
  auto *s = static_cast<State *>(data);
  if (s) s->set_status("Copied local endpoint URL to clipboard.", "ok");
}

inline void on_open_data(GtkWidget *, gpointer data) {
  auto *s = static_cast<State *>(data);
  if (ui::open_dir(s->data_dir)) {
    s->set_status("Opened data directory.");
  } else {
    s->set_status("Data directory not found.");
  }
}

inline void apply_mcp_config(State *s, const char *agent) {
  nbase_mcp_install_result_t r;
  if (nbase_mcp_install_for_agent(agent, s->url.c_str(), nullptr, &r)) {
    s->set_status(r.message);
  } else {
    s->set_status(r.message[0] ? r.message : "Failed to install MCP config.");
  }
}

inline void on_mcp_vscode(GtkWidget *, gpointer d) { apply_mcp_config(static_cast<State *>(d), "vscode"); }
inline void on_mcp_antigravity(GtkWidget *, gpointer d) { apply_mcp_config(static_cast<State *>(d), "antigravity"); }
inline void on_mcp_claude(GtkWidget *, gpointer d) { apply_mcp_config(static_cast<State *>(d), "claude"); }
inline void on_mcp_codex(GtkWidget *, gpointer d) { apply_mcp_config(static_cast<State *>(d), "codex"); }
inline void on_mcp_opencode(GtkWidget *, gpointer d) { apply_mcp_config(static_cast<State *>(d), "opencode"); }
inline void on_mcp_all(GtkWidget *, gpointer d) {
  auto *s = static_cast<State *>(d);
  static const char *const k_all[] = {"vscode", "antigravity", "claude", "cursor", "codex", "opencode"};
  int ok_count = 0;
  for (const char *a : k_all) {
    nbase_mcp_install_result_t r;
    if (nbase_mcp_install_for_agent(a, s->url.c_str(), nullptr, &r)) ok_count++;
  }
  char msg[128];
  std::snprintf(msg, sizeof(msg), "Installed nbase MCP into %d/%zu coding agents (.bak backups saved).",
                ok_count, sizeof(k_all) / sizeof(k_all[0]));
  s->set_status(msg);
}

inline void on_emb_selected(GtkComboBox *combo, gpointer data) {
  auto *s = static_cast<State *>(data);
  int idx = gtk_combo_box_get_active(combo);
  if (idx < 0 || static_cast<size_t>(idx) >= s->emb_models.size()) return;
  const auto &m = s->emb_models[static_cast<size_t>(idx)];
  gtk_entry_set_text(GTK_ENTRY(s->cfg_emb_name), m.name.c_str());
  gtk_entry_set_text(GTK_ENTRY(s->cfg_emb_url), m.base_url.c_str());
  gtk_entry_set_text(GTK_ENTRY(s->cfg_emb_model), m.model.c_str());
  gtk_entry_set_text(GTK_ENTRY(s->cfg_emb_key), m.api_key.c_str());
  gtk_entry_set_text(GTK_ENTRY(s->cfg_emb_dim), m.dimensions ? std::to_string(m.dimensions).c_str() : "");
}

inline void on_emb_save(GtkWidget *, gpointer data) {
  auto *s = static_cast<State *>(data);
  studio_emb::ModelConfig m;
  m.name = gtk_entry_get_text(GTK_ENTRY(s->cfg_emb_name));
  m.base_url = gtk_entry_get_text(GTK_ENTRY(s->cfg_emb_url));
  m.model = gtk_entry_get_text(GTK_ENTRY(s->cfg_emb_model));
  m.api_key = gtk_entry_get_text(GTK_ENTRY(s->cfg_emb_key));
  const char *ds = gtk_entry_get_text(GTK_ENTRY(s->cfg_emb_dim));
  m.dimensions = (ds && ds[0]) ? static_cast<uint32_t>(std::strtoul(ds, nullptr, 10)) : 0U;
  if (m.base_url.empty() || m.model.empty()) {
    s->set_status("Embedding server URL and model ID are required.");
    return;
  }
  if (m.name.empty()) m.name = m.model;
  bool updated = false;
  for (auto &existing : s->emb_models) {
    if (existing.name == m.name) {
      existing = m;
      updated = true;
      break;
    }
  }
  if (!updated) s->emb_models.push_back(m);
  studio_emb::save_models(s->data_dir, s->emb_models);
  refresh_emb_combos(*s);
  s->set_status(updated ? "Updated embedding model in embeddings.tsv." : "Saved new embedding model in embeddings.tsv.");
}

inline void on_emb_delete(GtkWidget *, gpointer data) {
  auto *s = static_cast<State *>(data);
  int idx = gtk_combo_box_get_active(GTK_COMBO_BOX(s->cfg_emb_combo));
  if (idx < 0 || static_cast<size_t>(idx) >= s->emb_models.size()) {
    s->set_status("Select a saved embedding model to delete.");
    return;
  }
  s->emb_models.erase(s->emb_models.begin() + idx);
  studio_emb::save_models(s->data_dir, s->emb_models);
  refresh_emb_combos(*s);
  s->set_status("Deleted embedding model.");
}

inline void on_emb_test(GtkWidget *, gpointer data) {
  auto *s = static_cast<State *>(data);
  studio_emb::ModelConfig m;
  m.name = gtk_entry_get_text(GTK_ENTRY(s->cfg_emb_name));
  m.base_url = gtk_entry_get_text(GTK_ENTRY(s->cfg_emb_url));
  m.model = gtk_entry_get_text(GTK_ENTRY(s->cfg_emb_model));
  m.api_key = gtk_entry_get_text(GTK_ENTRY(s->cfg_emb_key));
  const char *ds = gtk_entry_get_text(GTK_ENTRY(s->cfg_emb_dim));
  m.dimensions = (ds && ds[0]) ? static_cast<uint32_t>(std::strtoul(ds, nullptr, 10)) : 0U;
  std::vector<float> vec;
  double ms = 0.0;
  std::string err;
  if (studio_emb::fetch_embedding(m, "hello nbase", vec, ms, err)) {
    char msg[160];
    std::snprintf(msg, sizeof(msg), "Embedding test OK: %zu dims in %.0f ms.", vec.size(), ms);
    s->set_status(msg);
  } else {
    s->set_status(err.empty() ? "Embedding test failed." : err.c_str());
  }
}

inline GtkWidget *build(State &s) {
  GtkWidget *scroll = gtk_scrolled_window_new(nullptr, nullptr);
  gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);

  /* Card 1: Token & Secret */
  GtkWidget *t_actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
  const std::string init_curl = nbase_studio_cli::build_curl_quickstart(s.url, s.api_token);
  GtkWidget *btn_curl = ui::make_copy_button(init_curl.c_str(), "Copy cURL", "Copied!");
  s.cfg_copy_curl_btn = btn_curl;
  GtkWidget *btn_save = ui::make_button("Save .env", true);
  g_signal_connect(btn_curl, "clicked", G_CALLBACK(on_copy_curl), &s);
  g_signal_connect(btn_save, "clicked", G_CALLBACK(on_save_env), &s);
  gtk_box_pack_start(GTK_BOX(t_actions), btn_curl, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(t_actions), btn_save, FALSE, FALSE, 0);

  GtkWidget *card1 = ui::make_card("TOKEN & SECRET", t_actions);
  GtkWidget *tok_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
  s.cfg_token_entry = ui::make_input("NBASE_API_KEY (Bearer Token)", nullptr, true, true, true);
  s.cfg_show_btn = ui::make_button("Show");
  GtkWidget *btn_gen = ui::make_button("Generate");
  GtkWidget *btn_cp = ui::make_copy_button(s.api_token.c_str(), "Copy", "Copied!");
  s.cfg_copy_tok_btn = btn_cp;
  g_signal_connect(s.cfg_token_entry, "changed", G_CALLBACK(on_token_changed), &s);
  g_signal_connect(s.cfg_show_btn, "clicked", G_CALLBACK(on_toggle_show), &s);
  g_signal_connect(btn_gen, "clicked", G_CALLBACK(on_generate), &s);
  g_signal_connect(btn_cp, "clicked", G_CALLBACK(on_copy_token), &s);
  gtk_box_pack_start(GTK_BOX(tok_row), s.cfg_token_entry, TRUE, TRUE, 0);
  gtk_box_pack_start(GTK_BOX(tok_row), s.cfg_show_btn, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(tok_row), btn_gen, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(tok_row), btn_cp, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(card1), tok_row, FALSE, FALSE, 0);
  const auto tok_co = nbase_studio_cli::format_token_callout(!s.api_token.empty());
  gtk_box_pack_start(
      GTK_BOX(card1),
      ui::make_callout(tok_co.title.c_str(), tok_co.body.c_str(), tok_co.tone),
      FALSE, FALSE, 0);
  GtkWidget *curl_block = ui::make_code_block(
      "cURL Quickstart",
      nbase_studio_cli::build_curl_quickstart(s.url, s.api_token).c_str(),
      nullptr,
      &s.cfg_curl_tv);
  GtkWidget *curl_acc = ui::make_accordion(
      nbase_studio_cli::format_curl_accordion_copy(true, !s.api_token.empty()).gtk_title,
      curl_block,
      true);
  g_signal_connect(
      curl_acc,
      "notify::expanded",
      G_CALLBACK(+[](GObject *obj, GParamSpec *, gpointer data) {
        auto *st = static_cast<State *>(data);
        if (!st || !obj) return;
        const bool exp = gtk_expander_get_expanded(GTK_EXPANDER(obj)) != FALSE;
        st->set_status(exp ? "Expanded cURL Quickstart." : "Collapsed cURL Quickstart.", "neutral");
      }),
      &s);
  gtk_box_pack_start(GTK_BOX(card1), curl_acc, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(page), card1, FALSE, FALSE, 0);

  /* Card 2: Embedding Models */
  GtkWidget *e_actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
  GtkWidget *btn_etest = ui::make_button("Test");
  GtkWidget *btn_edel = ui::make_danger_button("Delete");
  GtkWidget *btn_esave = ui::make_button("Save Model", true);
  g_signal_connect(btn_etest, "clicked", G_CALLBACK(on_emb_test), &s);
  g_signal_connect(btn_edel, "clicked", G_CALLBACK(on_emb_delete), &s);
  g_signal_connect(btn_esave, "clicked", G_CALLBACK(on_emb_save), &s);
  gtk_box_pack_start(GTK_BOX(e_actions), btn_etest, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(e_actions), btn_edel, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(e_actions), btn_esave, FALSE, FALSE, 0);

  GtkWidget *card_emb = ui::make_card("EMBEDDING MODELS (OPENAI /embeddings)", e_actions);
  s.cfg_emb_combo = ui::make_select();
  g_signal_connect(s.cfg_emb_combo, "changed", G_CALLBACK(on_emb_selected), &s);
  gtk_box_pack_start(GTK_BOX(card_emb), s.cfg_emb_combo, FALSE, FALSE, 0);

  GtkWidget *erow1 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
  s.cfg_emb_name = ui::make_input("Name (e.g. Qwen3 Local)");
  s.cfg_emb_model = ui::make_input("Model ID (ai/qwen3-embedding)", nullptr, true, false, true);
  s.cfg_emb_dim = ui::make_input("Dim", nullptr, true, false, true);
  gtk_widget_set_size_request(s.cfg_emb_dim, 72, -1);
  gtk_box_pack_start(GTK_BOX(erow1), s.cfg_emb_name, TRUE, TRUE, 0);
  gtk_box_pack_start(GTK_BOX(erow1), s.cfg_emb_model, TRUE, TRUE, 0);
  gtk_box_pack_start(GTK_BOX(erow1), s.cfg_emb_dim, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(card_emb), erow1, FALSE, FALSE, 0);

  GtkWidget *erow2 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
  s.cfg_emb_url = ui::make_input(
      "http://127.0.0.1:12434/engines/llama.cpp/v1",
      "http://127.0.0.1:12434/engines/llama.cpp/v1",
      true, false, true);
  s.cfg_emb_key = ui::make_input("API Key (optional)", nullptr, true, true, true);
  gtk_box_pack_start(GTK_BOX(erow2), s.cfg_emb_url, TRUE, TRUE, 0);
  gtk_box_pack_start(GTK_BOX(erow2), s.cfg_emb_key, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(card_emb), erow2, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(page), card_emb, FALSE, FALSE, 0);

  /* Card 3: Server & Storage */
  GtkWidget *card2 = ui::make_card("SERVER & STORAGE");
  GtkWidget *u_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
  s.cfg_url_entry = ui::make_input(nullptr, s.url.c_str(), false, false, true);
  GtkWidget *btn_cpu = ui::make_copy_button(s.url.c_str(), "Copy URL", "Copied!");
  g_signal_connect(btn_cpu, "clicked", G_CALLBACK(on_copy_url), &s);
  gtk_box_pack_start(GTK_BOX(u_row), s.cfg_url_entry, TRUE, TRUE, 0);
  gtk_box_pack_start(GTK_BOX(u_row), btn_cpu, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(card2), u_row, FALSE, FALSE, 0);

  GtkWidget *d_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
  s.cfg_data_entry = ui::make_input(nullptr, s.data_dir.c_str(), false, false, true);
  GtkWidget *btn_open = ui::make_button("Open Folder");
  g_signal_connect(btn_open, "clicked", G_CALLBACK(on_open_data), &s);
  gtk_box_pack_start(GTK_BOX(d_row), s.cfg_data_entry, TRUE, TRUE, 0);
  gtk_box_pack_start(GTK_BOX(d_row), btn_open, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(card2), d_row, FALSE, FALSE, 0);

  gtk_box_pack_start(GTK_BOX(page), card2, FALSE, FALSE, 0);

  gtk_box_pack_start(
      GTK_BOX(page),
      ui::make_divider(nbase_studio_cli::studio_section_copy().mcp_setup_divider),
      FALSE, FALSE, 2);

  /* Card 4: Agent Memory & MCP Setup (Coding Agents) */
  GtkWidget *card_mcp = ui::make_card("AGENT MEMORY & MCP SETUP (32 TOOLS)");
  GtkWidget *mcp_hint = gtk_label_new("Click an agent to auto-install nbase MCP directly into its config file (with .bak backup).");
  ui::add_class(mcp_hint, "nb-muted");
  gtk_label_set_line_wrap(GTK_LABEL(mcp_hint), TRUE);
  gtk_label_set_xalign(GTK_LABEL(mcp_hint), 0.0f);
  gtk_box_pack_start(GTK_BOX(card_mcp), mcp_hint, FALSE, FALSE, 0);

  GtkWidget *mcp_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
  GtkWidget *b_all = ui::make_button("Apply All", true);
  GtkWidget *b_vsc = ui::make_button("VS Code");
  GtkWidget *b_ag = ui::make_button("Antigravity");
  GtkWidget *b_cl = ui::make_button("Claude");
  GtkWidget *b_cx = ui::make_button("Codex");
  GtkWidget *b_oc = ui::make_button("OpenCode");
  g_signal_connect(b_all, "clicked", G_CALLBACK(on_mcp_all), &s);
  g_signal_connect(b_vsc, "clicked", G_CALLBACK(on_mcp_vscode), &s);
  g_signal_connect(b_ag, "clicked", G_CALLBACK(on_mcp_antigravity), &s);
  g_signal_connect(b_cl, "clicked", G_CALLBACK(on_mcp_claude), &s);
  g_signal_connect(b_cx, "clicked", G_CALLBACK(on_mcp_codex), &s);
  g_signal_connect(b_oc, "clicked", G_CALLBACK(on_mcp_opencode), &s);
  gtk_box_pack_start(GTK_BOX(mcp_row), b_all, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(mcp_row), b_vsc, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(mcp_row), b_ag, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(mcp_row), b_cl, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(mcp_row), b_cx, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(mcp_row), b_oc, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(card_mcp), mcp_row, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(page), card_mcp, FALSE, FALSE, 0);

  gtk_container_add(GTK_CONTAINER(scroll), page);
  return scroll;
}

}  // namespace linux_studio::tabs::config

#endif  // !_WIN32
#endif  // NBASE_LINUX_STUDIO_CONFIG_TAB_HPP
