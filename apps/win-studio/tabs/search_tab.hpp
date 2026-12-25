#ifndef NBASE_WIN_STUDIO_SEARCH_TAB_HPP
#define NBASE_WIN_STUDIO_SEARCH_TAB_HPP

#ifdef _WIN32

#include <cstdio>
#include <cstdlib>
#include <string>

#include "lib/engine.hpp"
#include "state.hpp"

namespace win_studio::tabs::search {

inline void build(State &s, HINSTANCE hInst) {
  s.srch_group.add(ui::make_label(s.hwnd_main, hInst, "BM25 FULL-TEXT QUERY", 40, 192, 220, 20, s.theme.font_bold));
  s.srch_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_SRCH_CLEAR, "Clear", 552, 188, 68, 26, s.theme.font_ui));
  s.srch_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_SRCH_COPY, "Copy Results", 626, 188, 110, 26, s.theme.font_ui));
  s.srch_query = s.srch_group.add(ui::make_edit(s.hwnd_main, hInst, "", 40, 222, 480, 26, s.theme.font_ui));
  s.srch_group.add(ui::make_label(s.hwnd_main, hInst, "Top K:", 534, 226, 44, 20, s.theme.font_ui));
  s.srch_k = s.srch_group.add(ui::make_edit(s.hwnd_main, hInst, "10", 580, 222, 54, 26, s.theme.font_mono, ES_NUMBER));
  s.srch_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_SRCH_RUN, "Run Search", 644, 222, 92, 26, s.theme.font_bold));
  s.srch_out = s.srch_group.add(ui::make_edit(s.hwnd_main, hInst, "", 40, 262, 696, 188, s.theme.font_mono, ES_MULTILINE | ES_READONLY | WS_VSCROLL));
}

inline bool handle_command(State &s, HWND hwnd, int id) {
  if (id == ID_BTN_SRCH_CLEAR) {
    SetWindowTextW(s.srch_query, L"");
    SetWindowTextW(s.srch_out, L"");
    s.set_status("Search cleared.");
    return true;
  }
  if (id == ID_BTN_SRCH_COPY) {
    char out_buf[4096] = {0};
    GetWindowTextA(s.srch_out, out_buf, static_cast<int>(sizeof(out_buf)));
    ui::copy_to_clipboard(hwnd, out_buf);
    s.set_status("Copied search results to clipboard.");
    return true;
  }
  if (id == ID_BTN_SRCH_RUN) {
    wchar_t wquery[256] = {0};
    char kbuf[16] = "10";
    GetWindowTextW(s.srch_query, wquery, static_cast<int>(sizeof(wquery) / sizeof(wquery[0])));
    std::string query_utf8 = engine::wide_to_utf8(wquery);
    GetWindowTextA(s.srch_k, kbuf, static_cast<int>(sizeof(kbuf)));
    uint32_t k = static_cast<uint32_t>(std::strtoul(kbuf, nullptr, 10));
    if (k == 0U || k > 100U) k = 10U;

    nbase_scored_id_t results[100];
    uint32_t count = 0U;
    nbase_status_t st = nbase_search_text(s.db, query_utf8.c_str(), k, nullptr, results, &count);
    if (st != NBASE_OK) {
      SetWindowTextA(s.srch_out, nbase_strerror(st));
      return true;
    }
    std::string out;
    if (count == 0U) {
      out = "No matching documents found.";
    } else {
      for (uint32_t i = 0U; i < count; i++) {
        char line[160];
        std::snprintf(line, sizeof(line), "#%llu   |   score: %.5f\r\n",
                      static_cast<unsigned long long>(results[i].id), results[i].score);
        out += line;

        char tbuf[1024] = {0};
        size_t tlen = 0U;
        if (nbase_get_text(s.db, results[i].id, tbuf, sizeof(tbuf) - 1U, &tlen) == NBASE_OK && tlen > 0U) {
          out += "  Text: ";
          out.append(tbuf, tlen < sizeof(tbuf) - 1U ? tlen : sizeof(tbuf) - 1U);
          out += "\r\n";
        }
        std::string meta_line;
        if (nbase_foreach_meta(s.db, results[i].id, engine::meta_iter_cb, &meta_line) == NBASE_OK && !meta_line.empty()) {
          out += "  Meta: ";
          out += meta_line;
          out += "\r\n";
        }
        out += "--------------------------------------------------------------------------\r\n";
      }
    }
    std::wstring wout = engine::utf8_to_wide(out);
    SetWindowTextW(s.srch_out, wout.c_str());
    char smsg[96];
    std::snprintf(smsg, sizeof(smsg), "BM25 search returned %llu result(s).", static_cast<unsigned long long>(count));
    s.set_status(smsg);
    return true;
  }
  return false;
}

}  // namespace win_studio::tabs::search

#endif  // _WIN32
#endif  // NBASE_WIN_STUDIO_SEARCH_TAB_HPP
