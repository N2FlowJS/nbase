#ifndef NBASE_WIN_STUDIO_CONFIG_TAB_HPP
#define NBASE_WIN_STUDIO_CONFIG_TAB_HPP

#ifdef _WIN32

#include <shellapi.h>

#include <cstdio>
#include <cstdlib>
#include <string>

#include "agent_mcp_installer.h"
#include "lib/engine.hpp"
#include "state.hpp"

namespace win_studio::tabs::config {

inline void refresh_emb_combos(State &s) {
  auto refill = [&](HWND combo, bool keep_first_none) {
    if (!combo) return;
    int prev = static_cast<int>(SendMessageA(combo, CB_GETCURSEL, 0, 0));
    SendMessageA(combo, CB_RESETCONTENT, 0, 0);
    if (keep_first_none) {
      SendMessageA(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>("(Select model)"));
    }
    for (const auto &m : s.emb_models) {
      std::string label = m.name + " (" + m.model + ")";
      SendMessageA(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
    }
    if (keep_first_none) {
      int sel = (prev >= 0 && static_cast<size_t>(prev) <= s.emb_models.size()) ? prev : (s.emb_models.empty() ? 0 : 1);
      SendMessageA(combo, CB_SETCURSEL, sel, 0);
    } else if (!s.emb_models.empty()) {
      int sel = (prev >= 0 && static_cast<size_t>(prev) < s.emb_models.size()) ? prev : 0;
      SendMessageA(combo, CB_SETCURSEL, sel, 0);
    }
  };
  refill(s.cfg_emb_combo, false);
  refill(s.srch_emb_combo, true);
}

inline void load_selected_emb(State &s) {
  if (!s.cfg_emb_combo) return;
  int idx = static_cast<int>(SendMessageA(s.cfg_emb_combo, CB_GETCURSEL, 0, 0));
  if (idx < 0 || static_cast<size_t>(idx) >= s.emb_models.size()) return;
  const auto &m = s.emb_models[static_cast<size_t>(idx)];
  SetWindowTextA(s.cfg_emb_name, m.name.c_str());
  SetWindowTextA(s.cfg_emb_url, m.base_url.c_str());
  SetWindowTextA(s.cfg_emb_model, m.model.c_str());
  SetWindowTextA(s.cfg_emb_dim, m.dimensions ? std::to_string(m.dimensions).c_str() : "");
}

inline void build(State &s, HINSTANCE hInst) {
  /* Card 1: Token & Secret */
  s.cfg_group.add(ui::make_label(s.hwnd_main, hInst, "TOKEN & SECRET", 40, 190, 220, 18, s.theme.font_bold));
  s.cfg_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_CFG_COPY_CURL, "Copy cURL", 514, 186, 104, 24, s.theme.font_ui));
  s.cfg_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_CFG_SAVE_ENV, "Save .env", 626, 186, 110, 24, s.theme.font_bold));
  s.cfg_token_edit = s.cfg_group.add(ui::make_edit(s.hwnd_main, hInst, "", 40, 218, 466, 24, s.theme.font_mono, ES_AUTOHSCROLL | ES_PASSWORD));
  s.cfg_show_btn = s.cfg_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_CFG_SHOW, "Show", 514, 218, 66, 24, s.theme.font_ui));
  s.cfg_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_CFG_GEN, "Generate", 586, 218, 82, 24, s.theme.font_ui));
  s.cfg_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_CFG_COPY_TOK, "Copy", 674, 218, 62, 24, s.theme.font_ui));
  s.cfg_url_edit = s.cfg_group.add(ui::make_edit(s.hwnd_main, hInst, s.url, 40, 250, 400, 24, s.theme.font_mono, ES_READONLY));
  s.cfg_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_CFG_COPY_URL, "Copy URL", 448, 250, 100, 24, s.theme.font_ui));
  s.cfg_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_CFG_OPEN_DATA, "Open Data Dir", 556, 250, 180, 24, s.theme.font_ui));

  /* Card 2: Embedding Models */
  s.cfg_group.add(ui::make_label(s.hwnd_main, hInst, "EMBEDDING MODELS (OPENAI /embeddings)", 40, 328, 330, 18, s.theme.font_bold));
  s.cfg_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_CFG_EMB_TEST, "Test", 464, 324, 72, 24, s.theme.font_ui));
  s.cfg_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_CFG_EMB_DEL, "Delete", 542, 324, 78, 24, s.theme.font_ui));
  s.cfg_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_CFG_EMB_SAVE, "Save Model", 626, 324, 110, 24, s.theme.font_bold));

  s.cfg_emb_combo = s.cfg_group.add(ui::make_combo(s.hwnd_main, hInst, 40, 356, 696, 180, s.theme.font_ui));
  SetWindowLongPtrA(s.cfg_emb_combo, GWLP_ID, ID_CFG_EMB_COMBO);

  s.cfg_group.add(ui::make_label(s.hwnd_main, hInst, "Name / Model / Dim:", 40, 388, 160, 18, s.theme.font_ui));
  s.cfg_emb_name = s.cfg_group.add(ui::make_edit(s.hwnd_main, hInst, "", 200, 386, 190, 24, s.theme.font_ui));
  s.cfg_emb_model = s.cfg_group.add(ui::make_edit(s.hwnd_main, hInst, "ai/qwen3-embedding", 398, 386, 250, 24, s.theme.font_mono));
  s.cfg_emb_dim = s.cfg_group.add(ui::make_edit(s.hwnd_main, hInst, "", 656, 386, 80, 24, s.theme.font_mono, ES_NUMBER));

  s.cfg_group.add(ui::make_label(s.hwnd_main, hInst, "Server Base URL:", 40, 422, 140, 18, s.theme.font_ui));
  s.cfg_emb_url = s.cfg_group.add(ui::make_edit(s.hwnd_main, hInst, "http://127.0.0.1:12434/engines/llama.cpp/v1", 200, 420, 536, 24, s.theme.font_mono));

  /* Card 3: Agent Memory & MCP Setup (Coding Agents) */
  s.cfg_group.add(ui::make_label(s.hwnd_main, hInst, "APPLY AGENT MEMORY & MCP (AUTO-INSTALL):", 40, 494, 340, 18, s.theme.font_bold));
  s.cfg_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_CFG_MCP_VSCODE, "VS Code", 40, 514, 130, 24, s.theme.font_bold));
  s.cfg_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_CFG_MCP_ANTIGRAVITY, "Antigravity", 178, 514, 130, 24, s.theme.font_ui));
  s.cfg_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_CFG_MCP_CLAUDE, "Claude", 316, 514, 140, 24, s.theme.font_ui));
  s.cfg_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_CFG_MCP_CODEX, "Codex", 464, 514, 130, 24, s.theme.font_ui));
  s.cfg_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_CFG_MCP_OPENCODE, "OpenCode", 602, 514, 134, 24, s.theme.font_ui));
}

inline bool handle_command(State &s, HWND hwnd, int id, int notify_code) {
  if (id == ID_CFG_EMB_COMBO && notify_code == CBN_SELCHANGE) {
    load_selected_emb(s);
    return true;
  }
  switch (id) {
    case ID_BTN_CFG_COPY_CURL: {
      char tok[256] = {0};
      GetWindowTextA(s.cfg_token_edit, tok, static_cast<int>(sizeof(tok)));
      ui::copy_to_clipboard(hwnd, nbase_studio_cli::build_curl_quickstart(s.url, tok).c_str());
      const int prev_id = s.cfg_copied_btn_id;
      s.cfg_copied_btn_id = ID_BTN_CFG_COPY_CURL;
      SetTimer(hwnd, ID_TIMER_COPY_FEEDBACK, 1500, nullptr);
      if (prev_id > 0 && prev_id != s.cfg_copied_btn_id) {
        HWND prev_btn = GetDlgItem(hwnd, prev_id);
        if (prev_btn) InvalidateRect(prev_btn, nullptr, FALSE);
      }
      if (HWND btn = GetDlgItem(hwnd, ID_BTN_CFG_COPY_CURL)) InvalidateRect(btn, nullptr, FALSE);
      s.set_status("Copied cURL command to clipboard.", "ok");
      return true;
    }
    case ID_BTN_CFG_SAVE_ENV:
      engine::save_env_file(s);
      return true;
    case ID_BTN_CFG_SHOW:
      s.show_token = !s.show_token;
      SendMessageA(s.cfg_token_edit, EM_SETPASSWORDCHAR, s.show_token ? 0 : '*', 0);
      SetWindowTextA(s.cfg_show_btn, s.show_token ? "Hide" : "Show");
      InvalidateRect(s.cfg_token_edit, nullptr, TRUE);
      return true;
    case ID_BTN_CFG_GEN:
      s.api_token = engine::generate_token(s.hwnd_main);
      SetWindowTextA(s.cfg_token_edit, s.api_token.c_str());
      s.set_status("Generated new random API token (copy or save to nbase.env).");
      return true;
    case ID_BTN_CFG_COPY_TOK: {
      char tok[256] = {0};
      GetWindowTextA(s.cfg_token_edit, tok, static_cast<int>(sizeof(tok)));
      ui::copy_to_clipboard(hwnd, tok);
      const int prev_id = s.cfg_copied_btn_id;
      s.cfg_copied_btn_id = ID_BTN_CFG_COPY_TOK;
      SetTimer(hwnd, ID_TIMER_COPY_FEEDBACK, 1500, nullptr);
      if (prev_id > 0 && prev_id != s.cfg_copied_btn_id) {
        HWND prev_btn = GetDlgItem(hwnd, prev_id);
        if (prev_btn) InvalidateRect(prev_btn, nullptr, FALSE);
      }
      if (HWND btn = GetDlgItem(hwnd, ID_BTN_CFG_COPY_TOK)) InvalidateRect(btn, nullptr, FALSE);
      s.set_status("Copied API token to clipboard.", "ok");
      return true;
    }
    case ID_BTN_CFG_COPY_URL: {
      ui::copy_to_clipboard(hwnd, s.url);
      const int prev_id = s.cfg_copied_btn_id;
      s.cfg_copied_btn_id = ID_BTN_CFG_COPY_URL;
      SetTimer(hwnd, ID_TIMER_COPY_FEEDBACK, 1500, nullptr);
      if (prev_id > 0 && prev_id != s.cfg_copied_btn_id) {
        HWND prev_btn = GetDlgItem(hwnd, prev_id);
        if (prev_btn) InvalidateRect(prev_btn, nullptr, FALSE);
      }
      if (HWND btn = GetDlgItem(hwnd, ID_BTN_CFG_COPY_URL)) InvalidateRect(btn, nullptr, FALSE);
      s.set_status("Copied local endpoint URL to clipboard.", "ok");
      return true;
    }
    case ID_BTN_CFG_OPEN_DATA:
      if (ui::open_dir(hwnd, s.data_dir.c_str())) {
        s.set_status("Opened data directory in Explorer.");
      } else {
        s.set_status("Data directory not found.");
      }
      return true;
    case ID_BTN_CFG_MCP_VSCODE:
    case ID_BTN_CFG_MCP_ANTIGRAVITY:
    case ID_BTN_CFG_MCP_CLAUDE:
    case ID_BTN_CFG_MCP_CODEX:
    case ID_BTN_CFG_MCP_OPENCODE: {
      const char *agent = "vscode";
      if (id == ID_BTN_CFG_MCP_ANTIGRAVITY) agent = "antigravity";
      else if (id == ID_BTN_CFG_MCP_CLAUDE) agent = "claude";
      else if (id == ID_BTN_CFG_MCP_CODEX) agent = "codex";
      else if (id == ID_BTN_CFG_MCP_OPENCODE) agent = "opencode";
      nbase_mcp_install_result_t r;
      if (nbase_mcp_install_for_agent(agent, s.url, nullptr, &r)) {
        s.set_status(r.message);
      } else {
        s.set_status(r.message[0] ? r.message : "Failed to install MCP config.");
      }
      return true;
    }
    case ID_BTN_CFG_EMB_SAVE: {
      char name[128] = {0}, model[160] = {0}, url[512] = {0}, dim[16] = {0};
      GetWindowTextA(s.cfg_emb_name, name, sizeof(name));
      GetWindowTextA(s.cfg_emb_model, model, sizeof(model));
      GetWindowTextA(s.cfg_emb_url, url, sizeof(url));
      GetWindowTextA(s.cfg_emb_dim, dim, sizeof(dim));
      if (!url[0] || !model[0]) {
        s.set_status("Embedding server URL and model ID are required.");
        return true;
      }
      studio_emb::ModelConfig m;
      m.name = name[0] ? name : model;
      m.base_url = url;
      m.model = model;
      m.dimensions = dim[0] ? static_cast<uint32_t>(std::strtoul(dim, nullptr, 10)) : 0U;
      bool updated = false;
      for (auto &ex : s.emb_models) {
        if (ex.name == m.name) { ex = m; updated = true; break; }
      }
      if (!updated) s.emb_models.push_back(m);
      studio_emb::save_models(s.data_dir, s.emb_models);
      refresh_emb_combos(s);
      s.set_status(updated ? "Updated embedding model in embeddings.tsv." : "Saved new embedding model in embeddings.tsv.");
      return true;
    }
    case ID_BTN_CFG_EMB_DEL: {
      int idx = s.cfg_emb_combo ? static_cast<int>(SendMessageA(s.cfg_emb_combo, CB_GETCURSEL, 0, 0)) : CB_ERR;
      if (idx < 0 || static_cast<size_t>(idx) >= s.emb_models.size()) {
        s.set_status("Select a saved embedding model to delete.");
        return true;
      }
      s.emb_models.erase(s.emb_models.begin() + idx);
      studio_emb::save_models(s.data_dir, s.emb_models);
      refresh_emb_combos(s);
      s.set_status("Deleted embedding model.");
      return true;
    }
    case ID_BTN_CFG_EMB_TEST: {
      char name[128] = {0}, model[160] = {0}, url[512] = {0}, dim[16] = {0};
      GetWindowTextA(s.cfg_emb_name, name, sizeof(name));
      GetWindowTextA(s.cfg_emb_model, model, sizeof(model));
      GetWindowTextA(s.cfg_emb_url, url, sizeof(url));
      GetWindowTextA(s.cfg_emb_dim, dim, sizeof(dim));
      studio_emb::ModelConfig m;
      m.name = name[0] ? name : model;
      m.base_url = url;
      m.model = model;
      m.dimensions = dim[0] ? static_cast<uint32_t>(std::strtoul(dim, nullptr, 10)) : 0U;
      std::vector<float> vec;
      double ms = 0.0;
      std::string err;
      if (studio_emb::fetch_embedding(m, "hello nbase", vec, ms, err)) {
        char msg[160];
        std::snprintf(msg, sizeof(msg), "Embedding test OK: %llu dims in %.0f ms.",
                      static_cast<unsigned long long>(vec.size()), ms);
        s.set_status(msg);
      } else {
        s.set_status(err.empty() ? "Embedding test failed." : err.c_str());
      }
      return true;
    }
    default:
      return false;
  }
}

}  // namespace win_studio::tabs::config

#endif  // _WIN32
#endif  // NBASE_WIN_STUDIO_CONFIG_TAB_HPP
