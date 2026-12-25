#ifndef NBASE_WIN_STUDIO_CONFIG_TAB_HPP
#define NBASE_WIN_STUDIO_CONFIG_TAB_HPP

#ifdef _WIN32

#include <shellapi.h>

#include "lib/engine.hpp"
#include "state.hpp"

namespace win_studio::tabs::config {

inline void build(State &s, HINSTANCE hInst) {
  s.cfg_group.add(ui::make_label(s.hwnd_main, hInst, "TOKEN & SECRET", 40, 192, 220, 20, s.theme.font_bold));
  s.cfg_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_CFG_COPY_CURL, "Copy cURL", 514, 188, 104, 26, s.theme.font_ui));
  s.cfg_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_CFG_SAVE_ENV, "Save .env", 626, 188, 110, 26, s.theme.font_bold));
  s.cfg_group.add(ui::make_label(s.hwnd_main, hInst, "NBASE_API_KEY (Bearer Token)", 40, 220, 260, 18, s.theme.font_ui));
  s.cfg_token_edit = s.cfg_group.add(ui::make_edit(s.hwnd_main, hInst, "", 40, 242, 466, 26, s.theme.font_mono, ES_AUTOHSCROLL | ES_PASSWORD));
  s.cfg_show_btn = s.cfg_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_CFG_SHOW, "Show", 514, 242, 66, 26, s.theme.font_ui));
  s.cfg_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_CFG_GEN, "Generate", 586, 242, 82, 26, s.theme.font_ui));
  s.cfg_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_CFG_COPY_TOK, "Copy", 674, 242, 62, 26, s.theme.font_ui));

  s.cfg_group.add(ui::make_label(s.hwnd_main, hInst, "SERVER & STORAGE", 40, 330, 220, 20, s.theme.font_bold));
  s.cfg_group.add(ui::make_label(s.hwnd_main, hInst, "HTTP Endpoint", 40, 358, 120, 18, s.theme.font_ui));
  s.cfg_url_edit = s.cfg_group.add(ui::make_edit(s.hwnd_main, hInst, s.url, 40, 378, 560, 26, s.theme.font_mono, ES_READONLY));
  s.cfg_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_CFG_COPY_URL, "Copy URL", 608, 378, 128, 26, s.theme.font_ui));
  s.cfg_group.add(ui::make_label(s.hwnd_main, hInst, "Data Directory", 40, 412, 120, 18, s.theme.font_ui));
  s.cfg_data_edit = s.cfg_group.add(ui::make_edit(s.hwnd_main, hInst, s.data_dir.c_str(), 40, 432, 560, 26, s.theme.font_mono, ES_READONLY));
  s.cfg_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_CFG_OPEN_DATA, "Open Folder", 608, 432, 128, 26, s.theme.font_ui));
}

inline bool handle_command(State &s, HWND hwnd, int id) {
  switch (id) {
    case ID_BTN_CFG_COPY_CURL: {
      char tok[256] = {0};
      GetWindowTextA(s.cfg_token_edit, tok, static_cast<int>(sizeof(tok)));
      std::string cmd = tok[0]
                            ? (std::string("curl -sS -H \"Authorization: Bearer ") + tok + "\" " + s.url + "/stats")
                            : (std::string("curl -sS ") + s.url + "/health");
      ui::copy_to_clipboard(hwnd, cmd.c_str());
      s.set_status("Copied cURL command to clipboard.");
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
      s.set_status("Copied API token to clipboard.");
      return true;
    }
    case ID_BTN_CFG_COPY_URL:
      ui::copy_to_clipboard(hwnd, s.url);
      s.set_status("Copied local endpoint URL to clipboard.");
      return true;
    case ID_BTN_CFG_OPEN_DATA:
      ShellExecuteA(hwnd, "open", s.data_dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
      s.set_status("Opened data directory in Explorer.");
      return true;
    default:
      return false;
  }
}

}  // namespace win_studio::tabs::config

#endif  // _WIN32
#endif  // NBASE_WIN_STUDIO_CONFIG_TAB_HPP
