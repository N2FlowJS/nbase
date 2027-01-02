#ifndef NBASE_WIN_STUDIO_UI_HPP
#define NBASE_WIN_STUDIO_UI_HPP

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>

#ifdef NBASE_HAS_NUI
#include "nui_win32.hpp"
#endif

#include "../../studio_cli.hpp"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>

namespace win_studio::ui {

struct Theme {
  COLORREF navy = RGB(11, 60, 120);
  COLORREF navy_text = RGB(11, 60, 120);
  COLORREF primary = RGB(11, 60, 120);
  COLORREF primary_text = RGB(255, 255, 255);
  COLORREF accent = RGB(220, 38, 38);
  COLORREF bg = RGB(243, 245, 248);
  COLORREF border = RGB(213, 220, 230);
  COLORREF white = RGB(255, 255, 255);
  COLORREF surface_muted = RGB(248, 250, 252);
  COLORREF text = RGB(30, 41, 59);
  COLORREF muted = RGB(100, 116, 139);
  COLORREF green_bg = RGB(236, 253, 245);
  COLORREF green_bd = RGB(110, 231, 183);
  COLORREF green_tx = RGB(4, 120, 87);
  bool dark = false;

  HFONT font_ui = nullptr;
  HFONT font_bold = nullptr;
  HFONT font_title = nullptr;
  HFONT font_mono = nullptr;
  HBRUSH br_bg = nullptr;
  HBRUSH br_white = nullptr;
  HBRUSH br_navy = nullptr;
  bool font_loaded_reg = false;
  bool font_loaded_bold = false;

  static bool try_add_font(const char *path) {
    DWORD attr = GetFileAttributesA(path);
    if (attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_DIRECTORY) != 0) return false;
    return AddFontResourceExA(path, FR_PRIVATE, nullptr) > 0;
  }

  static bool load_disk_font(const char *filename) {
#ifdef NBASE_HAS_NUI
    return nui::win32::load_disk_font("nbase", filename);
#else
    char exe_path[512] = {0};
    DWORD elen = GetModuleFileNameA(nullptr, exe_path, static_cast<DWORD>(sizeof(exe_path) - 1));
    char cand[512];
    if (elen > 0) {
      char *slash = std::strrchr(exe_path, '\\');
      if (slash) {
        *slash = '\0';
        std::snprintf(cand, sizeof(cand), "%s\\..\\share\\nbase\\studio\\fonts\\%s", exe_path, filename);
        if (try_add_font(cand)) return true;
        std::snprintf(cand, sizeof(cand), "%s\\studio\\fonts\\%s", exe_path, filename);
        if (try_add_font(cand)) return true;
      }
    }
    const char *local_app = std::getenv("LOCALAPPDATA");
    if (local_app && local_app[0] != '\0') {
      std::snprintf(cand, sizeof(cand), "%s\\nbase\\share\\nbase\\studio\\fonts\\%s", local_app, filename);
      if (try_add_font(cand)) return true;
    }
    std::snprintf(cand, sizeof(cand), "..\\share\\nbase\\studio\\fonts\\%s", filename);
    if (try_add_font(cand)) return true;
    std::snprintf(cand, sizeof(cand), "share\\nbase\\studio\\fonts\\%s", filename);
    if (try_add_font(cand)) return true;
    std::snprintf(cand, sizeof(cand), "studio\\fonts\\%s", filename);
    return try_add_font(cand);
#endif
  }

  void init() {
    font_loaded_reg = load_disk_font("Prompt-Regular.ttf");
    font_loaded_bold = load_disk_font("Prompt-Bold.ttf");
    const wchar_t *ui_face = (font_loaded_reg || font_loaded_bold) ? L"Prompt" : L"Segoe UI";
    font_ui = CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                          OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                          DEFAULT_PITCH | FF_SWISS, ui_face);
    font_bold = CreateFontW(-12, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                            DEFAULT_PITCH | FF_SWISS, ui_face);
    font_title = CreateFontW(-18, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                             OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                             DEFAULT_PITCH | FF_SWISS, ui_face);
    font_mono = CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                            FIXED_PITCH | FF_MODERN, L"Consolas");
    br_bg = CreateSolidBrush(bg);
    br_white = CreateSolidBrush(white);
    br_navy = CreateSolidBrush(navy);
  }

#ifdef NBASE_HAS_NUI
  nui::Palette nui_palette() const {
    return dark ? nui::dark_palette() : nui::light_palette();
  }
#endif

  void set_dark(bool enable) {
    dark = enable;
#ifdef NBASE_HAS_NUI
    const nui_palette_rgb_t p = dark ? nui_palette_dark() : nui_palette_light();
    bg = RGB(p.bg.r, p.bg.g, p.bg.b);
    white = RGB(p.surface.r, p.surface.g, p.surface.b);
    surface_muted = RGB(p.surface_muted.r, p.surface_muted.g, p.surface_muted.b);
    border = RGB(p.border.r, p.border.g, p.border.b);
    text = RGB(p.text.r, p.text.g, p.text.b);
    muted = RGB(p.text_muted.r, p.text_muted.g, p.text_muted.b);
    navy_text = RGB(p.accent_text.r, p.accent_text.g, p.accent_text.b);
    primary = RGB(p.primary.r, p.primary.g, p.primary.b);
    primary_text = RGB(p.primary_text.r, p.primary_text.g, p.primary_text.b);
    green_bg = RGB(p.ok_bg.r, p.ok_bg.g, p.ok_bg.b);
    green_bd = RGB(p.ok_border.r, p.ok_border.g, p.ok_border.b);
    green_tx = RGB(p.ok_text.r, p.ok_text.g, p.ok_text.b);
#else
    if (dark) {
      bg = RGB(11, 17, 32);
      white = RGB(17, 24, 39);
      surface_muted = RGB(15, 23, 42);
      border = RGB(30, 41, 59);
      text = RGB(226, 232, 240);
      muted = RGB(148, 163, 184);
      navy_text = RGB(125, 211, 252);
      primary = RGB(3, 105, 161);
      primary_text = RGB(255, 255, 255);
      green_bg = RGB(6, 78, 59);
      green_bd = RGB(5, 150, 105);
      green_tx = RGB(110, 231, 183);
    } else {
      bg = RGB(243, 245, 248);
      white = RGB(255, 255, 255);
      surface_muted = RGB(248, 250, 252);
      border = RGB(213, 220, 230);
      text = RGB(30, 41, 59);
      muted = RGB(100, 116, 139);
      navy_text = RGB(11, 60, 120);
      primary = RGB(11, 60, 120);
      primary_text = RGB(255, 255, 255);
      green_bg = RGB(236, 253, 245);
      green_bd = RGB(110, 231, 183);
      green_tx = RGB(4, 120, 87);
    }
#endif
    if (br_bg) DeleteObject(br_bg);
    if (br_white) DeleteObject(br_white);
    br_bg = CreateSolidBrush(bg);
    br_white = CreateSolidBrush(white);
  }

  void destroy() {
    if (font_ui) DeleteObject(font_ui);
    if (font_bold) DeleteObject(font_bold);
    if (font_title) DeleteObject(font_title);
    if (font_mono) DeleteObject(font_mono);
    if (br_bg) DeleteObject(br_bg);
    if (br_white) DeleteObject(br_white);
    if (br_navy) DeleteObject(br_navy);
    font_ui = font_bold = font_title = font_mono = nullptr;
    br_bg = br_white = br_navy = nullptr;
    font_loaded_reg = font_loaded_bold = false;
  }
};

struct ControlGroup {
  std::vector<HWND> items;

  HWND add(HWND hwnd, HFONT font = nullptr) {
    if (hwnd && font) {
      SendMessageA(hwnd, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    }
    if (hwnd) {
      items.push_back(hwnd);
    }
    return hwnd;
  }

  void set_visible(bool visible) const {
    const int cmd = visible ? SW_SHOW : SW_HIDE;
    for (HWND h : items) {
      if (h) ShowWindow(h, cmd);
    }
  }
};

inline void draw_stripe(HDC hdc, int width, const Theme &t) {
#ifdef NBASE_HAS_NUI
  nui::draw_stripe(hdc, width, t.nui_palette());
#else
  RECT s1 = {0, 0, (width * 3) / 4, 4};
  RECT s2 = {(width * 3) / 4, 0, width, 4};
  FillRect(hdc, &s1, t.br_navy);
  HBRUSH br_acc = CreateSolidBrush(t.accent);
  FillRect(hdc, &s2, br_acc);
  DeleteObject(br_acc);
#endif
}

inline void draw_card(HDC hdc, int x, int y, int w, int h, const Theme &t) {
  RECT rc = {x, y, x + w, y + h};
#ifdef NBASE_HAS_NUI
  nui::win32::draw_card(hdc, rc, t.nui_palette());
#else
  FillRect(hdc, &rc, t.br_white);
  HPEN pen = CreatePen(PS_SOLID, 1, t.border);
  HGDIOBJ old_pen = SelectObject(hdc, pen);
  HGDIOBJ old_br = SelectObject(hdc, GetStockObject(NULL_BRUSH));
  Rectangle(hdc, x, y, x + w, y + h);
  SelectObject(hdc, old_br);
  SelectObject(hdc, old_pen);
  DeleteObject(pen);
  RECT accent = {x, y, x + 4, y + h};
  FillRect(hdc, &accent, t.br_navy);
#endif
}

#ifdef NBASE_HAS_NUI
inline nui_tone_t to_nui_tone(const char *tone) {
  if (!tone) return NUI_TONE_NEUTRAL;
  if (std::strcmp(tone, "ok") == 0) return NUI_TONE_OK;
  if (std::strcmp(tone, "err") == 0) return NUI_TONE_ERR;
  if (std::strcmp(tone, "warn") == 0) return NUI_TONE_WARN;
  return NUI_TONE_NEUTRAL;
}
#endif

inline void draw_badge_tone(HDC hdc, const RECT &rc, const char *text, const char *tone, const Theme &t) {
#ifdef NBASE_HAS_NUI
  wchar_t wbuf[128] = {0};
  if (text) {
    MultiByteToWideChar(CP_UTF8, 0, text, -1, wbuf, static_cast<int>(sizeof(wbuf) / sizeof(wbuf[0])));
  }
  nui::win32::draw_badge_tone(hdc, rc, wbuf, t.font_bold, t.nui_palette(), to_nui_tone(tone));
#else
  (void)tone;
  HBRUSH br = CreateSolidBrush(t.green_bg);
  HPEN pen = CreatePen(PS_SOLID, 1, t.green_bd);
  FillRect(hdc, &rc, br);
  HGDIOBJ old_pen = SelectObject(hdc, pen);
  HGDIOBJ old_br = SelectObject(hdc, GetStockObject(NULL_BRUSH));
  Rectangle(hdc, rc.left, rc.top, rc.right, rc.bottom);
  SelectObject(hdc, old_br);
  SelectObject(hdc, old_pen);
  DeleteObject(br);
  DeleteObject(pen);
  HGDIOBJ old_font = SelectObject(hdc, t.font_bold);
  SetTextColor(hdc, t.green_tx);
  RECT copy = rc;
  DrawTextA(hdc, text ? text : "", -1, &copy, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
  SelectObject(hdc, old_font);
#endif
}

inline void draw_badge(HDC hdc, const RECT &rc, const char *text, const Theme &t) {
  draw_badge_tone(hdc, rc, text, "ok", t);
}

inline void draw_toast(HDC hdc, const RECT &rc, const char *text, const char *tone, const Theme &t) {
#ifdef NBASE_HAS_NUI
  wchar_t wbuf[256] = {0};
  if (text) {
    MultiByteToWideChar(CP_UTF8, 0, text, -1, wbuf, static_cast<int>(sizeof(wbuf) / sizeof(wbuf[0])));
  }
  nui::win32::Win32Theme nt;
  nt.palette = t.nui_palette();
  nt.dark = t.dark;
  nt.font_bold = t.font_bold;
  nui::win32::draw_toast(hdc, rc, wbuf, nt, to_nui_tone(tone));
#else
  (void)tone;
  HBRUSH br_fill = CreateSolidBrush(t.surface_muted);
  HBRUSH br_bd = CreateSolidBrush(t.border);
  FillRect(hdc, &rc, br_fill);
  FrameRect(hdc, &rc, br_bd);
  DeleteObject(br_bd);
  DeleteObject(br_fill);
  HGDIOBJ old_font = SelectObject(hdc, t.font_ui);
  SetTextColor(hdc, t.muted);
  RECT inner = {rc.left + 10, rc.top + 2, rc.right - 10, rc.bottom - 2};
  DrawTextA(hdc, text ? text : "", -1, &inner, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
  SelectObject(hdc, old_font);
#endif
}

inline void draw_alert(
    HDC hdc,
    const RECT &rc,
    const char *title,
    const char *description,
    const char *tone,
    const Theme &t) {
#ifdef NBASE_HAS_NUI
  wchar_t wtitle[160] = {0};
  wchar_t wdesc[320] = {0};
  if (title) {
    MultiByteToWideChar(CP_UTF8, 0, title, -1, wtitle, static_cast<int>(sizeof(wtitle) / sizeof(wtitle[0])));
  }
  if (description) {
    MultiByteToWideChar(CP_UTF8, 0, description, -1, wdesc, static_cast<int>(sizeof(wdesc) / sizeof(wdesc[0])));
  }
  nui::win32::Win32Theme nt;
  nt.palette = t.nui_palette();
  nt.dark = t.dark;
  nt.font_bold = t.font_bold;
  nt.font_ui = t.font_ui;
  nui::win32::draw_alert(hdc, rc, wtitle, wdesc, nt, to_nui_tone(tone));
#else
  (void)tone;
  HBRUSH br_fill = CreateSolidBrush(t.surface_muted);
  HBRUSH br_bd = CreateSolidBrush(t.border);
  FillRect(hdc, &rc, br_fill);
  FrameRect(hdc, &rc, br_bd);
  DeleteObject(br_bd);
  DeleteObject(br_fill);
  RECT bar = {rc.left, rc.top, (rc.left + 4 < rc.right) ? (rc.left + 4) : rc.right, rc.bottom};
  FillRect(hdc, &bar, t.br_navy);
  HGDIOBJ old_font = SelectObject(hdc, t.font_bold);
  SetTextColor(hdc, t.text);
  RECT trc = {rc.left + 14, rc.top + 8, rc.right - 10, (rc.top + 26 < rc.bottom) ? (rc.top + 26) : rc.bottom};
  DrawTextA(hdc, title ? title : "", -1, &trc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
  if (description && description[0] != '\0' && rc.top + 28 < rc.bottom) {
    SelectObject(hdc, t.font_ui);
    RECT drc = {rc.left + 14, rc.top + 28, rc.right - 10, rc.bottom - 6};
    DrawTextA(hdc, description, -1, &drc, DT_LEFT | DT_TOP | DT_WORDBREAK | DT_NOPREFIX);
  }
  SelectObject(hdc, old_font);
#endif
}

inline void draw_empty_state(HDC hdc, const RECT &rc, const char *title, const char *description, const Theme &t) {
#ifdef NBASE_HAS_NUI
  wchar_t wtitle[160] = {0};
  wchar_t wdesc[320] = {0};
  if (title) {
    MultiByteToWideChar(CP_UTF8, 0, title, -1, wtitle, static_cast<int>(sizeof(wtitle) / sizeof(wtitle[0])));
  }
  if (description) {
    MultiByteToWideChar(CP_UTF8, 0, description, -1, wdesc, static_cast<int>(sizeof(wdesc) / sizeof(wdesc[0])));
  }
  nui::win32::Win32Theme nt;
  nt.palette = t.nui_palette();
  nt.dark = t.dark;
  nt.font_bold = t.font_bold;
  nt.font_ui = t.font_ui;
  nui::win32::draw_empty_state(hdc, rc, wtitle, wdesc, nt);
#else
  HBRUSH br_fill = CreateSolidBrush(t.surface_muted);
  FillRect(hdc, &rc, br_fill);
  DeleteObject(br_fill);
  HPEN pen = CreatePen(PS_DASH, 1, t.border);
  HGDIOBJ old_pen = SelectObject(hdc, pen);
  HGDIOBJ old_br = SelectObject(hdc, GetStockObject(NULL_BRUSH));
  int old_bk = SetBkMode(hdc, TRANSPARENT);
  Rectangle(hdc, rc.left, rc.top, rc.right, rc.bottom);
  SelectObject(hdc, old_br);
  SelectObject(hdc, old_pen);
  DeleteObject(pen);
  int mid_y = rc.top + ((rc.bottom - rc.top) / 2);
  bool has_desc = (description && description[0] != '\0');
  HGDIOBJ old_font = SelectObject(hdc, t.font_bold);
  SetTextColor(hdc, t.text);
  RECT t_rc = {rc.left + 16, has_desc ? (mid_y - 22) : (mid_y - 11), rc.right - 16, has_desc ? (mid_y - 2) : (mid_y + 11)};
  DrawTextA(hdc, title ? title : "", -1, &t_rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
  if (has_desc) {
    SelectObject(hdc, t.font_ui);
    SetTextColor(hdc, t.muted);
    RECT d_rc = {rc.left + 16, mid_y + 2, rc.right - 16, rc.bottom - 10};
    DrawTextA(hdc, description, -1, &d_rc, DT_CENTER | DT_TOP | DT_WORDBREAK);
  }
  SetBkMode(hdc, old_bk);
  SelectObject(hdc, old_font);
#endif
}

inline void draw_progress(HDC hdc, int x, int y, int w, int h, const char *label, double pct, const Theme &t) {
#ifdef NBASE_HAS_NUI
  wchar_t wlabel[160] = {0};
  if (label) {
    MultiByteToWideChar(CP_UTF8, 0, label, -1, wlabel, static_cast<int>(sizeof(wlabel) / sizeof(wlabel[0])));
  }
  nui::win32::Win32Theme nt;
  nt.palette = t.nui_palette();
  nt.dark = t.dark;
  nt.font_bold = t.font_bold;
  nt.font_mono = t.font_mono;
  RECT rc = {x, y, x + w, y + h};
  nui::win32::draw_progress_bar(hdc, rc, wlabel, pct, nt);
#else
  double clamped = pct;
  if (!(clamped == clamped)) clamped = 0.0;
  if (clamped < 0.0) clamped = 0.0;
  if (clamped > 100.0) clamped = 100.0;
  int pct_int = static_cast<int>(clamped + 0.5);
  HGDIOBJ old_font = SelectObject(hdc, t.font_ui);
  SetTextColor(hdc, t.muted);
  RECT rt = {x, y, x + w - 44, y + 16};
  DrawTextA(hdc, label ? label : "", -1, &rt, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
  char pbuf[16];
  std::snprintf(pbuf, sizeof(pbuf), "%d%%", pct_int);
  SelectObject(hdc, t.font_mono);
  RECT rp = {x + w - 44, y, x + w, y + 16};
  DrawTextA(hdc, pbuf, -1, &rp, DT_RIGHT | DT_SINGLELINE);
  SelectObject(hdc, old_font);
  int top = y + 18;
  int bot = (top + 8 <= y + h) ? (top + 8) : (y + h);
  if (bot > top) {
    RECT track = {x, top, x + w, bot};
    HBRUSH tbr = CreateSolidBrush(t.border);
    FillRect(hdc, &track, tbr);
    DeleteObject(tbr);
    int fw = (w * pct_int) / 100;
    if (fw > 0) {
      RECT fill = {x, top, x + fw, bot};
      HBRUSH fbr = CreateSolidBrush(t.primary);
      FillRect(hdc, &fill, fbr);
      DeleteObject(fbr);
    }
  }
#endif
}

inline void draw_kv_item(
    HDC hdc,
    int x,
    int y,
    int w,
    int h,
    const char *key,
    const char *value,
    const Theme &t) {
#ifdef NBASE_HAS_NUI
  wchar_t wkey[128] = {0};
  wchar_t wval[256] = {0};
  if (key) {
    MultiByteToWideChar(CP_UTF8, 0, key, -1, wkey, static_cast<int>(sizeof(wkey) / sizeof(wkey[0])));
  }
  if (value) {
    MultiByteToWideChar(CP_UTF8, 0, value, -1, wval, static_cast<int>(sizeof(wval) / sizeof(wval[0])));
  }
  nui::win32::Win32Theme nt;
  nt.palette = t.nui_palette();
  nt.dark = t.dark;
  nt.font_bold = t.font_bold;
  nt.font_mono = t.font_mono;
  RECT rc = {x, y, x + w, y + h};
  nui::win32::draw_kv_item(hdc, rc, wkey, wval, nt);
#else
  RECT rc = {x, y, x + w, y + h};
  HBRUSH br_fill = CreateSolidBrush(t.surface_muted);
  HBRUSH br_bd = CreateSolidBrush(t.border);
  FillRect(hdc, &rc, br_fill);
  FrameRect(hdc, &rc, br_bd);
  DeleteObject(br_bd);
  DeleteObject(br_fill);
  HGDIOBJ old_font = SelectObject(hdc, t.font_mono);
  SetTextColor(hdc, t.muted);
  RECT k_rc = {x + 10, y + 6, x + w - 10, y + 20};
  DrawTextA(hdc, key ? key : "", -1, &k_rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
  SelectObject(hdc, t.font_bold);
  SetTextColor(hdc, t.text);
  const char *disp = (value && value[0]) ? value : "-";
  RECT v_rc = {x + 10, y + 20, x + w - 10, y + h - 4};
  DrawTextA(hdc, disp, -1, &v_rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
  SelectObject(hdc, old_font);
#endif
}

inline void draw_owner_button(
    const DRAWITEMSTRUCT *dis,
    bool is_primary,
    const Theme &t,
    bool is_danger = false) {
#ifdef NBASE_HAS_NUI
  wchar_t wtxt[64] = {0};
  GetWindowTextW(dis->hwndItem, wtxt, static_cast<int>(sizeof(wtxt) / sizeof(wtxt[0])));
  nui::win32::Win32Theme nt;
  nt.palette = t.nui_palette();
  nt.dark = t.dark;
  nt.font_bold = t.font_bold;
  nt.font_ui = t.font_ui;
  nt.font_mono = t.font_mono;
  const nui_button_variant_t variant =
      is_danger ? NUI_BTN_DANGER : (is_primary ? NUI_BTN_PRIMARY : NUI_BTN_SECONDARY);
  nui::win32::draw_button(dis->hDC, dis->rcItem, wtxt, variant, nt,
                          (dis->itemState & ODS_DISABLED) != 0U);
#else
  HDC hdc = dis->hDC;
  RECT rc = dis->rcItem;
  const COLORREF fill_c = is_danger ? t.accent : (is_primary ? t.primary : t.white);
  const COLORREF bd_c = is_danger ? t.accent : (is_primary ? t.primary : t.border);
  const COLORREF tx_c = (is_danger || is_primary) ? t.primary_text : t.text;
  HBRUSH bg = CreateSolidBrush(fill_c);
  HPEN bd = CreatePen(PS_SOLID, 1, bd_c);
  FillRect(hdc, &rc, bg);
  HGDIOBJ old_pen = SelectObject(hdc, bd);
  HGDIOBJ old_br = SelectObject(hdc, GetStockObject(NULL_BRUSH));
  Rectangle(hdc, rc.left, rc.top, rc.right, rc.bottom);
  SelectObject(hdc, old_br);
  SelectObject(hdc, old_pen);
  DeleteObject(bg);
  DeleteObject(bd);

  char txt[64] = {0};
  GetWindowTextA(dis->hwndItem, txt, static_cast<int>(sizeof(txt)));
  SetBkMode(hdc, TRANSPARENT);
  SetTextColor(hdc, tx_c);
  HGDIOBJ old_font = SelectObject(hdc, (is_primary || is_danger) ? t.font_bold : t.font_ui);
  DrawTextA(hdc, txt, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
  SelectObject(hdc, old_font);
#endif
}

inline void draw_tab_button(const DRAWITEMSTRUCT *dis, bool active, const Theme &t) {
#ifdef NBASE_HAS_NUI
  wchar_t wtxt[64] = {0};
  GetWindowTextW(dis->hwndItem, wtxt, static_cast<int>(sizeof(wtxt) / sizeof(wtxt[0])));
  nui::win32::Win32Theme nt;
  nt.palette = t.nui_palette();
  nt.dark = t.dark;
  nt.font_bold = t.font_bold;
  nt.font_ui = t.font_ui;
  nt.font_mono = t.font_mono;
  nui::win32::draw_tab_item(dis->hDC, dis->rcItem, wtxt, active, nt);
#else
  draw_owner_button(dis, active, t);
#endif
}

inline void draw_table_header(
    HDC hdc,
    const RECT &rc,
    const char *const *cells,
    size_t count,
    const Theme &t) {
#ifdef NBASE_HAS_NUI
  if (!cells || count == 0U) return;
  std::vector<std::wstring> wbuf(count);
  std::vector<const wchar_t *> wptrs(count);
  for (size_t i = 0U; i < count; i++) {
    const char *src = cells[i] ? cells[i] : "";
    int n = MultiByteToWideChar(CP_UTF8, 0, src, -1, nullptr, 0);
    if (n > 1) {
      wbuf[i].resize(static_cast<size_t>(n - 1));
      MultiByteToWideChar(CP_UTF8, 0, src, -1, &wbuf[i][0], n);
    }
    wptrs[i] = wbuf[i].c_str();
  }
  nui::win32::Win32Theme nt;
  nt.palette = t.nui_palette();
  nt.dark = t.dark;
  nt.font_bold = t.font_bold;
  nt.font_ui = t.font_ui;
  nt.font_mono = t.font_mono;
  nui::win32::draw_table_row(hdc, rc, wptrs.data(), count, nt, true, false);
#else
  HBRUSH br_fill = CreateSolidBrush(t.surface_muted);
  HBRUSH br_bd = CreateSolidBrush(t.border);
  FillRect(hdc, &rc, br_fill);
  FrameRect(hdc, &rc, br_bd);
  DeleteObject(br_bd);
  DeleteObject(br_fill);
  if (!cells || count == 0U) return;
  int col_w = (rc.right - rc.left - 16) / static_cast<int>(count);
  HGDIOBJ old_font = SelectObject(hdc, t.font_mono);
  SetBkMode(hdc, TRANSPARENT);
  SetTextColor(hdc, t.muted);
  for (size_t i = 0U; i < count; i++) {
    RECT cell_rc = {rc.left + 8 + static_cast<int>(i) * col_w, rc.top, rc.left + 8 + static_cast<int>(i + 1U) * col_w, rc.bottom};
    DrawTextA(hdc, cells[i] ? cells[i] : "", -1, &cell_rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
  }
  SelectObject(hdc, old_font);
#endif
}

#ifdef NBASE_HAS_NUI
inline nui::win32::Win32Theme make_nui_theme(const Theme &t) {
  nui::win32::Win32Theme nt;
  nt.palette = t.nui_palette();
  nt.dark = t.dark;
  nt.font_ui = t.font_ui;
  nt.font_bold = t.font_bold;
  nt.font_mono = t.font_mono;
  return nt;
}

inline std::wstring utf8_to_wide_local(const char *src) {
  if (!src || src[0] == '\0') return std::wstring();
  int n = MultiByteToWideChar(CP_UTF8, 0, src, -1, nullptr, 0);
  if (n <= 1) return std::wstring();
  std::wstring w(static_cast<size_t>(n - 1), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, src, -1, &w[0], n);
  return w;
}
#endif

inline void draw_divider(
    HDC hdc,
    const RECT &rc,
    const char *label,
    const Theme &t) {
#ifdef NBASE_HAS_NUI
  const nui::win32::Win32Theme nt = make_nui_theme(t);
  std::wstring wl = utf8_to_wide_local(label);
  nui::win32::draw_divider(hdc, rc, nt, label ? wl.c_str() : nullptr);
#else
  int mid_y = (rc.top + rc.bottom) / 2;
  HPEN pen = CreatePen(PS_SOLID, 1, t.border);
  HGDIOBJ old_pen = SelectObject(hdc, pen);
  if (label && label[0] != '\0' && (rc.right - rc.left) > 120) {
    int old_bk = SetBkMode(hdc, TRANSPARENT);
    HGDIOBJ old_font = SelectObject(hdc, t.font_bold ? t.font_bold : t.font_ui);
    SetTextColor(hdc, t.muted);
    RECT mrc = {0, 0, rc.right - rc.left, rc.bottom - rc.top};
    DrawTextA(hdc, label, -1, &mrc, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
    int lw = mrc.right - mrc.left;
    RECT lrc = {rc.left, rc.top, rc.left + lw, rc.bottom};
    DrawTextA(hdc, label, -1, &lrc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    int line_x = rc.left + lw + 10;
    if (line_x < rc.right) {
      MoveToEx(hdc, line_x, mid_y, nullptr);
      LineTo(hdc, rc.right, mid_y);
    }
    SetBkMode(hdc, old_bk);
    SelectObject(hdc, old_font);
  } else {
    MoveToEx(hdc, rc.left, mid_y, nullptr);
    LineTo(hdc, rc.right, mid_y);
  }
  SelectObject(hdc, old_pen);
  DeleteObject(pen);
#endif
}

inline void draw_toolbar(
    HDC hdc,
    int x,
    int y,
    int w,
    int h,
    const Theme &t,
    const char *title = nullptr) {
  RECT rc = {x, y, x + w, y + h};
#ifdef NBASE_HAS_NUI
  const nui::win32::Win32Theme nt = make_nui_theme(t);
  std::wstring wt = utf8_to_wide_local(title);
  nui::win32::draw_toolbar(hdc, rc, nt, title ? wt.c_str() : nullptr);
#else
  HBRUSH br_fill = CreateSolidBrush(t.surface_muted);
  HBRUSH br_bd = CreateSolidBrush(t.border);
  FillRect(hdc, &rc, br_fill);
  FrameRect(hdc, &rc, br_bd);
  DeleteObject(br_bd);
  DeleteObject(br_fill);
  if (title && title[0] != '\0' && w > 24) {
    int old_bk = SetBkMode(hdc, TRANSPARENT);
    HGDIOBJ old_font = SelectObject(hdc, t.font_bold ? t.font_bold : t.font_ui);
    SetTextColor(hdc, t.muted);
    RECT trc = {rc.left + 12, rc.top, rc.right - 12, rc.bottom};
    DrawTextA(hdc, title, -1, &trc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    SetBkMode(hdc, old_bk);
    SelectObject(hdc, old_font);
  }
#endif
}

inline void draw_list_item(
    HDC hdc,
    const RECT &rc,
    const char *title,
    const char *subtitle,
    const char *badge_text,
    const char *tone,
    const Theme &t,
    bool selected = false) {
#ifdef NBASE_HAS_NUI
  const nui::win32::Win32Theme nt = make_nui_theme(t);
  std::wstring wt = utf8_to_wide_local(title);
  std::wstring ws = utf8_to_wide_local(subtitle);
  std::wstring wb = utf8_to_wide_local(badge_text);
  nui::win32::draw_list_item(
      hdc, rc, wt.c_str(), ws.empty() ? nullptr : ws.c_str(), wb.empty() ? nullptr : wb.c_str(), to_nui_tone(tone), nt, selected);
#else
  COLORREF bg = selected ? (t.dark ? RGB(30, 58, 95) : RGB(239, 246, 255)) : t.surface_muted;
  HBRUSH br_fill = CreateSolidBrush(bg);
  HBRUSH br_bd = CreateSolidBrush(selected ? t.primary : t.border);
  FillRect(hdc, &rc, br_fill);
  FrameRect(hdc, &rc, br_bd);
  DeleteObject(br_bd);
  DeleteObject(br_fill);
  if (selected && (rc.right - rc.left) > 8) {
    RECT s_rc = {rc.left, rc.top, rc.left + 3, rc.bottom};
    HBRUSH br_acc = CreateSolidBrush(t.primary);
    FillRect(hdc, &s_rc, br_acc);
    DeleteObject(br_acc);
  }
  int old_bk = SetBkMode(hdc, TRANSPARENT);
  HGDIOBJ old_font = SelectObject(hdc, t.font_bold ? t.font_bold : t.font_ui);
  int text_right = rc.right - 12;
  if (badge_text && badge_text[0] != '\0' && (rc.right - rc.left) > 160) {
    RECT brc = {rc.right - 116, (rc.top + rc.bottom) / 2 - 11, rc.right - 12, (rc.top + rc.bottom) / 2 + 11};
    const bool is_ok = tone && std::strcmp(tone, "ok") == 0;
    const bool is_err = tone && std::strcmp(tone, "err") == 0;
    COLORREF pbg = is_ok ? t.green_bg : (is_err ? RGB(254, 226, 226) : RGB(241, 245, 249));
    COLORREF ptx = is_ok ? t.green_tx : (is_err ? t.accent : t.muted);
    HBRUSH pbr = CreateSolidBrush(pbg);
    FillRect(hdc, &brc, pbr);
    DeleteObject(pbr);
    SetTextColor(hdc, ptx);
    DrawTextA(hdc, badge_text, -1, &brc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    text_right = brc.left - 8;
  }
  SetTextColor(hdc, t.text);
  RECT trc = {rc.left + 12, rc.top + 6, text_right, (subtitle && subtitle[0]) ? ((rc.top + rc.bottom) / 2) : (rc.bottom - 6)};
  DrawTextA(hdc, title ? title : "", -1, &trc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
  if (subtitle && subtitle[0] != '\0') {
    SelectObject(hdc, t.font_ui);
    SetTextColor(hdc, t.muted);
    RECT src = {rc.left + 12, (rc.top + rc.bottom) / 2, text_right, rc.bottom - 6};
    DrawTextA(hdc, subtitle, -1, &src, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
  }
  SetBkMode(hdc, old_bk);
  SelectObject(hdc, old_font);
#endif
}

inline void draw_pagination(
    HDC hdc,
    const RECT &rc,
    const char *info_text,
    const Theme &t) {
#ifdef NBASE_HAS_NUI
  const nui::win32::Win32Theme nt = make_nui_theme(t);
  std::wstring wi = utf8_to_wide_local(info_text);
  nui::win32::draw_pagination(hdc, rc, wi.c_str(), nt);
#else
  HBRUSH br_fill = CreateSolidBrush(t.surface_muted);
  HBRUSH br_bd = CreateSolidBrush(t.border);
  FillRect(hdc, &rc, br_fill);
  FrameRect(hdc, &rc, br_bd);
  DeleteObject(br_bd);
  DeleteObject(br_fill);
  if (info_text && info_text[0] != '\0' && (rc.right - rc.left) > 32) {
    int old_bk = SetBkMode(hdc, TRANSPARENT);
    HGDIOBJ old_font = SelectObject(hdc, t.font_mono ? t.font_mono : t.font_ui);
    SetTextColor(hdc, t.muted);
    RECT trc = {rc.left + 12, rc.top, rc.right - 12, rc.bottom};
    DrawTextA(hdc, info_text, -1, &trc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    SetBkMode(hdc, old_bk);
    SelectObject(hdc, old_font);
  }
#endif
}

inline HWND make_label(HWND parent, HINSTANCE hInst, const char *text, int x, int y, int w, int h,
                       HFONT font, DWORD extra_style = 0) {
  HWND ctrl = CreateWindowExA(0, "STATIC", text, WS_CHILD | SS_NOPREFIX | extra_style, x, y, w, h, parent,
                              nullptr, hInst, nullptr);
  if (ctrl && font) SendMessageA(ctrl, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
  return ctrl;
}

inline HWND make_button(HWND parent, HINSTANCE hInst, int id, const char *text, int x, int y, int w,
                        int h, HFONT font, DWORD extra_style = 0) {
  HWND ctrl = CreateWindowExA(0, "BUTTON", text, WS_CHILD | BS_OWNERDRAW | extra_style, x, y, w, h, parent,
                              reinterpret_cast<HMENU>(static_cast<intptr_t>(id)), hInst, nullptr);
  if (ctrl && font) SendMessageA(ctrl, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
  return ctrl;
}

inline HWND make_edit(HWND parent, HINSTANCE hInst, const char *text, int x, int y, int w, int h,
                      HFONT font, DWORD extra_style = ES_AUTOHSCROLL) {
  DWORD style = WS_CHILD | WS_TABSTOP | extra_style;
  if ((extra_style & ES_MULTILINE) == 0) style |= ES_AUTOHSCROLL;
  int wlen = text ? MultiByteToWideChar(CP_UTF8, 0, text, -1, nullptr, 0) : 0;
  std::wstring wtext;
  if (wlen > 0) {
    wtext.resize(static_cast<size_t>(wlen));
    MultiByteToWideChar(CP_UTF8, 0, text, -1, wtext.data(), wlen);
  }
  HWND ctrl = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", wtext.c_str(), style, x, y, w, h,
                              parent, nullptr, hInst, nullptr);
  if (ctrl && font) SendMessageW(ctrl, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
  return ctrl;
}

inline void draw_search_box(HDC hdc, int x, int y, int w, int h, bool has_text, const Theme &t) {
  RECT rc = {x, y, x + w, y + h};
#ifdef NBASE_HAS_NUI
  const nui::win32::Win32Theme nt = make_nui_theme(t);
  nui::win32::draw_search_box(hdc, rc, L"", has_text ? L" " : L"", nt);
#else
  (void)has_text;
  HBRUSH br_bd = CreateSolidBrush(t.border);
  FillRect(hdc, &rc, t.br_white);
  FrameRect(hdc, &rc, br_bd);
  DeleteObject(br_bd);
#endif
}

inline HWND make_search_edit(
    HWND parent,
    HINSTANCE hInst,
    int x,
    int y,
    int w,
    int h,
    HFONT font,
    const char *placeholder) {
#ifdef NBASE_HAS_NUI
  const int ex = x + 26;
  const int ey = y + 4;
  const int ew = (w > 52) ? (w - 50) : (w - 26);
  const int eh = (h > 8) ? (h - 8) : h;
  HWND ctrl = CreateWindowExW(
      0, L"EDIT", L"", WS_CHILD | WS_TABSTOP | ES_AUTOHSCROLL,
      ex, ey, ew, eh, parent, nullptr, hInst, nullptr);
  if (ctrl && font) SendMessageW(ctrl, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
  if (ctrl && placeholder && placeholder[0] != '\0') {
    const std::wstring wph = utf8_to_wide_local(placeholder);
    SendMessageW(ctrl, 0x1501 /* EM_SETCUEBANNER */, FALSE, reinterpret_cast<LPARAM>(wph.c_str()));
  }
  return ctrl;
#else
  (void)placeholder;
  return make_edit(parent, hInst, "", x, y, w, h, font);
#endif
}

inline HWND make_combo(HWND parent, HINSTANCE hInst, int x, int y, int w, int h, HFONT font) {
  HWND ctrl = CreateWindowExA(0, "COMBOBOX", "", WS_CHILD | CBS_DROPDOWNLIST | WS_VSCROLL, x, y, w,
                              h, parent, nullptr, hInst, nullptr);
  if (ctrl && font) SendMessageA(ctrl, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
  return ctrl;
}

inline HWND make_listbox(HWND parent, HINSTANCE hInst, int x, int y, int w, int h, HFONT font,
                         DWORD extra_style = 0, int id = 0) {
  HWND ctrl = CreateWindowExA(WS_EX_CLIENTEDGE, "LISTBOX", "",
                              WS_CHILD | WS_VSCROLL | LBS_NOINTEGRALHEIGHT | extra_style, x, y, w, h,
                              parent, id ? reinterpret_cast<HMENU>(static_cast<intptr_t>(id)) : nullptr,
                              hInst, nullptr);
  if (ctrl && font) SendMessageA(ctrl, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
  return ctrl;
}

inline void copy_wide_to_clipboard(HWND hwnd, const wchar_t *wtext) {
  if (!wtext || !OpenClipboard(hwnd)) return;
  EmptyClipboard();
  const size_t bytes = (std::wcslen(wtext) + 1U) * sizeof(wchar_t);
  HGLOBAL hmem = GlobalAlloc(GMEM_MOVEABLE, bytes);
  if (hmem) {
    void *ptr = GlobalLock(hmem);
    if (ptr) {
      std::memcpy(ptr, wtext, bytes);
      GlobalUnlock(hmem);
      if (!SetClipboardData(CF_UNICODETEXT, hmem)) {
        GlobalFree(hmem);
      }
    } else {
      GlobalFree(hmem);
    }
  }
  CloseClipboard();
}

inline void copy_to_clipboard(HWND hwnd, const char *text) {
#ifdef NBASE_HAS_NUI
  (void)nui::win32::copy_utf8_to_clipboard(hwnd, text);
#else
  if (!text) return;
  int needed = MultiByteToWideChar(CP_UTF8, 0, text, -1, nullptr, 0);
  if (needed <= 0) return;
  std::vector<wchar_t> wbuf(static_cast<size_t>(needed));
  MultiByteToWideChar(CP_UTF8, 0, text, -1, wbuf.data(), needed);
  copy_wide_to_clipboard(hwnd, wbuf.data());
#endif
}

inline bool open_url(HWND hwnd, const char *url) {
#ifdef NBASE_HAS_NUI
  (void)hwnd;
  return nui::win32::open_url_safe(url);
#else
  if (!url || (std::strncmp(url, "https://", 8) != 0 && std::strncmp(url, "http://", 7) != 0)) {
    return false;
  }
  return reinterpret_cast<INT_PTR>(ShellExecuteA(hwnd, "open", url, nullptr, nullptr, SW_SHOWNORMAL)) > 32;
#endif
}

inline bool open_dir(HWND hwnd, const char *dir_path) {
  if (!dir_path || !nbase_studio_cli::is_existing_dir_path(dir_path)) return false;
  return reinterpret_cast<INT_PTR>(ShellExecuteA(hwnd, "explore", dir_path, nullptr, nullptr, SW_SHOWNORMAL)) > 32;
}

inline bool confirm_dialog(HWND hwnd, const char *title, const char *message, bool danger = false) {
  auto to_w = [](const char *src) -> std::wstring {
    if (!src || src[0] == '\0') return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, src, -1, nullptr, 0);
    if (n <= 1) return std::wstring();
    std::wstring wv(static_cast<size_t>(n - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, src, -1, &wv[0], n);
    return wv;
  };
  const std::wstring wt = to_w(title);
  const std::wstring wm = to_w(message);
#ifdef NBASE_HAS_NUI
  return nui::win32::confirm_dialog(
      hwnd, wt.empty() ? L"Confirm" : wt.c_str(), wm.c_str(), danger);
#else
  const UINT flags = static_cast<UINT>(
      MB_OKCANCEL | (danger ? (MB_ICONWARNING | MB_DEFBUTTON2) : MB_ICONQUESTION));
  return MessageBoxW(hwnd, wm.c_str(), wt.empty() ? L"Confirm" : wt.c_str(), flags) == IDOK;
#endif
}

inline std::wstring get_window_text_wide(HWND ctrl) {
  if (!ctrl) return L"";
  int len = GetWindowTextLengthW(ctrl);
  if (len <= 0) return L"";
  std::wstring buf(static_cast<size_t>(len) + 1U, L'\0');
  int copied = GetWindowTextW(ctrl, buf.data(), len + 1);
  buf.resize(copied > 0 ? static_cast<size_t>(copied) : 0U);
  return buf;
}

inline void draw_chip(
    HDC hdc,
    const RECT &rc,
    const char *label,
    bool active,
    const Theme &t,
    const char *count_text = nullptr,
    bool disabled = false) {
#ifdef NBASE_HAS_NUI
  const nui::win32::Win32Theme nt = make_nui_theme(t);
  const std::wstring wlbl = utf8_to_wide_local(label);
  const std::wstring wcnt = utf8_to_wide_local(count_text);
  nui::win32::draw_chip(
      hdc, rc, wlbl.c_str(), active, nt, wcnt.empty() ? nullptr : wcnt.c_str(), disabled);
#else
  COLORREF bg = disabled ? t.surface_muted : (active ? t.primary : t.white);
  COLORREF bd = disabled ? t.border : (active ? t.primary : t.border);
  COLORREF tx = disabled ? t.muted : (active ? t.primary_text : t.text);
  const int h = rc.bottom - rc.top;
  const int rad = (h > 4) ? ((h < 22) ? h : 22) : 4;
  HBRUSH br = CreateSolidBrush(bg);
  HPEN pen = CreatePen(PS_SOLID, 1, bd);
  HGDIOBJ obr = SelectObject(hdc, br);
  HGDIOBJ op = SelectObject(hdc, pen);
  RoundRect(hdc, rc.left, rc.top, rc.right, rc.bottom, rad, rad);
  SelectObject(hdc, op);
  SelectObject(hdc, obr);
  DeleteObject(pen);
  DeleteObject(br);

  std::string txt = label ? label : "";
  if (count_text && count_text[0] != '\0') {
    txt += " (";
    txt += count_text;
    txt += ")";
  }
  const int obk = SetBkMode(hdc, TRANSPARENT);
  HFONT pick = (active && t.font_bold) ? t.font_bold : t.font_ui;
  HFONT of = pick ? reinterpret_cast<HFONT>(SelectObject(hdc, pick)) : nullptr;
  COLORREF otx = SetTextColor(hdc, tx);
  RECT inner = {rc.left + 8, rc.top + 1, rc.right - 8, rc.bottom - 1};
  if (inner.right > inner.left) {
    DrawTextA(hdc, txt.c_str(), -1, &inner,
              DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
  }
  SetBkMode(hdc, obk);
  SetTextColor(hdc, otx);
  if (of) SelectObject(hdc, of);
#endif
}

inline void draw_switch(
    HDC hdc,
    const RECT &rc,
    const char *label,
    bool checked,
    const Theme &t,
    bool disabled = false) {
#ifdef NBASE_HAS_NUI
  const nui::win32::Win32Theme nt = make_nui_theme(t);
  const std::wstring wlbl = utf8_to_wide_local(label);
  nui::win32::draw_switch(hdc, rc, wlbl.c_str(), checked, nt, disabled);
#else
  const int track_w = 38;
  const int track_h = 20;
  const int cy = (rc.top + rc.bottom) / 2;
  RECT trk = {rc.left, cy - track_h / 2, rc.left + track_w, cy + track_h / 2};
  COLORREF track_bg = disabled ? t.surface_muted : (checked ? t.primary : t.surface_muted);
  COLORREF track_bd = disabled ? t.border : (checked ? t.primary : t.border);
  HBRUSH br_t = CreateSolidBrush(track_bg);
  HPEN pen_t = CreatePen(PS_SOLID, 1, track_bd);
  HGDIOBJ obr = SelectObject(hdc, br_t);
  HGDIOBJ op = SelectObject(hdc, pen_t);
  RoundRect(hdc, trk.left, trk.top, trk.right, trk.bottom, track_h, track_h);
  SelectObject(hdc, op);
  SelectObject(hdc, obr);
  DeleteObject(pen_t);
  DeleteObject(br_t);

  const int knob_d = 14;
  const int knob_x = checked ? (trk.right - 3 - knob_d) : (trk.left + 3);
  const int knob_y = trk.top + (track_h - knob_d) / 2;
  HBRUSH br_k = CreateSolidBrush(disabled ? t.muted : RGB(255, 255, 255));
  HPEN pen_k = CreatePen(PS_SOLID, 1, checked ? track_bg : t.border);
  obr = SelectObject(hdc, br_k);
  op = SelectObject(hdc, pen_k);
  Ellipse(hdc, knob_x, knob_y, knob_x + knob_d, knob_y + knob_d);
  SelectObject(hdc, op);
  SelectObject(hdc, obr);
  DeleteObject(pen_k);
  DeleteObject(br_k);

  if (label && label[0] != '\0' && rc.right > trk.right + 10) {
    const int obk = SetBkMode(hdc, TRANSPARENT);
    HFONT of = t.font_ui ? reinterpret_cast<HFONT>(SelectObject(hdc, t.font_ui)) : nullptr;
    COLORREF otx = SetTextColor(hdc, disabled ? t.muted : t.text);
    RECT lrc = {trk.right + 8, rc.top, rc.right, rc.bottom};
    DrawTextA(hdc, label, -1, &lrc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    SetBkMode(hdc, obk);
    SetTextColor(hdc, otx);
    if (of) SelectObject(hdc, of);
  }
#endif
}

inline void draw_status_dot(
    HDC hdc,
    const RECT &rc,
    const char *text,
    const char *tone,
    const Theme &t) {
#ifdef NBASE_HAS_NUI
  const nui::win32::Win32Theme nt = make_nui_theme(t);
  const std::wstring wbuf = utf8_to_wide_local(text);
  nui::win32::draw_status_dot(hdc, rc, wbuf.c_str(), to_nui_tone(tone), nt);
#else
  const int dot_d = 8;
  const int cy = (rc.top + rc.bottom) / 2;
  const int dx = rc.left + 2;
  const int dy = cy - dot_d / 2;
  COLORREF fill = t.muted;
  if (tone && std::strcmp(tone, "ok") == 0) fill = t.green_tx;
  else if (tone && std::strcmp(tone, "warn") == 0) fill = RGB(180, 83, 9);
  else if (tone && std::strcmp(tone, "err") == 0) fill = t.accent;
  HBRUSH br = CreateSolidBrush(fill);
  HPEN pen = CreatePen(PS_SOLID, 1, fill);
  HGDIOBJ obr = SelectObject(hdc, br);
  HGDIOBJ op = SelectObject(hdc, pen);
  Ellipse(hdc, dx, dy, dx + dot_d, dy + dot_d);
  SelectObject(hdc, op);
  SelectObject(hdc, obr);
  DeleteObject(pen);
  DeleteObject(br);
  if (text && text[0] != '\0' && rc.right > dx + dot_d + 6) {
    const int obk = SetBkMode(hdc, TRANSPARENT);
    HFONT of = t.font_ui ? reinterpret_cast<HFONT>(SelectObject(hdc, t.font_ui)) : nullptr;
    COLORREF otx = SetTextColor(hdc, t.text);
    RECT lrc = {dx + dot_d + 6, rc.top, rc.right, rc.bottom};
    DrawTextA(hdc, text, -1, &lrc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    SetBkMode(hdc, obk);
    SetTextColor(hdc, otx);
    if (of) SelectObject(hdc, of);
  }
#endif
}

inline void draw_accordion_header(
    HDC hdc,
    const RECT &rc,
    const char *title,
    bool expanded,
    const Theme &t,
    const char *summary = nullptr) {
  if (rc.right <= rc.left || rc.bottom <= rc.top) return;
#ifdef NBASE_HAS_NUI
  const nui::win32::Win32Theme nt = make_nui_theme(t);
  const std::wstring wtitle = utf8_to_wide_local(title);
  const std::wstring wsum = utf8_to_wide_local(summary);
  nui::win32::draw_accordion_header(
      hdc, rc, wtitle.c_str(), expanded, nt, wsum.empty() ? nullptr : wsum.c_str());
#else
  (void)summary;
  HBRUSH br = CreateSolidBrush(t.surface_muted);
  HPEN pen = CreatePen(PS_SOLID, 1, t.border);
  HGDIOBJ obr = SelectObject(hdc, br);
  HGDIOBJ op = SelectObject(hdc, pen);
  RoundRect(hdc, rc.left, rc.top, rc.right, rc.bottom, 6, 6);
  SelectObject(hdc, op);
  SelectObject(hdc, obr);
  DeleteObject(pen);
  DeleteObject(br);
  const int obk = SetBkMode(hdc, TRANSPARENT);
  HFONT of = t.font_bold ? reinterpret_cast<HFONT>(SelectObject(hdc, t.font_bold)) : nullptr;
  COLORREF otx = SetTextColor(hdc, t.text);
  std::string txt = std::string(expanded ? "v  " : ">  ") + (title ? title : "");
  RECT trc = {rc.left + 10, rc.top, rc.right - 10, rc.bottom};
  DrawTextA(hdc, txt.c_str(), -1, &trc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
  SetBkMode(hdc, obk);
  SetTextColor(hdc, otx);
  if (of) SelectObject(hdc, of);
#endif
}

inline void draw_code_block(
    HDC hdc,
    const RECT &rc,
    const char *title,
    const char *code,
    const Theme &t) {
  if (rc.right <= rc.left || rc.bottom <= rc.top) return;
#ifdef NBASE_HAS_NUI
  const nui::win32::Win32Theme nt = make_nui_theme(t);
  const std::wstring wtitle = utf8_to_wide_local(title);
  const std::wstring wcode = utf8_to_wide_local(code);
  nui::win32::draw_code_block(hdc, rc, wtitle.empty() ? nullptr : wtitle.c_str(), wcode.c_str(), nt);
#else
  (void)title;
  HBRUSH br = CreateSolidBrush(t.surface_muted);
  HBRUSH br_bd = CreateSolidBrush(t.border);
  FillRect(hdc, &rc, br);
  FrameRect(hdc, &rc, br_bd);
  DeleteObject(br_bd);
  DeleteObject(br);
  if (code && code[0] != '\0') {
    const int obk = SetBkMode(hdc, TRANSPARENT);
    HFONT of = t.font_mono ? reinterpret_cast<HFONT>(SelectObject(hdc, t.font_mono)) : nullptr;
    COLORREF otx = SetTextColor(hdc, t.text);
    RECT crc = {rc.left + 10, rc.top + 6, rc.right - 10, rc.bottom - 6};
    DrawTextA(hdc, code, -1, &crc, DT_LEFT | DT_TOP | DT_WORDBREAK | DT_NOPREFIX);
    SetBkMode(hdc, obk);
    SetTextColor(hdc, otx);
    if (of) SelectObject(hdc, of);
  }
#endif
}

inline void draw_skeleton_lines(
    HDC hdc,
    const RECT &rc,
    size_t line_count,
    const Theme &t,
    int line_height = 12,
    int gap = 8) {
#ifdef NBASE_HAS_NUI
  const nui::win32::Win32Theme nt = make_nui_theme(t);
  nui::win32::draw_skeleton_lines(hdc, rc, line_count, nt, line_height, gap);
#else
  if (rc.right <= rc.left || rc.bottom <= rc.top || line_count == 0U) return;
  const int lh = line_height > 4 ? line_height : 4;
  const int g = gap >= 0 ? gap : 0;
  const int total_w = rc.right - rc.left;
  const size_t count = line_count > 12U ? 12U : line_count;
  HBRUSH br = CreateSolidBrush(t.surface_muted);
  HBRUSH br_bd = CreateSolidBrush(t.border);
  int y = rc.top;
  for (size_t i = 0U; i < count; ++i) {
    if (y + lh > rc.bottom) break;
    int lw = (count > 1U && i + 1U == count) ? (total_w * 65) / 100 : total_w;
    if (lw < 1) lw = 1;
    RECT lrc = {rc.left, y, rc.left + lw, y + lh};
    FillRect(hdc, &lrc, br);
    FrameRect(hdc, &lrc, br_bd);
    y += lh + g;
  }
  DeleteObject(br_bd);
  DeleteObject(br);
#endif
}

inline void draw_breadcrumbs(
    HDC hdc,
    const RECT &rc,
    const char *root,
    const char *section,
    const char *page,
    const Theme &t) {
#ifdef NBASE_HAS_NUI
  const nui::win32::Win32Theme nt = make_nui_theme(t);
  const std::wstring w0 = utf8_to_wide_local(root);
  const std::wstring w1 = utf8_to_wide_local(section);
  const std::wstring w2 = utf8_to_wide_local(page);
  const wchar_t *items[3] = {w0.c_str(), w1.c_str(), w2.c_str()};
  nui::win32::draw_breadcrumbs(hdc, rc, items, 3U, nt);
#else
  std::string line = std::string(root ? root : "") + " / " +
                     (section ? section : "") + " / " +
                     (page ? page : "");
  const int obk = SetBkMode(hdc, TRANSPARENT);
  HFONT of = t.font_ui ? reinterpret_cast<HFONT>(SelectObject(hdc, t.font_ui)) : nullptr;
  COLORREF otx = SetTextColor(hdc, t.muted);
  RECT trc = rc;
  DrawTextA(hdc, line.c_str(), -1, &trc,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
  SetBkMode(hdc, obk);
  SetTextColor(hdc, otx);
  if (of) SelectObject(hdc, of);
#endif
}

inline void draw_stepper(
    HDC hdc,
    const RECT &rc,
    const char *const *labels,
    const int *states,
    size_t count,
    const Theme &t) {
  if (!labels || count == 0U || rc.right <= rc.left || rc.bottom <= rc.top) return;
#ifdef NBASE_HAS_NUI
  const nui::win32::Win32Theme nt = make_nui_theme(t);
  std::vector<std::wstring> wbuf(count);
  std::vector<const wchar_t *> wptrs(count);
  for (size_t i = 0U; i < count; ++i) {
    wbuf[i] = utf8_to_wide_local(labels[i] ? labels[i] : "");
    wptrs[i] = wbuf[i].c_str();
  }
  nui::win32::draw_stepper(hdc, rc, wptrs.data(), states, count, nt);
#else
  std::string line;
  for (size_t i = 0U; i < count; ++i) {
    if (i > 0U) line += "  ->  ";
    const int st = states ? states[i] : 0;
    if (st == 2) {
      line += "[v] ";
    } else if (st == 1) {
      line += "[>] ";
    } else {
      line += "[ ] ";
    }
    line += labels[i] ? labels[i] : "";
  }
  const int obk = SetBkMode(hdc, TRANSPARENT);
  HFONT of = t.font_ui ? reinterpret_cast<HFONT>(SelectObject(hdc, t.font_ui)) : nullptr;
  COLORREF otx = SetTextColor(hdc, t.muted);
  RECT trc = rc;
  DrawTextA(hdc, line.c_str(), -1, &trc,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
  SetBkMode(hdc, obk);
  SetTextColor(hdc, otx);
  if (of) SelectObject(hdc, of);
#endif
}

inline void draw_spinner(
    HDC hdc,
    const RECT &rc,
    int phase_deg,
    const char *label_utf8,
    const Theme &t,
    int size_px = 16) {
  if (!hdc || rc.right <= rc.left || rc.bottom <= rc.top) return;
  std::wstring wlabel;
  if (label_utf8 && label_utf8[0] != '\0') {
    int needed = MultiByteToWideChar(CP_UTF8, 0, label_utf8, -1, nullptr, 0);
    if (needed > 1) {
      wlabel.assign(static_cast<size_t>(needed - 1), L'\0');
      MultiByteToWideChar(CP_UTF8, 0, label_utf8, -1, &wlabel[0], needed);
    }
  }
#ifdef NBASE_HAS_NUI
  const nui::win32::Win32Theme nt = make_nui_theme(t);
  nui::win32::draw_spinner(hdc, rc, phase_deg, wlabel.empty() ? nullptr : wlabel.c_str(), nt, size_px);
#else
  const int sz = (size_px > 0) ? size_px : 16;
  const int avail_h = rc.bottom - rc.top;
  const int d = (sz < avail_h) ? sz : avail_h;
  if (d <= 0) return;
  const int r = d / 2;
  const int sx = rc.left;
  const int sy = rc.top + (avail_h - d) / 2;
  const int cx = sx + r;
  const int cy = sy + r;

  HPEN track_pen = CreatePen(PS_SOLID, (d >= 20) ? 3 : 2, t.border);
  HBRUSH null_br = reinterpret_cast<HBRUSH>(GetStockObject(NULL_BRUSH));
  HGDIOBJ old_pen = SelectObject(hdc, track_pen);
  HGDIOBJ old_br = SelectObject(hdc, null_br);
  Ellipse(hdc, sx, sy, sx + d, sy + d);

  const double pi = 3.14159265358979323846;
  const int norm_deg = ((phase_deg % 360) + 360) % 360;
  const double a0 = static_cast<double>(norm_deg) * pi / 180.0;
  const double a1 = static_cast<double>(norm_deg + 100) * pi / 180.0;
  const double rad = static_cast<double>((r > 1) ? r : 2);
  const int x_end = cx + static_cast<int>(std::cos(a0) * rad * 10.0);
  const int y_end = cy + static_cast<int>(std::sin(a0) * rad * 10.0);
  const int x_start = cx + static_cast<int>(std::cos(a1) * rad * 10.0);
  const int y_start = cy + static_cast<int>(std::sin(a1) * rad * 10.0);
  HPEN arc_pen = CreatePen(PS_SOLID, (d >= 20) ? 3 : 2, t.primary);
  SelectObject(hdc, arc_pen);
  Arc(hdc, sx, sy, sx + d, sy + d, x_start, y_start, x_end, y_end);

  SelectObject(hdc, old_br);
  SelectObject(hdc, old_pen);
  DeleteObject(track_pen);
  DeleteObject(arc_pen);

  if (!wlabel.empty() && sx + d + 8 < rc.right) {
    const int obk = SetBkMode(hdc, TRANSPARENT);
    HFONT of = t.font_ui ? reinterpret_cast<HFONT>(SelectObject(hdc, t.font_ui)) : nullptr;
    COLORREF otx = SetTextColor(hdc, t.muted);
    RECT trc = {sx + d + 8, rc.top, rc.right, rc.bottom};
    DrawTextW(hdc, wlabel.c_str(), -1, &trc,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    SetBkMode(hdc, obk);
    SetTextColor(hdc, otx);
    if (of) SelectObject(hdc, of);
  }
#endif
}

inline std::wstring utf8_to_wide_kbd(const char *src) {
  std::wstring w;
  if (!src || src[0] == '\0') return w;
  const int n = MultiByteToWideChar(CP_UTF8, 0, src, -1, nullptr, 0);
  if (n > 1) {
    w.assign(static_cast<size_t>(n - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, src, -1, &w[0], n);
  }
  return w;
}

inline int measure_kbd_group_width(
    HDC hdc,
    const char *const *keys,
    size_t count,
    const Theme &t,
    const char *sep = "+") {
  if (!hdc || !keys || count == 0U) return 0;
  const std::wstring wsep = utf8_to_wide_kbd((sep && sep[0] != '\0') ? sep : "+");
  HFONT key_font = t.font_mono ? t.font_mono : t.font_ui;
  HGDIOBJ old_font = key_font ? SelectObject(hdc, key_font) : nullptr;
  int w = 0;
  for (size_t i = 0U; i < count; ++i) {
    if (i > 0U) {
      if (t.font_ui) SelectObject(hdc, t.font_ui);
      RECT msep = {0, 0, 0, 0};
      DrawTextW(hdc, wsep.c_str(), -1, &msep, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
      w += (msep.right - msep.left) + 6;
    }
    const std::wstring wk = utf8_to_wide_kbd(keys[i] ? keys[i] : "");
    if (key_font) SelectObject(hdc, key_font);
    RECT mk = {0, 0, 0, 0};
    DrawTextW(hdc, wk.c_str(), -1, &mk, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
    int kw = (mk.right - mk.left) + 12;
    if (kw < 20) kw = 20;
    w += kw + ((i + 1U < count) ? 3 : 0);
  }
  if (old_font) SelectObject(hdc, old_font);
  return w;
}

inline void draw_kbd(
    HDC hdc,
    const RECT &rc,
    const char *const *keys,
    size_t count,
    const Theme &t,
    const char *sep = "+") {
  if (!hdc || !keys || count == 0U || rc.right <= rc.left || rc.bottom <= rc.top) return;
  std::vector<std::wstring> wkeys;
  wkeys.reserve(count);
  std::vector<const wchar_t *> wptrs;
  wptrs.reserve(count);
  for (size_t i = 0U; i < count; ++i) {
    wkeys.push_back(utf8_to_wide_kbd(keys[i] ? keys[i] : ""));
  }
  for (size_t i = 0U; i < count; ++i) {
    wptrs.push_back(wkeys[i].c_str());
  }
  const std::wstring wsep = utf8_to_wide_kbd((sep && sep[0] != '\0') ? sep : "+");
#ifdef NBASE_HAS_NUI
  const nui::win32::Win32Theme nt = make_nui_theme(t);
  nui::win32::draw_kbd(hdc, rc, wptrs.data(), wptrs.size(), nt, wsep.c_str());
#else
  HFONT key_font = t.font_mono ? t.font_mono : t.font_ui;
  HGDIOBJ old_font = key_font ? SelectObject(hdc, key_font) : nullptr;
  const int obk = SetBkMode(hdc, TRANSPARENT);
  const COLORREF otx = SetTextColor(hdc, t.text);
  const int h = rc.bottom - rc.top;
  const int box_h = (h < 22) ? h : 22;
  const int top = rc.top + (h - box_h) / 2;
  int x = rc.left;
  for (size_t i = 0U; i < count && x < rc.right; ++i) {
    if (i > 0U) {
      if (t.font_ui) SelectObject(hdc, t.font_ui);
      SetTextColor(hdc, t.muted);
      RECT msep = {0, 0, 0, 0};
      DrawTextW(hdc, wsep.c_str(), -1, &msep, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
      const int sw = (msep.right - msep.left) + 6;
      if (x + sw >= rc.right) break;
      RECT src = {x, top, x + sw, top + box_h};
      DrawTextW(hdc, wsep.c_str(), -1, &src, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
      x += sw;
    }
    if (key_font) SelectObject(hdc, key_font);
    RECT mk = {0, 0, 0, 0};
    DrawTextW(hdc, wptrs[i], -1, &mk, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
    int kw = (mk.right - mk.left) + 12;
    if (kw < 20) kw = 20;
    if (x + kw > rc.right) kw = rc.right - x;
    if (kw < 10) break;
    HBRUSH br = CreateSolidBrush(t.bg);
    HPEN pen = CreatePen(PS_SOLID, 1, t.border);
    HGDIOBJ obr = SelectObject(hdc, br);
    HGDIOBJ open = SelectObject(hdc, pen);
    RoundRect(hdc, x, top, x + kw, top + box_h, 5, 5);
    SelectObject(hdc, obr);
    SelectObject(hdc, open);
    DeleteObject(br);
    DeleteObject(pen);
    SetTextColor(hdc, t.text);
    RECT trc = {x + 2, top, x + kw - 2, top + box_h};
    DrawTextW(hdc, wptrs[i], -1, &trc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    x += kw + 3;
  }
  SetBkMode(hdc, obk);
  SetTextColor(hdc, otx);
  if (old_font) SelectObject(hdc, old_font);
#endif
}

inline void draw_copy_button(
    HDC hdc,
    const RECT &rc,
    const char *label,
    bool copied,
    const Theme &t,
    bool disabled = false) {
  if (!hdc || rc.right <= rc.left || rc.bottom <= rc.top) return;
  const std::wstring wlabel = utf8_to_wide_kbd(
      (label && label[0] != '\0') ? label : (copied ? "Copied!" : "Copy"));
#ifdef NBASE_HAS_NUI
  const nui::win32::Win32Theme nt = make_nui_theme(t);
  nui::win32::draw_copy_button(hdc, rc, wlabel.c_str(), copied, nt, disabled);
#else
  const COLORREF bg = copied ? t.green_bg : (disabled ? t.bg : t.white);
  const COLORREF bd = copied ? t.green_tx : t.border;
  const COLORREF tx = copied ? t.green_tx : (disabled ? t.muted : t.text);
  HBRUSH br = CreateSolidBrush(bg);
  HPEN pen = CreatePen(PS_SOLID, 1, bd);
  HGDIOBJ obr = SelectObject(hdc, br);
  HGDIOBJ open = SelectObject(hdc, pen);
  RoundRect(hdc, rc.left, rc.top, rc.right, rc.bottom, 6, 6);
  SelectObject(hdc, obr);
  SelectObject(hdc, open);
  DeleteObject(br);
  DeleteObject(pen);
  HGDIOBJ old_font = t.font_ui ? SelectObject(hdc, t.font_ui) : nullptr;
  const int obk = SetBkMode(hdc, TRANSPARENT);
  const COLORREF otx = SetTextColor(hdc, tx);
  RECT trc = {rc.left + 8, rc.top, rc.right - 8, rc.bottom};
  if (trc.right > trc.left && trc.bottom > trc.top) {
    DrawTextW(hdc, wlabel.c_str(), -1, &trc,
              DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
  }
  if (old_font) SelectObject(hdc, old_font);
  SetBkMode(hdc, obk);
  SetTextColor(hdc, otx);
#endif
}

inline void draw_tag(
    HDC hdc,
    const RECT &rc,
    const char *label,
    const Theme &t,
    const char *tone = "neutral",
    bool removable = false) {
  if (!hdc || rc.right <= rc.left || rc.bottom <= rc.top) return;
  const std::wstring wlabel = utf8_to_wide_kbd(label ? label : "");
#ifdef NBASE_HAS_NUI
  const nui::win32::Win32Theme nt = make_nui_theme(t);
  nui::win32::draw_tag(hdc, rc, wlabel.c_str(), nt, to_nui_tone(tone), removable);
#else
  const bool is_ok = tone && std::strcmp(tone, "ok") == 0;
  const bool is_err = tone && std::strcmp(tone, "err") == 0;
  const COLORREF bg = is_ok ? t.green_bg : (is_err ? RGB(254, 226, 226) : t.bg);
  const COLORREF bd = is_ok ? t.green_tx : (is_err ? t.accent : t.border);
  const COLORREF tx = is_ok ? t.green_tx : (is_err ? t.accent : t.muted);
  const int h = rc.bottom - rc.top;
  HBRUSH br = CreateSolidBrush(bg);
  HPEN pen = CreatePen(PS_SOLID, 1, bd);
  HGDIOBJ obr = SelectObject(hdc, br);
  HGDIOBJ open = SelectObject(hdc, pen);
  RoundRect(hdc, rc.left, rc.top, rc.right, rc.bottom, h, h);
  SelectObject(hdc, obr);
  SelectObject(hdc, open);
  DeleteObject(br);
  DeleteObject(pen);
  HGDIOBJ old_font = t.font_ui ? SelectObject(hdc, t.font_ui) : nullptr;
  const int obk = SetBkMode(hdc, TRANSPARENT);
  const COLORREF otx = SetTextColor(hdc, tx);
  RECT trc = {rc.left + 9, rc.top, rc.right - (removable ? 20 : 9), rc.bottom};
  if (trc.right > trc.left) {
    DrawTextW(hdc, wlabel.c_str(), -1, &trc,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
  }
  if (old_font) SelectObject(hdc, old_font);
  SetBkMode(hdc, obk);
  SetTextColor(hdc, otx);
#endif
}

inline void draw_avatar(
    HDC hdc,
    const RECT &rc,
    const char *label,
    const Theme &t,
    const char *tone = "neutral") {
  if (!hdc || rc.right <= rc.left || rc.bottom <= rc.top) return;
#ifdef NBASE_HAS_NUI
  const std::wstring wlabel = utf8_to_wide_kbd(label ? label : "");
  const nui::win32::Win32Theme nt = make_nui_theme(t);
  nui::win32::draw_avatar(hdc, rc, wlabel.c_str(), nt, to_nui_tone(tone));
#else
  const bool is_ok = tone && std::strcmp(tone, "ok") == 0;
  const bool is_err = tone && std::strcmp(tone, "err") == 0;
  const COLORREF bg = is_ok ? t.green_bg : (is_err ? RGB(254, 226, 226) : t.surface_muted);
  const COLORREF bd = is_ok ? t.green_bd : (is_err ? t.accent : t.border);
  const COLORREF tx = is_ok ? t.green_tx : (is_err ? t.accent : t.muted);

  const int w = rc.right - rc.left;
  const int h = rc.bottom - rc.top;
  const int d = (w < h) ? w : h;
  const int x0 = rc.left + (w - d) / 2;
  const int y0 = rc.top + (h - d) / 2;
  RECT crc = {x0, y0, x0 + d, y0 + d};

  HBRUSH br = CreateSolidBrush(bg);
  HPEN pen = CreatePen(PS_SOLID, 1, bd);
  HGDIOBJ obr = SelectObject(hdc, br);
  HGDIOBJ open = SelectObject(hdc, pen);
  Ellipse(hdc, crc.left, crc.top, crc.right, crc.bottom);
  SelectObject(hdc, obr);
  SelectObject(hdc, open);
  DeleteObject(br);
  DeleteObject(pen);

  const auto av = nbase_studio_cli::format_collection_avatar(label ? label : "", is_ok);
  const std::wstring winit = utf8_to_wide_kbd(av.initials.c_str());
  HFONT f = t.font_bold ? t.font_bold : t.font_ui;
  HGDIOBJ old_font = f ? SelectObject(hdc, f) : nullptr;
  const int obk = SetBkMode(hdc, TRANSPARENT);
  const COLORREF otx = SetTextColor(hdc, tx);
  DrawTextW(hdc, winit.c_str(), -1, &crc,
            DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
  if (old_font) SelectObject(hdc, old_font);
  SetBkMode(hdc, obk);
  SetTextColor(hdc, otx);
#endif
}

inline void draw_timeline(
    HDC hdc,
    const RECT &rc,
    const std::vector<nbase_studio_cli::StudioTimelineEntry> &entries,
    const Theme &t) {
  if (!hdc || entries.empty() || rc.right <= rc.left || rc.bottom <= rc.top) return;
  const bool compact = (rc.bottom - rc.top) < 110;
  std::vector<std::wstring> wtitles;
  std::vector<std::wstring> wdescs;
  std::vector<std::wstring> wmetas;
  wtitles.reserve(entries.size());
  wdescs.reserve(entries.size());
  wmetas.reserve(entries.size());
  for (const auto &e : entries) {
    if (compact) {
      std::string line = e.title;
      if (!e.desc.empty()) line += " — " + e.desc;
      wtitles.push_back(utf8_to_wide_kbd(line.c_str()));
      wdescs.emplace_back();
      wmetas.emplace_back();
    } else {
      wtitles.push_back(utf8_to_wide_kbd(e.title.c_str()));
      wdescs.push_back(utf8_to_wide_kbd(e.desc.c_str()));
      wmetas.push_back(utf8_to_wide_kbd(e.meta.c_str()));
    }
  }
#ifdef NBASE_HAS_NUI
  std::vector<nui::win32::TimelineItem> items;
  items.reserve(entries.size());
  for (size_t i = 0U; i < entries.size(); ++i) {
    nui::win32::TimelineItem it;
    it.title = wtitles[i].c_str();
    it.desc = wdescs[i].empty() ? nullptr : wdescs[i].c_str();
    it.meta = wmetas[i].empty() ? nullptr : wmetas[i].c_str();
    it.tone = to_nui_tone(entries[i].tone);
    items.push_back(it);
  }
  const nui::win32::Win32Theme nt = make_nui_theme(t);
  nui::win32::draw_timeline(hdc, rc, items.data(), items.size(), nt);
#else
  const int dot_d = compact ? 8 : 10;
  const int dot_x = rc.left;
  const int dot_cx = dot_x + dot_d / 2;
  const int text_x = dot_x + dot_d + 10;
  if (text_x >= rc.right) return;
  const int gap_y = compact ? 2 : 10;

  const int obk = SetBkMode(hdc, TRANSPARENT);
  HFONT f_ui = t.font_ui ? t.font_ui : t.font_bold;
  HGDIOBJ old_font = f_ui ? SelectObject(hdc, f_ui) : nullptr;
  const COLORREF otx = SetTextColor(hdc, t.text);

  int y = rc.top;
  for (size_t i = 0U; i < entries.size() && y < rc.bottom; ++i) {
    const bool has_meta = !wmetas[i].empty();
    const bool has_desc = !wdescs[i].empty();
    const int row_h = (compact ? 16 : 20) + (has_meta ? 16 : 0) + (has_desc ? 18 : 0);
    const int dot_y = y + (compact ? 4 : 4);

    if (i + 1U < entries.size()) {
      const int next_dot_y = y + row_h + gap_y + 4;
      RECT line_rc = {dot_cx - 1, dot_y + dot_d, dot_cx + 1, next_dot_y};
      if (line_rc.bottom > rc.bottom) line_rc.bottom = rc.bottom;
      if (line_rc.bottom > line_rc.top) {
        HBRUSH lbr = CreateSolidBrush(t.border);
        FillRect(hdc, &line_rc, lbr);
        DeleteObject(lbr);
      }
    }

    const char *tone = entries[i].tone ? entries[i].tone : "neutral";
    const bool is_ok = std::strcmp(tone, "ok") == 0;
    const bool is_err = std::strcmp(tone, "err") == 0;
    const bool is_warn = std::strcmp(tone, "warn") == 0;
    const COLORREF bg = is_ok ? t.green_bg : (is_err ? RGB(254, 226, 226) : (is_warn ? RGB(255, 251, 235) : t.surface_muted));
    const COLORREF bd = is_ok ? t.green_bd : (is_err ? t.accent : (is_warn ? RGB(252, 211, 77) : t.border));

    HBRUSH br = CreateSolidBrush(bg);
    HPEN pen = CreatePen(PS_SOLID, 2, bd);
    HGDIOBJ obr = SelectObject(hdc, br);
    HGDIOBJ open = SelectObject(hdc, pen);
    Ellipse(hdc, dot_x, dot_y, dot_x + dot_d, dot_y + dot_d);
    SelectObject(hdc, obr);
    SelectObject(hdc, open);
    DeleteObject(br);
    DeleteObject(pen);

    int ty = y;
    HFONT f_title = (compact ? t.font_ui : (t.font_bold ? t.font_bold : t.font_ui));
    if (f_title) SelectObject(hdc, f_title);
    SetTextColor(hdc, t.text);
    RECT trc = {text_x, ty, rc.right, ty + (compact ? 16 : 18)};
    if (trc.bottom > rc.bottom) trc.bottom = rc.bottom;
    DrawTextW(hdc, wtitles[i].c_str(), -1, &trc,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    ty += compact ? 16 : 20;

    if (has_meta && ty < rc.bottom) {
      if (t.font_ui) SelectObject(hdc, t.font_ui);
      SetTextColor(hdc, t.muted);
      RECT mrc = {text_x, ty, rc.right, ty + 14};
      if (mrc.bottom > rc.bottom) mrc.bottom = rc.bottom;
      DrawTextW(hdc, wmetas[i].c_str(), -1, &mrc,
                DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
      ty += 16;
    }
    if (has_desc && ty < rc.bottom) {
      if (t.font_ui) SelectObject(hdc, t.font_ui);
      SetTextColor(hdc, t.muted);
      RECT drc = {text_x, ty, rc.right, ty + 16};
      if (drc.bottom > rc.bottom) drc.bottom = rc.bottom;
      DrawTextW(hdc, wdescs[i].c_str(), -1, &drc,
                DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    }

    y += row_h + gap_y;
  }

  SetBkMode(hdc, obk);
  SetTextColor(hdc, otx);
  if (old_font) SelectObject(hdc, old_font);
#endif
}

inline void draw_callout(
    HDC hdc,
    const RECT &rc,
    const char *title,
    const char *body,
    const char *tone,
    const Theme &t) {
  if (!hdc || rc.right <= rc.left || rc.bottom <= rc.top) return;
  const std::wstring wtitle = utf8_to_wide_kbd(title ? title : "");
  const std::wstring wbody = utf8_to_wide_kbd(body ? body : "");
#ifdef NBASE_HAS_NUI
  const nui::win32::Win32Theme nt = make_nui_theme(t);
  nui::win32::draw_callout(
      hdc,
      rc,
      wtitle.empty() ? nullptr : wtitle.c_str(),
      wbody.empty() ? nullptr : wbody.c_str(),
      nt,
      to_nui_tone(tone));
#else
  const bool is_ok = tone && std::strcmp(tone, "ok") == 0;
  const bool is_warn = tone && std::strcmp(tone, "warn") == 0;
  const bool is_err = tone && std::strcmp(tone, "err") == 0;
  const COLORREF bg = is_ok ? t.green_bg : (is_err ? RGB(254, 242, 242) : (is_warn ? RGB(255, 251, 235) : t.surface_muted));
  const COLORREF bd = is_ok ? t.green_bd : (is_err ? RGB(252, 165, 165) : (is_warn ? RGB(252, 211, 77) : t.border));
  const COLORREF ac = is_ok ? t.green_tx : (is_err ? t.accent : (is_warn ? RGB(146, 64, 14) : t.primary));

  HBRUSH br_fill = CreateSolidBrush(bg);
  HBRUSH br_bd = CreateSolidBrush(bd);
  HBRUSH br_bar = CreateSolidBrush(ac);
  FillRect(hdc, &rc, br_fill);
  FrameRect(hdc, &rc, br_bd);
  RECT bar = {rc.left, rc.top, (rc.left + 3 < rc.right) ? (rc.left + 3) : rc.right, rc.bottom};
  FillRect(hdc, &bar, br_bar);
  DeleteObject(br_bar);
  DeleteObject(br_bd);
  DeleteObject(br_fill);

  const int obk = SetBkMode(hdc, TRANSPARENT);
  HFONT f_title = t.font_bold ? t.font_bold : t.font_ui;
  HGDIOBJ old_font = f_title ? SelectObject(hdc, f_title) : nullptr;
  const COLORREF otx = SetTextColor(hdc, ac);

  const int text_left = rc.left + 12;
  const int text_right = rc.right - 10;
  if (text_left < text_right) {
    int y = rc.top + 8;
    if (!wtitle.empty() && y < rc.bottom - 4) {
      const int title_bot = (y + 18 < rc.bottom - 4) ? (y + 18) : (rc.bottom - 4);
      RECT trc = {text_left, y, text_right, title_bot};
      DrawTextW(hdc, wtitle.c_str(), -1, &trc,
                DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
      y = title_bot + 3;
    }
    if (!wbody.empty() && y < rc.bottom - 4) {
      if (t.font_ui) SelectObject(hdc, t.font_ui);
      SetTextColor(hdc, t.text);
      RECT brc = {text_left, y, text_right, rc.bottom - 6};
      DrawTextW(hdc, wbody.c_str(), -1, &brc, DT_LEFT | DT_TOP | DT_WORDBREAK | DT_NOPREFIX);
    }
  }

  SetBkMode(hdc, obk);
  SetTextColor(hdc, otx);
  if (old_font) SelectObject(hdc, old_font);
#endif
}

inline void draw_segmented(
    HDC hdc,
    const RECT &rc,
    const char *const *labels,
    size_t count,
    int active_index,
    const Theme &t,
    bool small = false,
    bool disabled = false) {
  if (!hdc || rc.right <= rc.left || rc.bottom <= rc.top) return;
  std::vector<std::wstring> wstore;
  std::vector<const wchar_t *> wptrs;
  if (labels && count > 0U) {
    wstore.reserve(count);
    wptrs.reserve(count);
    for (size_t i = 0U; i < count; ++i) {
      wstore.push_back(utf8_to_wide_kbd(labels[i] ? labels[i] : ""));
      wptrs.push_back(wstore.back().c_str());
    }
  }
#ifdef NBASE_HAS_NUI
  const nui::win32::Win32Theme nt = make_nui_theme(t);
  nui::win32::draw_segmented(
      hdc, rc, wptrs.empty() ? nullptr : wptrs.data(), wptrs.size(), active_index, nt, small, disabled);
#else
  const int h = rc.bottom - rc.top;
  const int pad = small ? 2 : 3;
  HBRUSH track_br = CreateSolidBrush(t.surface_muted);
  HPEN track_pen = CreatePen(PS_SOLID, 1, t.border);
  HGDIOBJ obr = SelectObject(hdc, track_br);
  HGDIOBJ open = SelectObject(hdc, track_pen);
  RoundRect(hdc, rc.left, rc.top, rc.right, rc.bottom, h, h);
  SelectObject(hdc, obr);
  SelectObject(hdc, open);
  DeleteObject(track_pen);
  DeleteObject(track_br);

  if (wptrs.empty()) return;
  const int inner_left = rc.left + pad;
  const int inner_right = rc.right - pad;
  const int inner_top = rc.top + pad;
  const int inner_bottom = rc.bottom - pad;
  if (inner_right <= inner_left || inner_bottom <= inner_top) return;

  const int inner_w = inner_right - inner_left;
  const int inner_h = inner_bottom - inner_top;
  const int gap = 2;
  const int total_gap = static_cast<int>(wptrs.size() > 1U ? (wptrs.size() - 1U) : 0U) * gap;
  const int seg_w = (inner_w - total_gap) / static_cast<int>(wptrs.size());
  if (seg_w <= 0) return;

  const int obk = SetBkMode(hdc, TRANSPARENT);
  HFONT f = t.font_bold ? t.font_bold : t.font_ui;
  HGDIOBJ old_font = f ? SelectObject(hdc, f) : nullptr;
  const COLORREF otx = SetTextColor(hdc, t.muted);

  for (size_t i = 0U; i < wptrs.size(); ++i) {
    const int sx = inner_left + static_cast<int>(i) * (seg_w + gap);
    const int sx_r = (i + 1U == wptrs.size()) ? inner_right : (sx + seg_w);
    RECT seg_rc = {sx, inner_top, sx_r, inner_bottom};
    const bool is_active = (static_cast<int>(i) == active_index);
    if (is_active) {
      const COLORREF pill_bg = disabled ? t.border : t.primary;
      HBRUSH pbr = CreateSolidBrush(pill_bg);
      HPEN ppen = CreatePen(PS_SOLID, 1, pill_bg);
      HGDIOBJ pobr = SelectObject(hdc, pbr);
      HGDIOBJ popen = SelectObject(hdc, ppen);
      RoundRect(hdc, seg_rc.left, seg_rc.top, seg_rc.right, seg_rc.bottom, inner_h, inner_h);
      SelectObject(hdc, pobr);
      SelectObject(hdc, popen);
      DeleteObject(ppen);
      DeleteObject(pbr);
    }
    const COLORREF tx = is_active ? RGB(255, 255, 255) : (disabled ? t.border : t.muted);
    SetTextColor(hdc, tx);
    DrawTextW(hdc, wptrs[i], -1, &seg_rc,
              DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
  }
  if (old_font) SelectObject(hdc, old_font);
  SetBkMode(hdc, obk);
  SetTextColor(hdc, otx);
#endif
}

}  // namespace win_studio::ui

#endif  // _WIN32
#endif  // NBASE_WIN_STUDIO_UI_HPP
