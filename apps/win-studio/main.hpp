#ifndef NBASE_WIN_STUDIO_MAIN_HPP
#define NBASE_WIN_STUDIO_MAIN_HPP

#ifdef _WIN32

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>

#include "../studio_cli.hpp"
#include "state.hpp"
#include "tabs/collections_tab.hpp"
#include "tabs/config_tab.hpp"
#include "tabs/overview_tab.hpp"
#include "tabs/search_tab.hpp"
#include "tabs/vectors_tab.hpp"

namespace win_studio {

static State g_state;

inline void switch_tab(int tab) {
  g_state.active_tab = tab;
  g_state.ov_group.set_visible(tab == 0);
  g_state.col_group.set_visible(tab == 1);
  g_state.vec_group.set_visible(tab == 2);
  g_state.srch_group.set_visible(tab == 3);
  g_state.cfg_group.set_visible(tab == 4);

  if (tab == 0) {
    tabs::overview::refresh(g_state);
    g_state.set_status("Viewing Engine Overview & GitHub Release Updates.");
  } else if (tab == 1) {
    tabs::collections::refresh(g_state);
    g_state.set_status("Viewing Collections stored under data directory.");
  } else if (tab == 2) {
    tabs::vectors::refresh_list(g_state);
  } else if (tab == 3) {
    if (g_state.srch_list) {
      ShowWindow(g_state.srch_list, g_state.srch_items.empty() ? SW_HIDE : SW_SHOW);
    }
    g_state.set_status("Run live BM25 full-text search against the default collection.");
  } else {
    g_state.set_status("Editing Token, Endpoint & local Storage configuration.");
  }

  for (int i = 0; i < 5; i++) {
    if (g_state.tab_btns[i]) InvalidateRect(g_state.tab_btns[i], nullptr, TRUE);
  }
  InvalidateRect(g_state.hwnd_main, nullptr, TRUE);
}

inline void refresh_active_tab() {
  if (g_state.active_tab == 0) {
    tabs::overview::refresh(g_state);
    g_state.set_status("Refreshed Engine Overview.");
  } else if (g_state.active_tab == 1) {
    tabs::collections::refresh(g_state);
    g_state.set_status("Refreshed Collections.");
  } else if (g_state.active_tab == 2) {
    tabs::vectors::refresh_list(g_state);
    g_state.set_status("Refreshed Vectors.");
  } else {
    g_state.set_status("Active tab is up to date.");
  }
}

inline void apply_theme_toggle(HWND hwnd) {
  g_state.theme.set_dark(!g_state.theme.dark);
  SetWindowTextA(g_state.btn_theme, g_state.theme.dark ? "Light" : "Dark");
  SetClassLongPtrA(hwnd, GCLP_HBRBACKGROUND, reinterpret_cast<LONG_PTR>(g_state.theme.br_bg));
  InvalidateRect(hwnd, nullptr, TRUE);
  RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_UPDATENOW);
  g_state.set_status(g_state.theme.dark ? "Switched to Dark theme." : "Switched to Light theme.");
}

inline void paint_main(HWND hwnd) {
  PAINTSTRUCT ps;
  HDC hdc = BeginPaint(hwnd, &ps);
  RECT cli;
  GetClientRect(hwnd, &cli);

  FillRect(hdc, &cli, g_state.theme.br_bg);
  ui::draw_stripe(hdc, cli.right, g_state.theme);

  RECT hdr = {0, 4, cli.right, 68};
  FillRect(hdc, &hdr, g_state.theme.br_white);
  HPEN line_pen = CreatePen(PS_SOLID, 1, g_state.theme.border);
  HGDIOBJ old_pen = SelectObject(hdc, line_pen);
  MoveToEx(hdc, 0, 68, nullptr);
  LineTo(hdc, cli.right, 68);
  MoveToEx(hdc, 0, 114, nullptr);
  LineTo(hdc, cli.right, 114);
  MoveToEx(hdc, 0, cli.bottom - 28, nullptr);
  LineTo(hdc, cli.right, cli.bottom - 28);
  SelectObject(hdc, old_pen);
  DeleteObject(line_pen);

  HICON hico = LoadIconA(GetModuleHandleA(nullptr), MAKEINTRESOURCEA(1));
  if (hico) DrawIconEx(hdc, 20, 18, hico, 34, 34, 0, nullptr, DI_NORMAL);
  SetBkMode(hdc, TRANSPARENT);
  HGDIOBJ old_font = SelectObject(hdc, g_state.theme.font_title);
  SetTextColor(hdc, g_state.theme.navy_text);
  TextOutA(hdc, 64, 16, "nbase Studio", 12);

  SelectObject(hdc, g_state.theme.font_mono);
  SetTextColor(hdc, g_state.theme.muted);
  char sub[160];
  std::snprintf(sub, sizeof(sub), "v%s  |  " NBASE_COMPANY_NAME "  |  %s  |  127.0.0.1:%u",
                nbase_version(), nbase_simd_backend(), static_cast<unsigned int>(g_state.port));
  RECT rsub = {64, 38, cli.right - 442, 58};
  DrawTextA(hdc, sub, -1, &rsub, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);

  {
    const std::string col = g_state.active_collection.empty() ? "default" : g_state.active_collection;
    const auto av = nbase_studio_cli::format_collection_avatar(col, g_state.db != nullptr);
    RECT av_rc = {cli.right - 432, 21, cli.right - 402, 51};
    ui::draw_avatar(hdc, av_rc, av.label.c_str(), g_state.theme, av.tone);
  }
  RECT badge = {cli.right - 390, 21, cli.right - 232, 51};
  ui::draw_badge_tone(hdc, badge, "SERVICE RUNNING", "ok", g_state.theme);

  SelectObject(hdc, g_state.theme.font_title);
  SetTextColor(hdc, g_state.theme.navy_text);
  const auto meta = nbase_studio_cli::studio_tab_meta(g_state.active_tab);
  TextOutA(hdc, 22, 126, meta.title, static_cast<int>(std::strlen(meta.title)));
  RECT title_measure = {22, 126, 22, 150};
  DrawTextA(hdc, meta.title, -1, &title_measure, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
  SelectObject(hdc, g_state.theme.font_ui);
  SetTextColor(hdc, g_state.theme.muted);
  TextOutA(hdc, 22, 150, meta.subtitle, static_cast<int>(std::strlen(meta.subtitle)));

  if (cli.right > 460) {
    const int bc_left = title_measure.right + 20;
    const int bc_right = cli.right - 206;
    if (bc_right > bc_left + 120) {
      const auto bc = nbase_studio_cli::format_studio_breadcrumbs(g_state.active_tab);
      RECT bc_rc = {bc_left, 128, bc_right, 150};
      ui::draw_breadcrumbs(hdc, bc_rc, bc.root_label, bc.section_label, bc.page_label, g_state.theme);
    }
    RECT hdot_rc = {cli.right - 190, 128, cli.right - 22, 152};
    ui::draw_status_dot(
        hdc, hdot_rc, g_state.header_health.label.c_str(), g_state.header_health.tone, g_state.theme);
  }
  {
    SelectObject(hdc, g_state.theme.font_ui);
    RECT sub_meas = {0, 0, 0, 0};
    DrawTextA(hdc, meta.subtitle, -1, &sub_meas, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
    const int kbd_min_left = 22 + (sub_meas.right - sub_meas.left) + 18;
    int right_x = cli.right - 22;
    const auto *hints = nbase_studio_cli::studio_shortcut_hints();
    const size_t nhints = nbase_studio_cli::studio_shortcut_hint_count();
    for (size_t idx = nhints; idx > 0U; --idx) {
      const auto &h = hints[idx - 1U];
      SelectObject(hdc, g_state.theme.font_ui);
      RECT lmeas = {0, 0, 0, 0};
      DrawTextA(hdc, h.label, -1, &lmeas, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
      const int lbl_w = lmeas.right - lmeas.left;
      const int kbd_w = ui::measure_kbd_group_width(hdc, h.keys, h.key_count, g_state.theme, "+");
      const int total_w = kbd_w + 5 + lbl_w;
      if (right_x - total_w < kbd_min_left) break;
      RECT krc = {right_x - total_w, 150, right_x - total_w + kbd_w, 172};
      ui::draw_kbd(hdc, krc, h.keys, h.key_count, g_state.theme, "+");
      SelectObject(hdc, g_state.theme.font_ui);
      SetBkMode(hdc, TRANSPARENT);
      SetTextColor(hdc, g_state.theme.muted);
      RECT lrc = {right_x - lbl_w, 150, right_x, 172};
      DrawTextA(hdc, h.label, -1, &lrc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
      right_x -= (total_w + 12);
    }
  }

  const int cw = cli.right - 44;
  if (g_state.active_tab == 0) {
    tabs::overview::paint_dashboard(g_state, hdc, cli.right);
    if (cw > 120 && cli.bottom > 616) {
      const int tl_top = 554;
      const int tl_bottom = cli.bottom - 36;
      if (tl_bottom > tl_top + 48) {
        ui::draw_card(hdc, 22, tl_top, cw, tl_bottom - tl_top, g_state.theme);
        const auto tl_entries = nbase_studio_cli::build_studio_timeline(
            g_state.srv != nullptr,
            g_state.active_collection,
            static_cast<size_t>(tabs::overview::g_cached_stats_ok ? tabs::overview::g_cached_stats.active_vectors : 0ULL),
            g_state.upd_stage);
        RECT tl_rc = {38, tl_top + 6, 22 + cw - 16, tl_bottom - 6};
        ui::draw_timeline(hdc, tl_rc, tl_entries, g_state.theme);
      }
    }
  } else if (g_state.active_tab == 1 || g_state.active_tab == 2 || g_state.active_tab == 3) {
    ui::draw_card(hdc, 22, 178, cw, 294, g_state.theme);
    if (cw > 36) {
      ui::draw_toolbar(hdc, 30, 182, cw - 16, 36, g_state.theme);
    }
    if (g_state.active_tab == 1) {
      RECT chip_rc[3];
      tabs::collections::compute_chip_rects(chip_rc);
      const size_t cnts[3] = {
          g_state.col_counts.all, g_state.col_counts.vector, g_state.col_counts.table};
      const int active_ci = nbase_studio_cli::collection_filter_index(g_state.col_filter);
      size_t seg_cnt = 0U;
      const char *const *base_labels = nbase_studio_cli::collection_filter_segmented_labels(&seg_cnt);
      std::string seg_strs[3];
      const char *seg_ptrs[3] = {nullptr, nullptr, nullptr};
      const size_t draw_cnt = (seg_cnt > 3U) ? 3U : seg_cnt;
      for (size_t ci = 0U; ci < draw_cnt; ci++) {
        seg_strs[ci] = std::string(base_labels[ci] ? base_labels[ci] : "") + " (" +
                       std::to_string(static_cast<unsigned long long>(cnts[ci])) + ")";
        seg_ptrs[ci] = seg_strs[ci].c_str();
      }
      RECT seg_rc = {chip_rc[0].left, chip_rc[0].top, chip_rc[2].right, chip_rc[2].bottom};
      ui::draw_segmented(hdc, seg_rc, seg_ptrs, draw_cnt, active_ci, g_state.theme, true, false);
      const int summary_right = (cli.right > 80) ? (cli.right - 40) : 864;
      if (summary_right > chip_rc[2].right + 12) {
        const auto ftag = nbase_studio_cli::format_collection_filter_tag(
            g_state.col_filter, g_state.col_visible_count, g_state.col_counts.all);
        const int tag_w = (summary_right - (chip_rc[2].right + 12) >= 132) ? 124 : (summary_right - (chip_rc[2].right + 12));
        RECT trc = {summary_right - tag_w, 222, summary_right, 244};
        ui::draw_tag(hdc, trc, ftag.label.c_str(), g_state.theme, ftag.tone, false);
      }
      size_t col_hdr_cnt = 0U;
      const char *const *col_hdr = nbase_studio_cli::collections_table_columns(&col_hdr_cnt);
      RECT th_rc = {40, 250, summary_right, 272};
      ui::draw_table_header(hdc, th_rc, col_hdr, col_hdr_cnt, g_state.theme);
      if (cw > 44) {
        RECT div_rc = {36, 399, (cli.right > 80) ? (cli.right - 36) : 868, 411};
        ui::draw_divider(hdc, div_rc, nullptr, g_state.theme);
      }
    } else if (g_state.active_tab == 2) {
      ui::draw_search_box(
          hdc, 40, 222, 180, 26,
          g_state.vec_id_edit && GetWindowTextLengthW(g_state.vec_id_edit) > 0,
          g_state.theme);
      if (!g_state.vec_has_items) {
        const auto ec = nbase_studio_cli::vectors_empty_state_copy(g_state.vec_lookup_missing);
        RECT erc = {40, 258, (cli.right > 80) ? (cli.right - 40) : 736, 428};
        ui::draw_empty_state(hdc, erc, ec.title, ec.description, g_state.theme);
      }
      const auto pg = nbase_studio_cli::format_studio_pagination(
          g_state.vec_offset, g_state.vec_count, g_state.vec_total, tabs::vectors::PAGE_SIZE);
      RECT pg_rc = {40, 436, 594, 464};
      ui::draw_pagination(hdc, pg_rc, pg.info.c_str(), g_state.theme);
    } else if (g_state.active_tab == 3) {
      ui::draw_search_box(
          hdc, 40, 222, 480, 26,
          g_state.srch_query && GetWindowTextLengthW(g_state.srch_query) > 0,
          g_state.theme);
      if (g_state.srch_items.empty()) {
        const auto ec = nbase_studio_cli::search_empty_state_copy(g_state.srch_ran);
        RECT erc = {40, 258, (cli.right > 80) ? (cli.right - 40) : 736, 454};
        ui::draw_empty_state(hdc, erc, ec.title, ec.description, g_state.theme);
      }
    }
  } else {
    ui::draw_card(hdc, 22, 178, cw, 122, g_state.theme);
    ui::draw_card(hdc, 22, 316, cw, 156, g_state.theme);
    if (cw > 20) {
      RECT div_rc = {22, 472, 22 + cw, 484};
      ui::draw_divider(hdc, div_rc, nullptr, g_state.theme);
    }
    ui::draw_card(hdc, 22, 484, cw, 62, g_state.theme);
    if (cw > 24) {
      ui::draw_toolbar(hdc, 28, 488, cw - 12, 54, g_state.theme);
    }
    if (cw > 20 && cli.bottom > 620) {
      RECT acc_rc = {22, 554, 22 + cw, 582};
      char tok[256] = {0};
      if (g_state.cfg_token_edit) {
        GetWindowTextA(g_state.cfg_token_edit, tok, static_cast<int>(sizeof(tok)));
      }
      const auto ac = nbase_studio_cli::format_curl_accordion_copy(g_state.cfg_curl_expanded, tok[0] != '\0');
      ui::draw_accordion_header(hdc, acc_rc, ac.title, g_state.cfg_curl_expanded, g_state.theme, ac.summary);
      const auto co = nbase_studio_cli::format_token_callout(tok[0] != '\0');
      if (g_state.cfg_curl_expanded && cli.bottom > 654) {
        const bool show_co = (cli.bottom >= 740);
        const int code_bot = show_co ? (cli.bottom - 96) : (cli.bottom - 38);
        RECT code_rc = {22, 586, 22 + cw, code_bot};
        const std::string cmd = nbase_studio_cli::build_curl_quickstart(g_state.url, tok);
        ui::draw_code_block(hdc, code_rc, nullptr, cmd.c_str(), g_state.theme);
        if (show_co) {
          RECT co_rc = {22, cli.bottom - 90, 22 + cw, cli.bottom - 36};
          ui::draw_callout(hdc, co_rc, co.title.c_str(), co.body.c_str(), co.tone, g_state.theme);
        }
      } else if (!g_state.cfg_curl_expanded && cli.bottom >= 678) {
        RECT co_rc = {22, 588, 22 + cw, 640};
        ui::draw_callout(hdc, co_rc, co.title.c_str(), co.body.c_str(), co.tone, g_state.theme);
      }
    }
  }

  RECT ftr = {0, cli.bottom - 30, cli.right, cli.bottom};
  FillRect(hdc, &ftr, g_state.theme.br_white);
  RECT toast_rc = {20, cli.bottom - 27, (cli.right > 240) ? (cli.right - 220) : (cli.right - 20), cli.bottom - 3};
  ui::draw_toast(hdc, toast_rc, g_state.status_text.c_str(), g_state.status_tone.c_str(), g_state.theme);
  if (cli.right >= 400) {
    SelectObject(hdc, g_state.theme.font_mono);
    SetTextColor(hdc, g_state.theme.muted);
    RECT sr_rc = {cli.right - 210, cli.bottom - 27, cli.right - 20, cli.bottom - 3};
    DrawTextA(hdc, NBASE_COMPANY_NAME "  |  " NBASE_LICENSE_NAME, -1, &sr_rc,
              DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
  }
  SelectObject(hdc, old_font);
  EndPaint(hwnd, &ps);
}

static std::atomic<bool> g_bg_maint_busy{false};
static DWORD g_bg_maint_start = 0;
static char g_bg_maint_stage[128] = "";

inline void set_bg_stage(const char *msg) {
  if (msg) std::snprintf(g_bg_maint_stage, sizeof(g_bg_maint_stage), "%s", msg);
}

inline LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
  switch (msg) {
    case WM_PAINT:
      paint_main(hwnd);
      return 0;
    case WM_ERASEBKGND:
      return 1;
    case WM_GETMINMAXINFO: {
      MINMAXINFO *mmi = reinterpret_cast<MINMAXINFO *>(lParam);
      mmi->ptMinTrackSize.x = 860;
      mmi->ptMinTrackSize.y = 620;
      return 0;
    }
    case WM_SIZE: {
      int w = LOWORD(lParam);
      int h = HIWORD(lParam);
      if (w > 200 && h > 200) {
        if (g_state.btn_open_web) MoveWindow(g_state.btn_open_web, w - 222, 21, 120, 30, TRUE);
        if (g_state.btn_theme) MoveWindow(g_state.btn_theme, w - 94, 21, 74, 30, TRUE);
        InvalidateRect(hwnd, nullptr, TRUE);
      }
      return 0;
    }
    case WM_CTLCOLORSTATIC: {
      HDC hdc = reinterpret_cast<HDC>(wParam);
      HWND ctrl = reinterpret_cast<HWND>(lParam);
      char cls[32] = {0};
      GetClassNameA(ctrl, cls, static_cast<int>(sizeof(cls)));
      SetTextColor(hdc, g_state.theme.text);
      if (std::strcmp(cls, "Edit") == 0) {
        SetBkMode(hdc, OPAQUE);
        SetBkColor(hdc, g_state.theme.white);
      } else {
        SetBkMode(hdc, TRANSPARENT);
      }
      return reinterpret_cast<LRESULT>(g_state.theme.br_white);
    }
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX: {
      HDC hdc = reinterpret_cast<HDC>(wParam);
      SetTextColor(hdc, g_state.theme.text);
      SetBkColor(hdc, g_state.theme.white);
      return reinterpret_cast<LRESULT>(g_state.theme.br_white);
    }
    case WM_MEASUREITEM: {
      MEASUREITEMSTRUCT *mis = reinterpret_cast<MEASUREITEMSTRUCT *>(lParam);
      if (mis->CtlID == ID_SRCH_LIST) {
        mis->itemHeight = tabs::search::ITEM_HEIGHT;
        return TRUE;
      }
      if (mis->CtlID == ID_VEC_LIST) {
        mis->itemHeight = tabs::vectors::ITEM_HEIGHT;
        return TRUE;
      }
      break;
    }
    case WM_DRAWITEM: {
      const DRAWITEMSTRUCT *dis = reinterpret_cast<const DRAWITEMSTRUCT *>(lParam);
      if (dis->CtlID == ID_SRCH_LIST) {
        tabs::search::draw_item(g_state, dis);
        return TRUE;
      }
      if (dis->CtlID == ID_VEC_LIST) {
        tabs::vectors::draw_item(g_state, dis);
        return TRUE;
      }
      if (dis->CtlID == ID_BTN_SRCH_MMR) {
        HBRUSH br_tb = CreateSolidBrush(g_state.theme.surface_muted);
        FillRect(dis->hDC, &dis->rcItem, br_tb);
        DeleteObject(br_tb);
        ui::draw_switch(
            dis->hDC, dis->rcItem, "MMR Rerank", g_state.srch_mmr_on,
            g_state.theme, (dis->itemState & ODS_DISABLED) != 0);
        return TRUE;
      }
      if (dis->CtlID == ID_BTN_CFG_COPY_CURL ||
          dis->CtlID == ID_BTN_CFG_COPY_TOK ||
          dis->CtlID == ID_BTN_CFG_COPY_URL) {
        const bool copied = (static_cast<int>(dis->CtlID) == g_state.cfg_copied_btn_id);
        const char *idle = (dis->CtlID == ID_BTN_CFG_COPY_CURL) ? "Copy cURL"
                         : ((dis->CtlID == ID_BTN_CFG_COPY_URL) ? "Copy URL" : "Copy");
        const char *lbl = nbase_studio_cli::format_copy_button_label(idle, copied);
        ui::draw_copy_button(
            dis->hDC,
            dis->rcItem,
            lbl,
            copied,
            g_state.theme,
            (dis->itemState & ODS_DISABLED) != 0);
        return TRUE;
      }
      const bool is_tab = (dis->CtlID >= ID_TAB_0 && dis->CtlID <= ID_TAB_4);
      if (is_tab) {
        ui::draw_tab_button(dis, static_cast<int>(dis->CtlID - ID_TAB_0) == g_state.active_tab, g_state.theme);
        return TRUE;
      }
      const bool is_danger =
          (dis->CtlID == ID_BTN_CLEAR_CACHE ||
           dis->CtlID == ID_BTN_COL_DELETE ||
           dis->CtlID == ID_BTN_SRCH_CLEAR ||
           dis->CtlID == ID_BTN_CFG_EMB_DEL ||
           dis->CtlID == ID_BTN_VEC_DELETE);
      const bool is_primary =
          (!is_danger &&
           (dis->CtlID == ID_BTN_OPEN_WEB ||
            dis->CtlID == ID_BTN_CHECK_UPDATE ||
            dis->CtlID == ID_BTN_COL_CREATE));
      ui::draw_owner_button(dis, is_primary, g_state.theme, is_danger);
      return TRUE;
    }
    case WM_APP + 20: {
      std::string *msg = reinterpret_cast<std::string *>(lParam);
      if (msg) {
        if (g_state.ov_upd_lbl) SetWindowTextA(g_state.ov_upd_lbl, msg->c_str());
        const bool is_err =
            (msg->find("Failed") != std::string::npos || msg->find("failed") != std::string::npos);
        const bool is_ok = !is_err &&
                           (msg->find("Verified") != std::string::npos ||
                            msg->find("Up to date") != std::string::npos);
        if (is_err) {
          g_state.set_update_stage("error");
        } else if (is_ok) {
          g_state.set_update_stage("up_to_date");
        } else if (msg->find("verifying SHA-256") != std::string::npos) {
          g_state.set_update_stage("update_available");
        }
        g_state.set_status(msg->c_str(), is_err ? "err" : (is_ok ? "ok" : "neutral"));
        delete msg;
      }
      if (wParam != 0) {
        g_state.upd_busy = false;
        if (g_state.ov_check_btn) EnableWindow(g_state.ov_check_btn, TRUE);
        RECT crc = {22, 384, 938, 476};
        InvalidateRect(hwnd, &crc, FALSE);
      }
      return 0;
    }
    case WM_TIMER:
      if (wParam == ID_TIMER_STATS) {
        if (g_bg_maint_busy.load()) {
          char bmsg[192];
          std::snprintf(bmsg, sizeof(bmsg), "%s (%.0fs)",
                        g_bg_maint_stage,
                        static_cast<double>(GetTickCount() - g_bg_maint_start) / 1000.0);
          g_state.set_status(bmsg);
        } else if (g_state.active_tab == 0) {
          tabs::overview::refresh(g_state);
        }
      } else if (wParam == ID_TIMER_SPINNER) {
        if (!g_state.overview_loaded || g_state.upd_busy) {
          g_state.spinner_phase = (g_state.spinner_phase + 24) % 360;
          if (g_state.active_tab == 0) {
            if (g_state.upd_busy) {
              RECT hsp = {434, 392, 726, 418};
              InvalidateRect(hwnd, &hsp, FALSE);
            }
            if (!g_state.overview_loaded) {
              RECT lsp = {22, 486, 938, 514};
              InvalidateRect(hwnd, &lsp, FALSE);
            }
          }
        } else {
          KillTimer(hwnd, ID_TIMER_SPINNER);
        }
      } else if (wParam == ID_TIMER_COPY_FEEDBACK) {
        const int prev_id = g_state.cfg_copied_btn_id;
        g_state.cfg_copied_btn_id = 0;
        KillTimer(hwnd, ID_TIMER_COPY_FEEDBACK);
        if (prev_id > 0) {
          HWND prev_btn = GetDlgItem(hwnd, prev_id);
          if (prev_btn) InvalidateRect(prev_btn, nullptr, FALSE);
        }
      }
      return 0;
    case WM_LBUTTONDOWN: {
      const int mx = static_cast<int>(static_cast<short>(LOWORD(lParam)));
      const int my = static_cast<int>(static_cast<short>(HIWORD(lParam)));
      if (g_state.active_tab == 1) {
        RECT chip_rc[3];
        tabs::collections::compute_chip_rects(chip_rc);
        for (int ci = 0; ci < 3; ci++) {
          if (mx >= chip_rc[ci].left && mx <= chip_rc[ci].right &&
              my >= chip_rc[ci].top && my <= chip_rc[ci].bottom) {
            g_state.col_filter = nbase_studio_cli::parse_collection_filter_index(ci);
            tabs::collections::refresh(g_state);
            g_state.set_status(
                nbase_studio_cli::format_collection_filter_status(
                    g_state.col_visible_count, g_state.col_counts.all, g_state.col_filter).c_str());
            return 0;
          }
        }
      }
      if (g_state.active_tab == 4) {
        RECT cli;
        GetClientRect(hwnd, &cli);
        const int cw = (cli.right > 44) ? (cli.right - 44) : 100;
        if (cw > 20 && cli.bottom > 620 &&
            mx >= 22 && mx <= 22 + cw && my >= 554 && my <= 582) {
          g_state.cfg_curl_expanded = !g_state.cfg_curl_expanded;
          g_state.set_status(g_state.cfg_curl_expanded ? "Expanded cURL Quickstart." : "Collapsed cURL Quickstart.");
          InvalidateRect(hwnd, nullptr, TRUE);
          return 0;
        }
      }
#ifdef NBASE_HAS_NUI
      if (g_state.active_tab == 2 || g_state.active_tab == 3) {
        HWND target = (g_state.active_tab == 2) ? g_state.vec_id_edit : g_state.srch_query;
        const int sw = (g_state.active_tab == 2) ? 180 : 480;
        if (target && GetWindowTextLengthW(target) > 0 &&
            mx >= 40 + sw - 24 && mx <= 40 + sw && my >= 222 && my <= 248) {
          SetWindowTextW(target, L"");
          SetFocus(target);
          RECT sbox = {40, 222, 40 + sw, 248};
          InvalidateRect(hwnd, &sbox, FALSE);
          return 0;
        }
      }
#endif
      break;
    }
    case WM_COMMAND: {
      int id = LOWORD(wParam);
      int code = HIWORD(wParam);
      if (code == EN_CHANGE &&
          (reinterpret_cast<HWND>(lParam) == g_state.vec_id_edit ||
           reinterpret_cast<HWND>(lParam) == g_state.srch_query)) {
        const int sw = (reinterpret_cast<HWND>(lParam) == g_state.vec_id_edit) ? 180 : 480;
        RECT sbox = {40, 222, 40 + sw, 248};
        InvalidateRect(hwnd, &sbox, FALSE);
        return 0;
      }
      if (id >= ID_TAB_0 && id <= ID_TAB_4) {
        switch_tab(id - ID_TAB_0);
        return 0;
      }
      if (id == ID_BTN_OPEN_WEB) {
        (void)ui::open_url(hwnd, g_state.url);
        g_state.set_status("Opened Web Studio in default browser.");
        return 0;
      }
      if (id == ID_BTN_THEME) {
        apply_theme_toggle(hwnd);
        return 0;
      }
      if (tabs::overview::handle_command(g_state, hwnd, id)) return 0;
      if (tabs::collections::handle_command(g_state, hwnd, id)) return 0;
      if (tabs::vectors::handle_command(g_state, hwnd, id, code)) return 0;
      if (tabs::search::handle_command(g_state, hwnd, id, code)) return 0;
      if (tabs::config::handle_command(g_state, hwnd, id, code)) return 0;
      break;
    }
    case WM_DESTROY:
      KillTimer(hwnd, ID_TIMER_STATS);
      KillTimer(hwnd, ID_TIMER_SPINNER);
      KillTimer(hwnd, ID_TIMER_COPY_FEEDBACK);
      PostQuitMessage(0);
      return 0;
  }
  return DefWindowProcA(hwnd, msg, wParam, lParam);
}

static std::string g_splash_text = "1/4 Loading snapshot files...";
static std::string g_splash_files = "";
static int g_splash_phase = 0;
static std::atomic<int> g_stage_id{0};
static char g_stage_buf[128] = "1/4 Loading snapshot files (4 threads)...";

static void on_startup_stage(const char *stage, void *ctx) {
  (void)ctx;
  if (!stage) return;
  std::snprintf(g_stage_buf, sizeof(g_stage_buf), "%s", stage);
  g_stage_id.fetch_add(1);
}

inline LRESULT CALLBACK splash_wnd_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
  if (msg == WM_ERASEBKGND) return 1;
  if (msg == WM_PAINT) {
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(hwnd, &ps);
    RECT cli;
    GetClientRect(hwnd, &cli);
    HBRUSH br_w = CreateSolidBrush(RGB(255, 255, 255));
    FillRect(hdc, &cli, br_w);
    DeleteObject(br_w);
    HPEN pen = CreatePen(PS_SOLID, 1, RGB(213, 220, 230));
    HGDIOBJ old_p = SelectObject(hdc, pen);
    HGDIOBJ old_b = SelectObject(hdc, GetStockObject(NULL_BRUSH));
    Rectangle(hdc, 0, 0, cli.right, cli.bottom);
    SelectObject(hdc, old_b);
    SelectObject(hdc, old_p);
    DeleteObject(pen);
    HBRUSH br_n = CreateSolidBrush(RGB(11, 60, 120));
    RECT stripe = {0, 0, cli.right, 4};
    FillRect(hdc, &stripe, br_n);
    SetBkMode(hdc, TRANSPARENT);
    HFONT old_f = static_cast<HFONT>(SelectObject(hdc, g_state.theme.font_title));
    SetTextColor(hdc, RGB(11, 60, 120));
    RECT rt = {24, 22, cli.right - 24, 54};
    DrawTextA(hdc, "nbase Studio", -1, &rt, DT_CENTER | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
    SelectObject(hdc, g_state.theme.font_mono);
    SetTextColor(hdc, RGB(100, 116, 139));
    char ver_sub[128];
    std::snprintf(ver_sub, sizeof(ver_sub), "v%s  |  " NBASE_COMPANY_NAME "  |  Parallel Snapshot & WAL Loader", nbase_version());
    RECT rv = {24, 52, cli.right - 24, 72};
    DrawTextA(hdc, ver_sub, -1, &rv, DT_CENTER | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
    SelectObject(hdc, g_state.theme.font_ui);
    SetTextColor(hdc, RGB(51, 65, 85));
    RECT rs = {20, 82, cli.right - 20, 104};
    DrawTextA(hdc, g_splash_text.c_str(), -1, &rs, DT_CENTER | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
    if (!g_splash_files.empty()) {
      SelectObject(hdc, g_state.theme.font_mono);
      SetTextColor(hdc, RGB(100, 116, 139));
      RECT rf = {16, 106, cli.right - 16, 126};
      DrawTextA(hdc, g_splash_files.c_str(), -1, &rf, DT_CENTER | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
    }
    /* Animated sliding navy progress bar */
    const int bx = 48, bw = cli.right - 96, pill = bw / 3;
    HBRUSH br_tr = CreateSolidBrush(RGB(226, 232, 240));
    RECT rtr = {bx, 136, bx + bw, 142};
    FillRect(hdc, &rtr, br_tr);
    DeleteObject(br_tr);
    int pos = (g_splash_phase * 12) % (bw - pill + 1);
    RECT rfill = {bx + pos, 136, bx + pos + pill, 142};
    FillRect(hdc, &rfill, br_n);
    SelectObject(hdc, old_f);
    DeleteObject(br_n);
    EndPaint(hwnd, &ps);
    return 0;
  }
  return DefWindowProcA(hwnd, msg, wParam, lParam);
}

inline int run(HINSTANCE hInst, int nCmdShow) {
  const char *appdata = std::getenv("LOCALAPPDATA");
  const std::string default_dir = appdata ? (std::string(appdata) + "\\nbase\\data") : "nbase-data";
  nbase_studio_cli::StudioCliOptions cli_opts;
  std::string cli_err;
  if (!nbase_studio_cli::parse_studio_args(__argc, __argv, default_dir, cli_opts, cli_err)) {
    std::fprintf(stderr, "nbase-studio: %s\n", cli_err.c_str());
    return 1;
  }
  if (cli_opts.show_help) {
    nbase_studio_cli::print_usage(__argc > 0 ? __argv[0] : "nbase-studio");
    return 0;
  }
  if (cli_opts.show_version) {
    nbase_studio_cli::print_version();
    return 0;
  }
  if (cli_opts.dump_status) {
    return nbase_studio_cli::dump_status(cli_opts);
  }
  const uint16_t port = cli_opts.port;
  const uint32_t dim = cli_opts.dim;
  g_state.data_dir = cli_opts.data_dir;
  if (appdata) CreateDirectoryA((std::string(appdata) + "\\nbase").c_str(), nullptr);
  CreateDirectoryA(g_state.data_dir.c_str(), nullptr);

  auto log_step = [&](const char *msg) {
    if (!appdata) return;
    std::string lp = std::string(appdata) + "\\nbase\\studio-startup.log";
    FILE *lf = std::fopen(lp.c_str(), "a");
    if (lf) {
      std::fprintf(lf, "[%lu] %s\n", static_cast<unsigned long>(GetTickCount()), msg);
      std::fclose(lf);
    }
  };
  if (appdata) {
    std::string lp = std::string(appdata) + "\\nbase\\studio-startup.log";
    FILE *lf = std::fopen(lp.c_str(), "w");
    if (lf) std::fclose(lf);
  }
  log_step("nbase-studio starting");

  g_state.theme.init();

  /* Show instant Splash / Loading screen while opening WAL database asynchronously */
  HWND splash = nullptr;
  {
    WNDCLASSEXA swc;
    std::memset(&swc, 0, sizeof(swc));
    swc.cbSize = sizeof(swc);
    swc.lpfnWndProc = splash_wnd_proc;
    swc.hInstance = hInst;
    swc.hIcon = LoadIconA(hInst, MAKEINTRESOURCEA(1));
    swc.hCursor = LoadCursorA(nullptr, IDC_WAIT);
    swc.hbrBackground = g_state.theme.br_white;
    swc.lpszClassName = "NBaseStudioSplashWnd";
    RegisterClassExA(&swc);
    const int SW = 540, SH = 168;
    auto file_mb = [&](const char *name) -> double {
      std::string p = g_state.data_dir + "\\" + name;
      WIN32_FILE_ATTRIBUTE_DATA fad;
      if (!GetFileAttributesExA(p.c_str(), GetFileExInfoStandard, &fad)) return 0.0;
      ULARGE_INTEGER sz;
      sz.LowPart = fad.nFileSizeLow;
      sz.HighPart = fad.nFileSizeHigh;
      return static_cast<double>(sz.QuadPart) / (1024.0 * 1024.0);
    };
    char fbuf[256];
    std::snprintf(fbuf, sizeof(fbuf),
                  "nbv %.1fMB | nbi %.1fMB | nbm %.1fMB | bm25 %.1fMB | wal %.1fMB",
                  file_mb("vectors.nbv"), file_mb("hnsw.nbi"),
                  file_mb("meta.nbm"), file_mb("bm25.nbbm"), file_mb("wal.nbw"));
    g_splash_files = fbuf;
    log_step(fbuf);
    int ssx = (GetSystemMetrics(SM_CXSCREEN) - SW) / 2;
    int ssy = (GetSystemMetrics(SM_CYSCREEN) - SH) / 2;
    splash = CreateWindowExA(WS_EX_TOPMOST, "NBaseStudioSplashWnd", "nbase Studio - Loading...",
                             WS_POPUP | WS_VISIBLE, ssx, ssy, SW, SH, nullptr, nullptr, hInst, nullptr);
    if (splash) {
      ShowWindow(splash, SW_SHOWNORMAL);
      SetForegroundWindow(splash);
      UpdateWindow(splash);
      log_step("splash window shown");
    }
  }

  std::atomic<bool> load_done{false};
  std::atomic<bool> needs_hnsw_rebuild{false};
  std::atomic<int> load_phase{0};
  std::atomic<int> load_err{0};
  std::atomic<int> load_status{static_cast<int>(NBASE_OK)};
  std::string data_dir_copy = g_state.data_dir;
  double wal_mb_init = 0.0;
  {
    std::string wp = g_state.data_dir + "\\wal.nbw";
    WIN32_FILE_ATTRIBUTE_DATA fad;
    if (GetFileAttributesExA(wp.c_str(), GetFileExInfoStandard, &fad)) {
      ULARGE_INTEGER sz;
      sz.LowPart = fad.nFileSizeLow;
      sz.HighPart = fad.nFileSizeHigh;
      wal_mb_init = static_cast<double>(sz.QuadPart) / (1024.0 * 1024.0);
    }
  }
  nbase_db_t *loaded_db = nullptr;
  nbase_http_server_t *loaded_srv = nullptr;
  std::atomic<int> srv_err{0};
  log_step("before loader thread");
  std::thread loader([&, data_dir_copy, dim, port]() {
    std::string vec_path = data_dir_copy + "\\vectors.nbv";
    FILE *fp = std::fopen(vec_path.c_str(), "rb");
    nbase_set_startup_stage_cb(on_startup_stage, nullptr);
    if (fp) {
      std::fclose(fp);
      bool hnsw_dirty = false;
      nbase_status_t st = nbase_open_wal_fast(data_dir_copy.c_str(), &loaded_db, &hnsw_dirty);
      needs_hnsw_rebuild.store(hnsw_dirty);
      load_status.store(static_cast<int>(st));
      if (st != NBASE_OK) load_err.store(1);
    } else {
      nbase_config_t cfg = nbase_config_default(dim);
      nbase_status_t st = nbase_create(&cfg, &loaded_db);
      if (st == NBASE_OK) st = nbase_wal_enable(loaded_db, data_dir_copy.c_str());
      load_status.store(static_cast<int>(st));
      if (st != NBASE_OK) load_err.store(2);
    }
    if (load_err.load() == 0 && loaded_db) {
      on_startup_stage("Loading collections & starting HTTP server...", nullptr);
      nbase_http_config_t hcfg = nbase_http_config_default();
      hcfg.bind_host = "127.0.0.1";
      hcfg.port = port;
      hcfg.save_dir = data_dir_copy.c_str();
      hcfg.studio_dir = nullptr;
      if (nbase_http_server_start(loaded_db, &hcfg, &loaded_srv) != NBASE_OK) {
        hcfg.port = 0U;
        if (nbase_http_server_start(loaded_db, &hcfg, &loaded_srv) != NBASE_OK) {
          srv_err.store(1);
        }
      }
    }
    nbase_set_startup_stage_cb(nullptr, nullptr);
    load_done.store(true);
  });

  DWORD t_start = GetTickCount();
  DWORD last_upd = 0;
  int last_stage_seen = -1;
  while (!load_done.load()) {
    MSG smsg;
    while (PeekMessageA(&smsg, nullptr, 0, 0, PM_REMOVE)) {
      TranslateMessage(&smsg);
      DispatchMessageA(&smsg);
    }
    DWORD now = GetTickCount();
    int cur_stage = g_stage_id.load();
    if (cur_stage != last_stage_seen) {
      last_stage_seen = cur_stage;
      char sbuf[192];
      std::snprintf(sbuf, sizeof(sbuf), "[%.1fs] %s",
                    static_cast<double>(now - t_start) / 1000.0, g_stage_buf);
      log_step(sbuf);
    }
    if (splash && now - last_upd >= 80) {
      last_upd = now;
      g_splash_phase++;
      char pmsg[192];
      if (load_phase.load() == 1) {
        std::snprintf(pmsg, sizeof(pmsg), "4/4 Compacting %.0fMB WAL for fast next startup... %.1fs",
                      wal_mb_init, static_cast<double>(now - t_start) / 1000.0);
      } else {
        std::snprintf(pmsg, sizeof(pmsg), "%s %.1fs",
                      g_stage_buf, static_cast<double>(now - t_start) / 1000.0);
      }
      g_splash_text = pmsg;
      InvalidateRect(splash, nullptr, FALSE);
      UpdateWindow(splash);
    }
    Sleep(16);
  }
  loader.join();
  log_step(load_err.load() == 0 ? "WAL database loaded OK" : "WAL database load FAILED");

  if (load_err.load() != 0 || !loaded_db) {
    if (splash) DestroyWindow(splash);
    nbase_status_t st = static_cast<nbase_status_t>(load_status.load());
    char err_msg[640];
    std::snprintf(err_msg, sizeof(err_msg),
                  "Startup phase: %s\r\nData dir: %s\r\nError code: %d (%s)\r\n\r\nCheck disk space, file permissions, or corrupt index files.",
                  load_err.load() == 1 ? "Open existing WAL database" : "Create new WAL database",
                  g_state.data_dir.c_str(),
                  static_cast<int>(st),
                  nbase_strerror(st));
    MessageBoxA(nullptr, err_msg, "nbase Studio - Startup Error", MB_OK | MB_ICONERROR);
    return 1;
  }
  g_state.db = loaded_db;
  if (srv_err.load() != 0 || !loaded_srv) {
    if (splash) DestroyWindow(splash);
    nbase_close(g_state.db);
    MessageBoxA(nullptr, "Failed to start embedded nbase HTTP server.", "nbase Studio", MB_OK | MB_ICONERROR);
    return 1;
  }
  g_state.srv = loaded_srv;
  g_state.port = nbase_http_server_port(g_state.srv);
  std::snprintf(g_state.url, sizeof(g_state.url), "http://127.0.0.1:%u", static_cast<unsigned int>(g_state.port));
  log_step("HTTP server started");
  if (splash) {
    log_step("before DestroyWindow(splash)");
    DestroyWindow(splash);
  }

  WNDCLASSEXA wc;
  std::memset(&wc, 0, sizeof(wc));
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = wnd_proc;
  wc.hInstance = hInst;
  wc.hIcon = LoadIconA(hInst, MAKEINTRESOURCEA(1));
  wc.hCursor = LoadCursorA(nullptr, IDC_ARROW);
  wc.hbrBackground = g_state.theme.br_bg;
  wc.lpszClassName = "NBaseStudioNativeWnd";
  RegisterClassExA(&wc);

  const int W = 920, H = 700;
  int sx = (GetSystemMetrics(SM_CXSCREEN) - W) / 2;
  int sy = (GetSystemMetrics(SM_CYSCREEN) - H) / 2;
  char title[128];
  std::snprintf(title, sizeof(title), "nbase Studio v%s - " NBASE_COMPANY_NAME, nbase_version());
  g_state.hwnd_main = CreateWindowExA(0, "NBaseStudioNativeWnd", title,
                                      WS_OVERLAPPEDWINDOW,
                                      sx, sy, W, H, nullptr, nullptr, hInst, nullptr);

  RECT mcli;
  GetClientRect(g_state.hwnd_main, &mcli);
  const int cw_init = mcli.right;
  g_state.btn_open_web = ui::make_button(g_state.hwnd_main, hInst, ID_BTN_OPEN_WEB, "Open Web UI",
                                         cw_init - 222, 21, 120, 30, g_state.theme.font_bold, WS_VISIBLE | BS_OWNERDRAW);
  g_state.btn_theme = ui::make_button(g_state.hwnd_main, hInst, ID_BTN_THEME, "Dark",
                                      cw_init - 94, 21, 74, 30, g_state.theme.font_ui, WS_VISIBLE | BS_OWNERDRAW);
  const char *const *tab_labels = nbase_studio_cli::studio_tab_labels();
  for (int i = 0; i < 5; i++) {
    g_state.tab_btns[i] = ui::make_button(g_state.hwnd_main, hInst, ID_TAB_0 + i, tab_labels[i],
                                          22 + i * 116, 76, 110, 30, g_state.theme.font_ui, WS_VISIBLE | BS_OWNERDRAW);
  }

  tabs::overview::build(g_state, hInst);
  tabs::collections::build(g_state, hInst);
  tabs::vectors::build(g_state, hInst);
  tabs::search::build(g_state, hInst);
  tabs::config::build(g_state, hInst);

  engine::load_env_file(g_state);
  if (!g_state.api_token.empty() && g_state.cfg_token_edit) {
    SetWindowTextA(g_state.cfg_token_edit, g_state.api_token.c_str());
  }
  g_state.emb_models = studio_emb::load_models(g_state.data_dir);
  tabs::config::refresh_emb_combos(g_state);

  switch_tab(0);
  SetTimer(g_state.hwnd_main, ID_TIMER_STATS, 3000, nullptr);
  SetTimer(g_state.hwnd_main, ID_TIMER_SPINNER, 80, nullptr);
  (void)nCmdShow;
  ShowWindow(g_state.hwnd_main, SW_SHOWNORMAL);
  SetForegroundWindow(g_state.hwnd_main);
  UpdateWindow(g_state.hwnd_main);
  log_step("main window shown");

  std::thread bg_maint;
  const bool run_hnsw_bg = needs_hnsw_rebuild.load();
  const bool run_ckpt_bg = (wal_mb_init >= 32.0);
  if (run_hnsw_bg || run_ckpt_bg) {
    g_bg_maint_busy.store(true);
    g_bg_maint_start = GetTickCount();
    set_bg_stage(run_hnsw_bg ? "Background: Rebuilding HNSW index..." : "Background: Compacting WAL...");
    g_state.set_status(g_bg_maint_stage);
    bg_maint = std::thread([run_hnsw_bg, run_ckpt_bg, wal_mb_init]() {
      if (run_hnsw_bg && g_state.db) {
        set_bg_stage("Background: Rebuilding HNSW index (multi-threaded)...");
        (void)nbase_rebuild_hnsw_mt(g_state.db, 0U);
      }
      if (run_ckpt_bg && g_state.db) {
        char cmsg[128];
        std::snprintf(cmsg, sizeof(cmsg), "Background: Compacting %.0fMB WAL for fast next startup...", wal_mb_init);
        set_bg_stage(cmsg);
        (void)nbase_wal_checkpoint(g_state.db);
      }
      set_bg_stage("Ready (HNSW active, WAL compacted).");
      g_bg_maint_busy.store(false);
      if (g_state.hwnd_main) {
        g_state.set_status(g_bg_maint_stage, "ok");
      }
    });
  }

  MSG msg;
  while (GetMessageA(&msg, nullptr, 0, 0) > 0) {
    if (msg.message == WM_KEYDOWN) {
      const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
      const bool is_f5 = (msg.wParam == VK_F5);
      if (ctrl) {
        HWND focus = GetFocus();
        if (focus) {
          char cls[32] = {0};
          GetClassNameA(focus, cls, static_cast<int>(sizeof(cls)));
          if (std::strcmp(cls, "Edit") == 0) {
            if (msg.wParam == 'V') {
              SendMessageW(focus, WM_PASTE, 0, 0);
              continue;
            } else if (msg.wParam == 'C') {
              SendMessageW(focus, WM_COPY, 0, 0);
              continue;
            } else if (msg.wParam == 'X') {
              SendMessageW(focus, WM_CUT, 0, 0);
              continue;
            } else if (msg.wParam == 'A') {
              SendMessageW(focus, EM_SETSEL, 0, -1);
              continue;
            }
          }
        }
      }
      if (ctrl || is_f5) {
        const unsigned int key_code =
            (msg.wParam >= '0' && msg.wParam <= 'Z') ? static_cast<unsigned int>(msg.wParam) : 0U;
        const auto act = nbase_studio_cli::resolve_studio_shortcut(ctrl, key_code, is_f5);
        if (act != nbase_studio_cli::StudioShortcutAction::NONE) {
          const int tab = nbase_studio_cli::shortcut_target_tab(act);
          if (tab >= 0) {
            switch_tab(tab);
            if (act == nbase_studio_cli::StudioShortcutAction::FOCUS_SEARCH && g_state.srch_query) {
              SetFocus(g_state.srch_query);
              SendMessageW(g_state.srch_query, EM_SETSEL, 0, -1);
            }
          } else if (act == nbase_studio_cli::StudioShortcutAction::REFRESH) {
            refresh_active_tab();
          } else if (act == nbase_studio_cli::StudioShortcutAction::TOGGLE_THEME) {
            apply_theme_toggle(g_state.hwnd_main);
          }
          continue;
        }
      }
    }
    TranslateMessage(&msg);
    DispatchMessageA(&msg);
  }

  if (bg_maint.joinable()) bg_maint.join();
  g_state.theme.destroy();
  nbase_http_server_stop(g_state.srv);
  (void)nbase_wal_checkpoint(g_state.db);
  nbase_close(g_state.db);
  return 0;
}

}  // namespace win_studio

#endif  // _WIN32
#endif  // NBASE_WIN_STUDIO_MAIN_HPP
