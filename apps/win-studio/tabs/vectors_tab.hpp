#ifndef NBASE_WIN_STUDIO_VECTORS_TAB_HPP
#define NBASE_WIN_STUDIO_VECTORS_TAB_HPP

#ifdef _WIN32

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "lib/engine.hpp"
#include "state.hpp"

namespace win_studio::tabs::vectors {

static constexpr uint32_t PAGE_SIZE = 25U;
static constexpr int ITEM_HEIGHT = 48;

inline void inspect_id(State &s, uint64_t id) {
  if (!s.db || !s.vec_detail) return;
  nbase_stats_t st;
  std::memset(&st, 0, sizeof(st));
  if (nbase_stats(s.db, &st) != NBASE_OK) return;

  if (!nbase_contains(s.db, id)) {
    s.vec_has_items = false;
    s.vec_lookup_missing = true;
    if (s.vec_list) ShowWindow(s.vec_list, SW_HIDE);
    if (s.vec_detail) ShowWindow(s.vec_detail, SW_HIDE);
    if (s.hwnd_main) {
      RECT erc = {36, 254, 920, 460};
      InvalidateRect(s.hwnd_main, &erc, FALSE);
    }
    std::string miss = "Vector #" + std::to_string(id) + " not found.";
    SetWindowTextW(s.vec_detail, engine::utf8_to_wide(miss).c_str());
    s.set_status(miss.c_str(), "err");
    return;
  }
  s.vec_has_items = true;
  s.vec_lookup_missing = false;
  if (s.vec_list) ShowWindow(s.vec_list, SW_SHOW);
  if (s.vec_detail) ShowWindow(s.vec_detail, SW_SHOW);

  std::string out;
  char hdr[128];
  std::snprintf(hdr, sizeof(hdr), "ID:       #%llu\r\nDim:      %u\r\n",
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
      out += "]\r\n";
    }
  }

  std::vector<char> tbuf(8192, '\0');
  size_t tlen = 0U;
  if (nbase_get_text(s.db, id, tbuf.data(), tbuf.size() - 1U, &tlen) == NBASE_OK && tlen > 0U) {
    size_t use = tlen < tbuf.size() - 1U ? tlen : tbuf.size() - 1U;
    out += "\r\nText:\r\n";
    out.append(tbuf.data(), use);
    if (tlen >= tbuf.size() - 1U) out += " ...";
    out += "\r\n";
  }

  std::string meta_line;
  if (nbase_foreach_meta(s.db, id, engine::meta_iter_cb, &meta_line) == NBASE_OK && !meta_line.empty()) {
    out += "\r\nMetadata:\r\n";
    out += meta_line;
    out += "\r\n";
  }

  SetWindowTextW(s.vec_detail, engine::utf8_to_wide(out).c_str());
  char idbuf[32];
  std::snprintf(idbuf, sizeof(idbuf), "%llu", static_cast<unsigned long long>(id));
  SetWindowTextA(s.vec_id_edit, idbuf);
  char smsg[96];
  std::snprintf(smsg, sizeof(smsg), "Loaded vector #%llu.", static_cast<unsigned long long>(id));
  s.set_status(smsg);
}

inline void refresh_list(State &s) {
  if (!s.db || !s.vec_list) return;
  SendMessageA(s.vec_list, LB_RESETCONTENT, 0, 0);
  s.vec_items.clear();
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
  s.vec_count = count;
  s.vec_lookup_missing = false;
  s.vec_has_items = (count > 0U);
  if (s.vec_list) ShowWindow(s.vec_list, s.vec_has_items ? SW_SHOW : SW_HIDE);
  if (s.vec_detail) ShowWindow(s.vec_detail, s.vec_has_items ? SW_SHOW : SW_HIDE);
  std::vector<float> vec;
  if (st.dim > 0U && st.dim <= 65536U) vec.resize(st.dim, 0.0f);
  for (uint32_t i = 0U; i < count; i++) {
    const uint64_t id = ids[i];
    const float *vec_ptr = nullptr;
    if (!vec.empty() && nbase_get(s.db, id, vec.data(), st.dim) == NBASE_OK) {
      vec_ptr = vec.data();
    }
    char tbuf[512] = {0};
    size_t tlen = 0U;
    std::string tstr;
    if (nbase_get_text(s.db, id, tbuf, sizeof(tbuf) - 1U, &tlen) == NBASE_OK && tlen > 0U) {
      tstr.assign(tbuf, tlen < sizeof(tbuf) - 1U ? tlen : sizeof(tbuf) - 1U);
    }
    std::string meta_line;
    (void)nbase_foreach_meta(s.db, id, engine::meta_iter_cb, &meta_line);

    VectorListEntry entry;
    entry.id = id;
    entry.copy = nbase_studio_cli::format_vector_list_item(
        id, st.dim, vec_ptr, tstr.empty() ? nullptr : tstr.c_str(),
        meta_line.empty() ? nullptr : meta_line.c_str());
    s.vec_items.push_back(std::move(entry));

    char row[48];
    std::snprintf(row, sizeof(row), "%llu", static_cast<unsigned long long>(id));
    SendMessageA(s.vec_list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(row));
  }
  const auto pg = nbase_studio_cli::format_studio_pagination(
      s.vec_offset, count, total, PAGE_SIZE);
  if (s.vec_prev_btn) EnableWindow(s.vec_prev_btn, pg.can_prev ? TRUE : FALSE);
  if (s.vec_next_btn) EnableWindow(s.vec_next_btn, pg.can_next ? TRUE : FALSE);
  if (s.hwnd_main) {
    RECT rrc = {36, 254, 920, 468};
    InvalidateRect(s.hwnd_main, &rrc, FALSE);
  }
  char smsg[128];
  std::snprintf(smsg, sizeof(smsg), "Showing %u IDs (offset %llu / total %llu).",
                count, static_cast<unsigned long long>(s.vec_offset),
                static_cast<unsigned long long>(total));
  s.set_status(smsg, "neutral");
}

inline void build(State &s, HINSTANCE hInst) {
  s.vec_group.add(ui::make_label(s.hwnd_main, hInst, "VECTOR BROWSER (DEFAULT)", 40, 192, 230, 20, s.theme.font_bold));
  s.vec_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_VEC_REFRESH, "Refresh", 554, 188, 82, 26, s.theme.font_ui));
  s.vec_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_VEC_DELETE, "Delete ID", 642, 188, 94, 26, s.theme.font_ui));

  const auto lkp_copy = nbase_studio_cli::vectors_lookup_input_copy();
  s.vec_id_edit = s.vec_group.add(
      ui::make_search_edit(s.hwnd_main, hInst, 40, 222, 180, 26, s.theme.font_mono, lkp_copy.placeholder));
  s.vec_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_VEC_LOOKUP, "Lookup ID", 226, 222, 92, 26, s.theme.font_bold));
  s.vec_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_VEC_COPY, "Copy Detail", 630, 222, 106, 26, s.theme.font_ui));

  s.vec_list = s.vec_group.add(
      ui::make_listbox(s.hwnd_main, hInst, 40, 258, 286, 170, s.theme.font_ui,
                       LBS_OWNERDRAWFIXED | LBS_HASSTRINGS | LBS_NOTIFY, ID_VEC_LIST));
  if (s.vec_list) {
    SendMessageA(s.vec_list, LB_SETITEMHEIGHT, 0, ITEM_HEIGHT);
  }
  s.vec_detail = s.vec_group.add(ui::make_edit(s.hwnd_main, hInst, "", 336, 258, 400, 170, s.theme.font_mono, ES_MULTILINE | ES_READONLY | WS_VSCROLL));

  s.vec_prev_btn = s.vec_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_VEC_PREV, "Prev", 602, 437, 62, 26, s.theme.font_ui));
  s.vec_next_btn = s.vec_group.add(ui::make_button(s.hwnd_main, hInst, ID_BTN_VEC_NEXT, "Next", 670, 437, 66, 26, s.theme.font_ui));
  EnableWindow(s.vec_prev_btn, FALSE);
  EnableWindow(s.vec_next_btn, FALSE);
}

inline void draw_item(State &s, const DRAWITEMSTRUCT *dis) {
  if (!dis || dis->itemID == static_cast<UINT>(-1)) return;
  HDC hdc = dis->hDC;
  RECT rc = dis->rcItem;
  FillRect(hdc, &rc, s.theme.br_white);
  if (dis->itemID >= s.vec_items.size()) return;
  const auto &copy = s.vec_items[dis->itemID].copy;
  const bool selected = (dis->itemState & ODS_SELECTED) != 0;
  RECT card = {rc.left + 4, rc.top + 3, rc.right - 4, rc.bottom - 3};
  ui::draw_list_item(
      hdc,
      card,
      copy.title.c_str(),
      copy.subtitle.c_str(),
      copy.badge.empty() ? nullptr : copy.badge.c_str(),
      "neutral",
      s.theme,
      selected);
}

inline bool handle_command(State &s, HWND hwnd, int id, int notify_code) {
  if (id == ID_VEC_LIST && notify_code == LBN_SELCHANGE) {
    int sel = static_cast<int>(SendMessageA(s.vec_list, LB_GETCURSEL, 0, 0));
    if (sel >= 0 && static_cast<size_t>(sel) < s.vec_items.size()) {
      inspect_id(s, s.vec_items[static_cast<size_t>(sel)].id);
    } else if (sel >= 0) {
      char buf[48] = {0};
      SendMessageA(s.vec_list, LB_GETTEXT, sel, reinterpret_cast<LPARAM>(buf));
      uint64_t vid = std::strtoull(buf, nullptr, 10);
      inspect_id(s, vid);
    }
    return true;
  }
  switch (id) {
    case ID_BTN_VEC_REFRESH:
      refresh_list(s);
      return true;
    case ID_BTN_VEC_PREV:
      s.vec_offset = (s.vec_offset >= PAGE_SIZE) ? (s.vec_offset - PAGE_SIZE) : 0ULL;
      refresh_list(s);
      return true;
    case ID_BTN_VEC_NEXT:
      if (s.vec_offset + PAGE_SIZE < s.vec_total) {
        s.vec_offset += PAGE_SIZE;
      }
      refresh_list(s);
      return true;
    case ID_BTN_VEC_LOOKUP: {
      char buf[48] = {0};
      GetWindowTextA(s.vec_id_edit, buf, static_cast<int>(sizeof(buf)));
      if (!buf[0]) {
        s.set_status("Enter a uint64 vector ID to look up.");
        return true;
      }
      inspect_id(s, std::strtoull(buf, nullptr, 10));
      return true;
    }
    case ID_BTN_VEC_COPY: {
      std::wstring wout = ui::get_window_text_wide(s.vec_detail);
      ui::copy_wide_to_clipboard(hwnd, wout.c_str());
      s.set_status("Copied vector details (UTF-8/Unicode) to clipboard.");
      return true;
    }
    case ID_BTN_VEC_DELETE: {
      if (!s.db) {
        s.set_status("Database handle is not initialized.");
        return true;
      }
      char buf[48] = {0};
      GetWindowTextA(s.vec_id_edit, buf, static_cast<int>(sizeof(buf)));
      if (!buf[0]) {
        s.set_status("Enter or select a vector ID to delete.");
        return true;
      }
      uint64_t vid = std::strtoull(buf, nullptr, 10);
      const auto confirm = nbase_studio_cli::confirm_delete_vector_copy(vid);
      const std::string full_title = "nbase Studio - " + confirm.title;
      if (ui::confirm_dialog(hwnd, full_title.c_str(), confirm.message.c_str(), true)) {
        nbase_status_t st = nbase_delete(s.db, vid);
        if (st == NBASE_OK) {
          SetWindowTextW(s.vec_detail, L"");
          refresh_list(s);
          s.set_status("Vector deleted.");
        } else {
          s.set_status(nbase_strerror(st));
        }
      }
      return true;
    }
    default:
      return false;
  }
}

}  // namespace win_studio::tabs::vectors

#endif  // _WIN32
#endif  // NBASE_WIN_STUDIO_VECTORS_TAB_HPP
