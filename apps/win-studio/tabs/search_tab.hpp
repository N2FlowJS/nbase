#ifndef NBASE_WIN_STUDIO_SEARCH_TAB_HPP
#define NBASE_WIN_STUDIO_SEARCH_TAB_HPP

#ifdef _WIN32

#include <cstdio>
#include <cstdlib>
#include <string>

#include "../../studio_cli.hpp"
#include "lib/engine.hpp"
#include "state.hpp"

namespace win_studio::tabs::search {

static constexpr int ITEM_HEIGHT = 76;

inline std::wstring format_item_text(const SearchResultItem &item) {
  wchar_t hdr[128];
  std::swprintf(hdr, sizeof(hdr) / sizeof(hdr[0]), L"#%llu   |   score: %.5f\r\n",
                static_cast<unsigned long long>(item.id), item.score);
  std::wstring out = hdr;
  if (!item.text.empty()) {
    out += item.text;
    out += L"\r\n";
  }
  if (!item.meta.empty()) {
    out += L"Metadata: ";
    out += item.meta;
    out += L"\r\n";
  }
  return out;
}

inline void build(State &s, HINSTANCE hInst) {
  s.srch_group.add(ui::make_label(s.hwnd_main, hInst, "SEARCH", 40, 192, 68, 20, s.theme.font_bold));
  s.srch_mode_combo = s.srch_group.add(ui::make_combo(s.hwnd_main, hInst, 112, 188, 114, 120, s.theme.font_ui));
  size_t mode_cnt = 0U;
  const char *const *modes = nbase_studio_cli::search_mode_options(&mode_cnt);
  for (size_t i = 0U; i < mode_cnt; i++) {
    SendMessageA(s.srch_mode_combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(modes[i]));
  }
  SendMessageA(s.srch_mode_combo, CB_SETCURSEL, 0, 0);
  s.srch_emb_combo = s.srch_group.add(ui::make_combo(s.hwnd_main, hInst, 232, 188, 186, 160, s.theme.font_ui));
  SendMessageA(s.srch_emb_combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>("(Select model)"));
  SendMessageA(s.srch_emb_combo, CB_SETCURSEL, 0, 0);
  s.srch_rerank_combo = s.srch_group.add(ui::make_combo(s.hwnd_main, hInst, 424, 188, 118, 120, s.theme.font_ui));
  size_t rerank_cnt = 0U;
  const char *const *reranks = nbase_studio_cli::search_rerank_options(&rerank_cnt);
  for (size_t i = 0U; i < rerank_cnt; i++) {
    SendMessageA(s.srch_rerank_combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(reranks[i]));
  }
  SendMessageA(s.srch_rerank_combo, CB_SETCURSEL, 0, 0);
  s.srch_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_SRCH_CLEAR, "Clear", 552, 188, 68, 26, s.theme.font_ui));
  s.srch_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_SRCH_COPY, "Copy Results", 626, 188, 110, 26, s.theme.font_ui));
  s.srch_query = s.srch_group.add(ui::make_edit(s.hwnd_main, hInst, "", 40, 222, 480, 26, s.theme.font_ui));
  s.srch_group.add(ui::make_label(s.hwnd_main, hInst, "Top K:", 534, 226, 44, 20, s.theme.font_ui));
  s.srch_k = s.srch_group.add(ui::make_edit(s.hwnd_main, hInst, "10", 580, 222, 54, 26, s.theme.font_mono, ES_NUMBER));
  s.srch_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_SRCH_RUN, "Run Search", 644, 222, 92, 26, s.theme.font_bold));
  s.srch_list = s.srch_group.add(
      ui::make_listbox(s.hwnd_main, hInst, 40, 258, 696, 196, s.theme.font_ui,
                       LBS_OWNERDRAWFIXED | LBS_NOTIFY, ID_SRCH_LIST));
  if (s.srch_list) {
    SendMessageA(s.srch_list, LB_SETITEMHEIGHT, 0, ITEM_HEIGHT);
  }
}

inline void draw_item(State &s, const DRAWITEMSTRUCT *dis) {
  if (!dis || dis->itemID == static_cast<UINT>(-1)) return;
  HDC hdc = dis->hDC;
  RECT rc = dis->rcItem;

  /* Clear entire item area first to prevent any ghosting or text overlap */
  FillRect(hdc, &rc, s.theme.br_white);

  if (dis->itemID >= s.srch_items.size()) return;
  const SearchResultItem &item = s.srch_items[dis->itemID];
  const bool selected = (dis->itemState & ODS_SELECTED) != 0;

  RECT card = {rc.left + 4, rc.top + 3, rc.right - 4, rc.bottom - 3};
  const std::string text_u8 = engine::wide_to_utf8(item.text);
  const std::string meta_u8 = engine::wide_to_utf8(item.meta);
  const auto copy = nbase_studio_cli::format_search_result_list_item(
      item.id, item.score, text_u8.c_str(), meta_u8.c_str());
  ui::draw_list_item(
      hdc, card, copy.title.c_str(), copy.subtitle.c_str(), copy.badge.c_str(), "neutral", s.theme, selected);
}

inline bool handle_command(State &s, HWND hwnd, int id, int notify_code) {
  if (id == ID_SRCH_LIST && notify_code == LBN_DBLCLK) {
    int sel = static_cast<int>(SendMessageA(s.srch_list, LB_GETCURSEL, 0, 0));
    if (sel >= 0 && static_cast<size_t>(sel) < s.srch_items.size()) {
      std::wstring detail = format_item_text(s.srch_items[static_cast<size_t>(sel)]);
      MessageBoxW(hwnd, detail.c_str(), L"nbase Studio - Search Result", MB_OK | MB_ICONINFORMATION);
    }
    return true;
  }
  if (id == ID_BTN_SRCH_CLEAR) {
    SetWindowTextW(s.srch_query, L"");
    s.srch_items.clear();
    s.srch_ran = false;
    if (s.srch_list) {
      SendMessageA(s.srch_list, LB_RESETCONTENT, 0, 0);
      ShowWindow(s.srch_list, SW_HIDE);
    }
    if (s.hwnd_main) {
      RECT erc = {36, 254, 920, 460};
      InvalidateRect(s.hwnd_main, &erc, FALSE);
    }
    s.set_status("Search cleared.", "neutral");
    return true;
  }
  if (id == ID_BTN_SRCH_COPY) {
    std::wstring all;
    for (size_t i = 0; i < s.srch_items.size(); i++) {
      all += format_item_text(s.srch_items[i]);
      all += L"--------------------------------------------------------------------------\r\n";
    }
    ui::copy_wide_to_clipboard(hwnd, all.c_str());
    s.set_status("Copied search results (UTF-8/Unicode) to clipboard.");
    return true;
  }
  if (id == ID_BTN_SRCH_RUN) {
    if (!s.db) {
      s.set_status("Database handle is not initialized.", "err");
      return true;
    }
    wchar_t wquery[256] = {0};
    char kbuf[16] = "10";
    GetWindowTextW(s.srch_query, wquery, static_cast<int>(sizeof(wquery) / sizeof(wquery[0])));
    std::string query_utf8 = engine::wide_to_utf8(wquery);
    GetWindowTextA(s.srch_k, kbuf, static_cast<int>(sizeof(kbuf)));
    uint32_t k = static_cast<uint32_t>(std::strtoul(kbuf, nullptr, 10));
    if (k == 0U || k > 100U) k = 10U;

    int mode = s.srch_mode_combo ? static_cast<int>(SendMessageA(s.srch_mode_combo, CB_GETCURSEL, 0, 0)) : 0;
    int ridx = s.srch_rerank_combo ? static_cast<int>(SendMessageA(s.srch_rerank_combo, CB_GETCURSEL, 0, 0)) : 0;
    bool rerank_mmr = (ridx == 1);
    std::vector<float> qvec;
    if (mode == 1 || mode == 2) {
      int eidx = s.srch_emb_combo ? static_cast<int>(SendMessageA(s.srch_emb_combo, CB_GETCURSEL, 0, 0)) - 1 : -1;
      if (eidx < 0 || static_cast<size_t>(eidx) >= s.emb_models.size()) {
        s.set_status("Select a saved embedding model (configure under Configuration tab).", "err");
        return true;
      }
      double ms = 0.0;
      std::string err;
      if (!studio_emb::fetch_embedding(s.emb_models[static_cast<size_t>(eidx)], query_utf8, qvec, ms, err)) {
        s.set_status(err.empty() ? "Embedding failed." : err.c_str(), "err");
        return true;
      }
    }

    std::vector<nbase_scored_id_t> results;
    std::string serr;
    bool ok = nbase_studio_cli::run_studio_search(
        s.db,
        mode,
        query_utf8.c_str(),
        qvec.empty() ? nullptr : qvec.data(),
        static_cast<uint32_t>(qvec.size()),
        k,
        rerank_mmr,
        0.5f,
        results,
        serr);
    s.srch_items.clear();
    s.srch_ran = true;
    if (s.srch_list) SendMessageA(s.srch_list, LB_RESETCONTENT, 0, 0);
    if (!ok) {
      if (s.srch_list) ShowWindow(s.srch_list, SW_HIDE);
      if (s.hwnd_main) {
        RECT erc = {36, 254, 920, 460};
        InvalidateRect(s.hwnd_main, &erc, FALSE);
      }
      s.set_status(serr.empty() ? "Search failed." : serr.c_str(), "err");
      return true;
    }

    uint32_t count = static_cast<uint32_t>(results.size());
    for (uint32_t i = 0U; i < count; i++) {
      SearchResultItem item;
      item.id = results[i].id;
      item.score = results[i].score;

      char tbuf[1024] = {0};
      size_t tlen = 0U;
      if (nbase_get_text(s.db, results[i].id, tbuf, sizeof(tbuf) - 1U, &tlen) == NBASE_OK && tlen > 0U) {
        std::string tstr(tbuf, tlen < sizeof(tbuf) - 1U ? tlen : sizeof(tbuf) - 1U);
        for (char &c : tstr) {
          if (c == '\r' || c == '\n' || c == '\t') c = ' ';
        }
        item.text = engine::utf8_to_wide(tstr);
      }

      std::string meta_line;
      if (nbase_foreach_meta(s.db, results[i].id, engine::meta_iter_cb, &meta_line) == NBASE_OK && !meta_line.empty()) {
        item.meta = engine::utf8_to_wide(meta_line);
      }

      s.srch_items.push_back(std::move(item));
      if (s.srch_list) {
        SendMessageA(s.srch_list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(""));
      }
    }
    if (s.srch_list) {
      ShowWindow(s.srch_list, s.srch_items.empty() ? SW_HIDE : SW_SHOW);
      if (!s.srch_items.empty()) InvalidateRect(s.srch_list, nullptr, TRUE);
    }
    if (s.srch_items.empty() && s.hwnd_main) {
      RECT erc = {36, 254, 920, 460};
      InvalidateRect(s.hwnd_main, &erc, FALSE);
    }

    const char *mode_name = (mode == 2) ? "Hybrid" : ((mode == 1) ? "Vector" : "BM25");
    char smsg[144];
    if (count == 0U) {
      std::snprintf(smsg, sizeof(smsg), "No matching documents found (%s%s).",
                    mode_name, rerank_mmr ? " MMR" : "");
    } else {
      std::snprintf(smsg, sizeof(smsg), "%s search%s returned %u result(s). Double-click a card to inspect.",
                    mode_name, rerank_mmr ? " (MMR diversity)" : "", static_cast<unsigned int>(count));
    }
    s.set_status(smsg, count > 0U ? "ok" : "neutral");
    return true;
  }
  return false;
}

}  // namespace win_studio::tabs::search

#endif  // _WIN32
#endif  // NBASE_WIN_STUDIO_SEARCH_TAB_HPP
