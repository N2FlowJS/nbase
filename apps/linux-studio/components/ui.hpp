#ifndef NBASE_LINUX_STUDIO_COMPONENTS_UI_HPP
#define NBASE_LINUX_STUDIO_COMPONENTS_UI_HPP

#ifndef _WIN32

#include <gtk/gtk.h>
#include <fontconfig/fontconfig.h>
#include <unistd.h>

#ifdef NBASE_HAS_NUI
#include "nui_gtk3.hpp"
#endif

#include "../../studio_cli.hpp"

#include <cstdlib>
#include <string>
#include <vector>

namespace linux_studio::ui {

inline void register_bundled_fonts() {
  static bool loaded = false;
  if (loaded) return;
  loaded = true;
#ifdef NBASE_HAS_NUI
  nui::gtk3::register_disk_fonts("nbase");
  return;
#else
  FcConfig *cfg = FcConfigGetCurrent();
  if (!cfg) return;

  std::vector<std::string> dirs = {
      "assets/fonts",
      "/usr/share/nbase/fonts",
      "/usr/local/share/nbase/fonts",
  };
  char exe[1024] = {0};
  ssize_t n = readlink("/proc/self/exe", exe, sizeof(exe) - 1U);
  if (n > 0) {
    exe[n] = '\0';
    std::string exepath(exe);
    size_t slash = exepath.find_last_of('/');
    if (slash != std::string::npos) {
      std::string exedir = exepath.substr(0, slash);
      dirs.push_back(exedir + "/fonts");
      dirs.push_back(exedir + "/../share/nbase/fonts");
      dirs.push_back(exedir + "/../../assets/fonts");
    }
  }
  const char *files[2] = {"Prompt-Regular.ttf", "Prompt-Bold.ttf"};
  for (const auto &d : dirs) {
    for (const char *f : files) {
      std::string full = d + "/" + f;
      if (access(full.c_str(), R_OK) == 0) {
        FcConfigAppFontAddFile(cfg, reinterpret_cast<const FcChar8 *>(full.c_str()));
      }
    }
  }
#endif
}

inline void apply_theme_css() {
#ifdef NBASE_HAS_NUI
  nui::gtk3::apply_studio_theme("nbase");
#else
  register_bundled_fonts();
#endif
  static const char *CSS =
      "window { background: #f3f5f8; font-family: 'Prompt', 'DejaVu Sans', sans-serif; color: #1e293b; }"
      ".nb-stripe-navy { background: #0b3c78; min-height: 4px; }"
      ".nb-stripe-red { background: #dc2626; min-height: 4px; }"
      ".nb-header { background: #ffffff; border-bottom: 1px solid #d5dce6; padding: 10px 20px; }"
      ".nb-title { color: #0b3c78; font-size: 18px; font-weight: 700; }"
      ".nb-sub { color: #64748b; font-size: 11px; font-family: monospace; }"
      ".nb-page-title { color: #0b3c78; font-size: 17px; font-weight: 700; }"
      ".nb-page-sub { color: #64748b; font-size: 12px; }"
      ".nb-badge { background: #ecfdf5; border: 1px solid #6ee7b7; border-radius: 4px; color: #047857; font-size: 11px; font-weight: 700; padding: 4px 10px; }"
      ".nb-tabbar { background: #ffffff; border-bottom: 1px solid #d5dce6; padding: 6px 20px; }"
      ".nb-tab { background: #ffffff; border: 1px solid #d5dce6; border-radius: 4px; color: #334155; padding: 5px 14px; font-size: 12px; font-weight: 600; }"
      ".nb-tab-active { background: #0b3c78; border: 1px solid #0b3c78; border-radius: 4px; color: #ffffff; padding: 5px 14px; font-size: 12px; font-weight: 700; }"
      ".nb-btn-primary { background: #0b3c78; background-image: none; border: 1px solid #0b3c78; border-radius: 4px; color: #ffffff; padding: 5px 12px; font-size: 12px; font-weight: 700; }"
      ".nb-btn-primary label { color: #ffffff; }"
      ".nb-btn { background: #ffffff; background-image: none; border: 1px solid #cbd5e1; border-radius: 4px; color: #1e293b; padding: 5px 10px; font-size: 12px; font-weight: 600; }"
      ".nb-btn label { color: #1e293b; }"
      ".nb-card { background: #ffffff; border: 1px solid #d5dce6; border-left: 4px solid #0b3c78; border-radius: 4px; padding: 14px 16px; }"
      ".nb-card-title { color: #1e293b; font-size: 11px; font-weight: 700; }"
      ".nb-result-card { background: #f8fafc; border: 1px solid #e2e8f0; border-radius: 4px; padding: 8px 10px; margin: 3px 0; }"
      ".nb-result-id { color: #0b3c78; font-family: monospace; font-size: 13px; font-weight: 700; }"
      ".nb-score-badge { background: #e0f2fe; border: 1px solid #bae6fd; border-radius: 4px; color: #0b3c78; font-family: monospace; font-size: 11px; font-weight: 700; padding: 2px 8px; }"
      ".nb-result-text { color: #1e293b; font-size: 12px; }"
      ".nb-result-meta { color: #64748b; font-size: 11px; font-family: monospace; }"
      ".nb-footer { background: #ffffff; border-top: 1px solid #d5dce6; padding: 6px 20px; color: #475569; font-size: 11px; }"
      ".nb-mono { font-family: monospace; font-size: 12px; }"
      ".nb-kv-label { color: #64748b; font-size: 11px; }"
      ".nb-kv-val { color: #0f172a; font-family: monospace; font-size: 12px; font-weight: 700; }"
      ".nb-stat-card { background: #ffffff; border: 1px solid #d5dce6; border-left: 4px solid #0b3c78; border-radius: 4px; padding: 10px 14px; }"
      ".nb-stat-label { color: #64748b; font-size: 10px; font-weight: 700; }"
      ".nb-stat-val { color: #0f172a; font-family: monospace; font-size: 20px; font-weight: 700; }"
      ".nb-stat-sub { color: #64748b; font-size: 10px; }"
      ".nb-lat-box { background: #f8fafc; border: 1px solid #e2e8f0; border-radius: 4px; padding: 8px 10px; }"
      "progressbar trough { min-height: 8px; border-radius: 4px; background: #e2e8f0; }"
      "progressbar progress { min-height: 8px; border-radius: 4px; background: #0b3c78; }"
      "window.nb-dark { background: #0b1120; color: #e2e8f0; }"
      "window.nb-dark .nb-stat-card { background: #111827; border-color: #1e293b; border-left-color: #38bdf8; }"
      "window.nb-dark .nb-stat-val { color: #f1f5f9; }"
      "window.nb-dark .nb-stat-label, window.nb-dark .nb-stat-sub { color: #94a3b8; }"
      "window.nb-dark .nb-lat-box { background: #0f172a; border-color: #1e293b; }"
      "window.nb-dark progressbar trough { background: #1e293b; }"
      "window.nb-dark progressbar progress { background: #38bdf8; }"
      "window.nb-dark .nb-header, window.nb-dark .nb-tabbar, window.nb-dark .nb-footer { background: #111827; border-color: #1e293b; color: #cbd5e1; }"
      "window.nb-dark .nb-title, window.nb-dark .nb-page-title, window.nb-dark .nb-result-id { color: #7dd3fc; }"
      "window.nb-dark .nb-sub, window.nb-dark .nb-page-sub, window.nb-dark .nb-result-meta, window.nb-dark .nb-kv-label { color: #94a3b8; }"
      "window.nb-dark .nb-card { background: #111827; border-color: #1e293b; border-left-color: #38bdf8; }"
      "window.nb-dark .nb-card-title, window.nb-dark .nb-result-text, window.nb-dark .nb-kv-val { color: #f1f5f9; }"
      "window.nb-dark .nb-result-card { background: #0f172a; border-color: #1e293b; }"
      "window.nb-dark .nb-score-badge { background: #0c4a6e; border-color: #0369a1; color: #e0f2fe; }"
      "window.nb-dark .nb-tab, window.nb-dark .nb-btn { background: #1e293b; background-image: none; border-color: #334155; color: #e2e8f0; }"
      "window.nb-dark .nb-btn label, window.nb-dark .nb-tab label { color: #f1f5f9; }"
      "window.nb-dark .nb-btn-primary { background: #0369a1; background-image: none; border-color: #0369a1; color: #ffffff; }"
      "window.nb-dark .nb-btn-primary label, window.nb-dark .nb-tab-active label { color: #ffffff; }"
      "window.nb-dark .nb-badge { background: #064e3b; border-color: #059669; color: #6ee7b7; }"
      "window.nb-dark label { color: #e2e8f0; }"
      "window.nb-dark entry, window.nb-dark textview, window.nb-dark textview text { background: #0f172a; color: #f1f5f9; border-color: #334155; }"
      "window.nb-dark list, window.nb-dark list row { background: #0f172a; color: #f1f5f9; }"
      "window.nb-dark list row:selected { background: #1e3a5f; color: #f8fafc; }";

  GtkCssProvider *provider = gtk_css_provider_new();
  gtk_css_provider_load_from_data(provider, CSS, -1, nullptr);
  GdkScreen *screen = gdk_screen_get_default();
  if (screen) {
    gtk_style_context_add_provider_for_screen(
        screen, GTK_STYLE_PROVIDER(provider), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
  }
  g_object_unref(provider);
}

inline void add_class(GtkWidget *w, const char *cls) {
  if (w && cls) {
    gtk_style_context_add_class(gtk_widget_get_style_context(w), cls);
  }
}

inline void set_dark_mode(GtkWidget *window, bool dark) {
  if (!window) return;
#ifdef NBASE_HAS_NUI
  nui::gtk3::set_dark_mode(window, dark);
#endif
  GtkStyleContext *ctx = gtk_widget_get_style_context(window);
  if (dark) {
    gtk_style_context_add_class(ctx, "nb-dark");
  } else {
    gtk_style_context_remove_class(ctx, "nb-dark");
  }
}

inline GtkWidget *make_stripe() {
#ifdef NBASE_HAS_NUI
  return nui::gtk3::make_stripe();
#else
  GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
  GtkWidget *s1 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
  GtkWidget *s2 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
  add_class(s1, "nb-stripe-navy");
  add_class(s2, "nb-stripe-red");
  gtk_widget_set_size_request(s2, 180, 4);
  gtk_box_pack_start(GTK_BOX(row), s1, TRUE, TRUE, 0);
  gtk_box_pack_end(GTK_BOX(row), s2, FALSE, FALSE, 0);
  return row;
#endif
}

inline GtkWidget *make_badge(const char *text, bool ok = true) {
#ifdef NBASE_HAS_NUI
  return nui::gtk3::make_badge(text, ok);
#else
  (void)ok;
  GtkWidget *lbl = gtk_label_new(text ? text : "");
  add_class(lbl, "nb-badge");
  return lbl;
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

inline GtkWidget *make_badge_tone(const char *text, const char *tone = "neutral") {
#ifdef NBASE_HAS_NUI
  return nui::gtk3::make_badge_tone(text, to_nui_tone(tone));
#else
  (void)tone;
  GtkWidget *lbl = gtk_label_new(text ? text : "");
  add_class(lbl, "nb-badge");
  return lbl;
#endif
}

inline GtkWidget *make_neutral_badge(const char *text) {
  return make_badge_tone(text, "neutral");
}

inline void clear_container(GtkWidget *box) {
  if (!box) return;
  GList *children = gtk_container_get_children(GTK_CONTAINER(box));
  for (GList *it = children; it != nullptr; it = it->next) {
    gtk_widget_destroy(GTK_WIDGET(it->data));
  }
  g_list_free(children);
}

inline void set_toast(GtkWidget *slot, const char *msg, const char *tone = "neutral") {
  if (!slot) return;
  clear_container(slot);
#ifdef NBASE_HAS_NUI
  GtkWidget *toast = nui::gtk3::make_toast(msg ? msg : "", to_nui_tone(tone));
#else
  (void)tone;
  GtkWidget *toast = gtk_label_new(msg ? msg : "");
  gtk_widget_set_halign(toast, GTK_ALIGN_START);
#endif
  gtk_box_pack_start(GTK_BOX(slot), toast, TRUE, TRUE, 0);
  gtk_widget_show_all(slot);
}

inline void set_alert(
    GtkWidget *slot,
    const char *title,
    const char *description,
    const char *tone = "neutral") {
  if (!slot) return;
  GList *children = gtk_container_get_children(GTK_CONTAINER(slot));
  for (GList *it = children; it != nullptr; it = it->next) {
    gtk_widget_destroy(GTK_WIDGET(it->data));
  }
  g_list_free(children);
#ifdef NBASE_HAS_NUI
  GtkWidget *alert = nui::gtk3::make_alert(
      title ? title : "", description ? description : "", to_nui_tone(tone));
#else
  (void)tone;
  GtkWidget *alert = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
  add_class(alert, "nb-lat-box");
  GtkWidget *t_lbl = gtk_label_new(title ? title : "");
  gtk_widget_set_halign(t_lbl, GTK_ALIGN_START);
  add_class(t_lbl, "nb-card-title");
  gtk_box_pack_start(GTK_BOX(alert), t_lbl, FALSE, FALSE, 0);
  if (description && description[0] != '\0') {
    GtkWidget *d_lbl = gtk_label_new(description);
    gtk_widget_set_halign(d_lbl, GTK_ALIGN_START);
    gtk_label_set_line_wrap(GTK_LABEL(d_lbl), TRUE);
    add_class(d_lbl, "nb-kv-label");
    gtk_box_pack_start(GTK_BOX(alert), d_lbl, FALSE, FALSE, 0);
  }
#endif
  gtk_box_pack_start(GTK_BOX(slot), alert, TRUE, TRUE, 0);
  gtk_widget_show_all(slot);
}

inline GtkWidget *make_empty_state(
    const char *title,
    const char *description = nullptr,
    GtkWidget *action_widget = nullptr) {
#ifdef NBASE_HAS_NUI
  GtkWidget *box = nui::gtk3::make_empty_state(title, description, action_widget);
  gtk_widget_show_all(box);
  return box;
#else
  GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
  add_class(box, "nb-lat-box");
  GtkWidget *t = gtk_label_new(title ? title : "");
  gtk_widget_set_halign(t, GTK_ALIGN_CENTER);
  add_class(t, "nb-card-title");
  gtk_box_pack_start(GTK_BOX(box), t, FALSE, FALSE, 0);
  if (description && description[0] != '\0') {
    GtkWidget *d = gtk_label_new(description);
    gtk_widget_set_halign(d, GTK_ALIGN_CENTER);
    add_class(d, "nb-kv-label");
    gtk_box_pack_start(GTK_BOX(box), d, FALSE, FALSE, 0);
  }
  if (action_widget) {
    gtk_widget_set_halign(action_widget, GTK_ALIGN_CENTER);
    gtk_box_pack_start(GTK_BOX(box), action_widget, FALSE, FALSE, 4);
  }
  gtk_widget_show_all(box);
  return box;
#endif
}

inline GtkWidget *make_card(const char *title, GtkWidget *header_right = nullptr) {
  GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
  add_class(box, "nb-card");
#ifdef NBASE_HAS_NUI
  add_class(box, "nui-card");
#endif
  if (title && title[0]) {
    GtkWidget *hdr = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *lbl = gtk_label_new(title);
    gtk_widget_set_halign(lbl, GTK_ALIGN_START);
    add_class(lbl, "nb-card-title");
    gtk_box_pack_start(GTK_BOX(hdr), lbl, TRUE, TRUE, 0);
    if (header_right) {
      gtk_box_pack_end(GTK_BOX(hdr), header_right, FALSE, FALSE, 0);
    }
    gtk_box_pack_start(GTK_BOX(box), hdr, FALSE, FALSE, 0);
  }
  return box;
}

inline GtkWidget *make_divider(const char *label = nullptr) {
#ifdef NBASE_HAS_NUI
  return nui::gtk3::make_divider(label);
#else
  if (!label || label[0] == '\0') {
    return gtk_separator_new(GTK_ORIENTATION_HORIZONTAL);
  }
  GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
  GtkWidget *left = gtk_separator_new(GTK_ORIENTATION_HORIZONTAL);
  GtkWidget *lbl = gtk_label_new(label);
  add_class(lbl, "nb-muted");
  GtkWidget *right = gtk_separator_new(GTK_ORIENTATION_HORIZONTAL);
  gtk_widget_set_valign(left, GTK_ALIGN_CENTER);
  gtk_widget_set_valign(right, GTK_ALIGN_CENTER);
  gtk_box_pack_start(GTK_BOX(row), left, TRUE, TRUE, 0);
  gtk_box_pack_start(GTK_BOX(row), lbl, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(row), right, TRUE, TRUE, 0);
  return row;
#endif
}

inline GtkWidget *make_toolbar(GtkWidget *left_box = nullptr, GtkWidget *right_box = nullptr) {
#ifdef NBASE_HAS_NUI
  return nui::gtk3::make_toolbar(left_box, right_box);
#else
  GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
  add_class(bar, "nb-card");
  if (left_box) gtk_box_pack_start(GTK_BOX(bar), left_box, TRUE, TRUE, 0);
  if (right_box) gtk_box_pack_end(GTK_BOX(bar), right_box, FALSE, FALSE, 0);
  return bar;
#endif
}

inline GtkWidget *make_list_item(
    const char *title,
    const char *subtitle = nullptr,
    const char *badge_text = nullptr,
    const char *tone = "neutral",
    bool selected = false) {
#ifdef NBASE_HAS_NUI
  return nui::gtk3::make_list_item(title, subtitle, badge_text, to_nui_tone(tone), selected);
#else
  (void)selected;
  GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
  add_class(row, "nb-result-card");
  GtkWidget *left = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
  GtkWidget *t = gtk_label_new(title ? title : "");
  gtk_widget_set_halign(t, GTK_ALIGN_START);
  gtk_label_set_ellipsize(GTK_LABEL(t), PANGO_ELLIPSIZE_END);
  add_class(t, "nb-result-id");
  gtk_box_pack_start(GTK_BOX(left), t, FALSE, FALSE, 0);
  if (subtitle && subtitle[0] != '\0') {
    GtkWidget *s = gtk_label_new(subtitle);
    gtk_widget_set_halign(s, GTK_ALIGN_START);
    gtk_label_set_ellipsize(GTK_LABEL(s), PANGO_ELLIPSIZE_END);
    add_class(s, "nb-result-meta");
    gtk_box_pack_start(GTK_BOX(left), s, FALSE, FALSE, 0);
  }
  gtk_box_pack_start(GTK_BOX(row), left, TRUE, TRUE, 0);
  if (badge_text && badge_text[0] != '\0') {
    GtkWidget *b = make_badge_tone(badge_text, tone);
    gtk_widget_set_valign(b, GTK_ALIGN_CENTER);
    gtk_box_pack_end(GTK_BOX(row), b, FALSE, FALSE, 0);
  }
  return row;
#endif
}

inline GtkWidget *make_pagination(
    const char *info_text,
    bool can_prev,
    bool can_next,
    GtkWidget **out_prev_btn = nullptr,
    GtkWidget **out_next_btn = nullptr) {
#ifdef NBASE_HAS_NUI
  return nui::gtk3::make_pagination(info_text, can_prev, can_next, out_prev_btn, out_next_btn);
#else
  GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
  GtkWidget *info = gtk_label_new(info_text ? info_text : "");
  gtk_widget_set_halign(info, GTK_ALIGN_START);
  add_class(info, "nb-sub");
  gtk_box_pack_start(GTK_BOX(bar), info, TRUE, TRUE, 0);
  GtkWidget *prev = gtk_button_new_with_label("Prev");
  gtk_widget_set_sensitive(prev, can_prev ? TRUE : FALSE);
  GtkWidget *next = gtk_button_new_with_label("Next");
  gtk_widget_set_sensitive(next, can_next ? TRUE : FALSE);
  gtk_box_pack_end(GTK_BOX(bar), next, FALSE, FALSE, 0);
  gtk_box_pack_end(GTK_BOX(bar), prev, FALSE, FALSE, 0);
  if (out_prev_btn) *out_prev_btn = prev;
  if (out_next_btn) *out_next_btn = next;
  return bar;
#endif
}

inline GtkWidget *make_button(const char *label, bool primary = false) {
#ifdef NBASE_HAS_NUI
  GtkWidget *btn = nui::gtk3::make_button(label, primary ? NUI_BTN_PRIMARY : NUI_BTN_SECONDARY);
#else
  GtkWidget *btn = gtk_button_new_with_label(label);
#endif
  add_class(btn, primary ? "nb-btn-primary" : "nb-btn");
  return btn;
}

inline GtkWidget *make_danger_button(const char *label) {
#ifdef NBASE_HAS_NUI
  GtkWidget *btn = nui::gtk3::make_button(label, NUI_BTN_DANGER);
#else
  GtkWidget *btn = gtk_button_new_with_label(label);
#endif
  add_class(btn, "nb-btn");
  return btn;
}

inline GtkWidget *make_input(
    const char *placeholder = nullptr,
    const char *initial_text = nullptr,
    bool editable = true,
    bool secret = false,
    bool mono = false) {
#ifdef NBASE_HAS_NUI
  GtkWidget *entry = nui::gtk3::make_input(placeholder, initial_text);
#else
  GtkWidget *entry = gtk_entry_new();
  if (placeholder && placeholder[0] != '\0') {
    gtk_entry_set_placeholder_text(GTK_ENTRY(entry), placeholder);
  }
  if (initial_text && initial_text[0] != '\0') {
    gtk_entry_set_text(GTK_ENTRY(entry), initial_text);
  }
#endif
  if (!editable) gtk_editable_set_editable(GTK_EDITABLE(entry), FALSE);
  if (secret) gtk_entry_set_visibility(GTK_ENTRY(entry), FALSE);
  if (mono) add_class(entry, "nb-mono");
  return entry;
}

inline GtkWidget *make_search_input(
    const char *placeholder = nullptr,
    const char *initial_text = nullptr,
    bool editable = true,
    bool mono = false) {
#ifdef NBASE_HAS_NUI
  GtkWidget *entry = nui::gtk3::make_search_input(placeholder, initial_text);
  if (!editable) gtk_editable_set_editable(GTK_EDITABLE(entry), FALSE);
  if (mono) add_class(entry, "nb-mono");
  return entry;
#else
  return make_input(placeholder, initial_text, editable, false, mono);
#endif
}

inline GtkWidget *make_select(
    const char *const *options = nullptr,
    size_t count = 0U,
    int active_index = 0) {
#ifdef NBASE_HAS_NUI
  return nui::gtk3::make_select(options, count, active_index);
#else
  GtkWidget *combo = gtk_combo_box_text_new();
  if (options) {
    for (size_t i = 0U; i < count; i++) {
      if (options[i]) {
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(combo), options[i]);
      }
    }
    if (count > 0U) {
      int idx = (active_index >= 0 && static_cast<size_t>(active_index) < count) ? active_index : 0;
      gtk_combo_box_set_active(GTK_COMBO_BOX(combo), idx);
    }
  }
  return combo;
#endif
}

inline GtkWidget *make_tabs(
    const char *const *labels,
    size_t count,
    int active_index = 0,
    std::vector<GtkWidget *> *out_buttons = nullptr) {
#ifdef NBASE_HAS_NUI
  GtkWidget *bar = nui::gtk3::make_tabs(labels, count, active_index, out_buttons);
  add_class(bar, "nb-tabbar");
  if (out_buttons) {
    for (size_t i = 0U; i < out_buttons->size(); i++) {
      if ((*out_buttons)[i]) {
        add_class((*out_buttons)[i], (static_cast<int>(i) == active_index) ? "nb-tab-active" : "nb-tab");
      }
    }
  }
  return bar;
#else
  GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
  add_class(bar, "nb-tabbar");
  if (out_buttons) out_buttons->clear();
  if (!labels) return bar;
  for (size_t i = 0U; i < count; i++) {
    GtkWidget *btn = gtk_button_new_with_label(labels[i] ? labels[i] : "");
    add_class(btn, (static_cast<int>(i) == active_index) ? "nb-tab-active" : "nb-tab");
    gtk_box_pack_start(GTK_BOX(bar), btn, FALSE, FALSE, 0);
    if (out_buttons) out_buttons->push_back(btn);
  }
  return bar;
#endif
}

inline void set_active_tab(GtkWidget *const *buttons, size_t count, int active_index) {
  if (!buttons) return;
#ifdef NBASE_HAS_NUI
  nui::gtk3::set_active_tab(buttons, count, active_index);
#endif
  for (size_t i = 0U; i < count; i++) {
    if (!buttons[i]) continue;
    GtkStyleContext *ctx = gtk_widget_get_style_context(buttons[i]);
    gtk_style_context_remove_class(ctx, "nb-tab");
    gtk_style_context_remove_class(ctx, "nb-tab-active");
    gtk_style_context_add_class(ctx, (static_cast<int>(i) == active_index) ? "nb-tab-active" : "nb-tab");
  }
}

inline GtkWidget *make_progress_bar(
    const char *label,
    double percent,
    GtkWidget **out_bar,
    GtkWidget **out_val_lbl) {
#ifdef NBASE_HAS_NUI
  return nui::gtk3::make_progress_bar(label, percent, out_bar, out_val_lbl);
#else
  double clamped = percent;
  if (!(clamped == clamped)) clamped = 0.0;
  if (clamped < 0.0) clamped = 0.0;
  if (clamped > 100.0) clamped = 100.0;
  GtkWidget *wrap = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
  GtkWidget *head = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
  GtkWidget *lbl = gtk_label_new(label ? label : "");
  gtk_widget_set_halign(lbl, GTK_ALIGN_START);
  add_class(lbl, "nb-kv-label");
  char pct_buf[16];
  std::snprintf(pct_buf, sizeof(pct_buf), "%d%%", static_cast<int>(clamped + 0.5));
  GtkWidget *val = gtk_label_new(pct_buf);
  gtk_widget_set_halign(val, GTK_ALIGN_END);
  add_class(val, "nb-mono");
  gtk_box_pack_start(GTK_BOX(head), lbl, TRUE, TRUE, 0);
  gtk_box_pack_end(GTK_BOX(head), val, FALSE, FALSE, 0);
  GtkWidget *bar = gtk_progress_bar_new();
  gtk_progress_bar_set_show_text(GTK_PROGRESS_BAR(bar), FALSE);
  gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(bar), clamped / 100.0);
  gtk_box_pack_start(GTK_BOX(wrap), head, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(wrap), bar, FALSE, FALSE, 0);
  if (out_bar) *out_bar = bar;
  if (out_val_lbl) *out_val_lbl = val;
  return wrap;
#endif
}

inline void set_progress_bar(GtkWidget *bar, GtkWidget *val_lbl, double percent) {
#ifdef NBASE_HAS_NUI
  nui::gtk3::set_progress_bar(bar, val_lbl, percent);
#else
  double clamped = percent;
  if (!(clamped == clamped)) clamped = 0.0;
  if (clamped < 0.0) clamped = 0.0;
  if (clamped > 100.0) clamped = 100.0;
  if (bar) gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(bar), clamped / 100.0);
  if (val_lbl) {
    char pct_buf[16];
    std::snprintf(pct_buf, sizeof(pct_buf), "%d%%", static_cast<int>(clamped + 0.5));
    gtk_label_set_text(GTK_LABEL(val_lbl), pct_buf);
  }
#endif
}

inline GtkWidget *make_kv_item(const char *key, const char *value, GtkWidget **out_val_lbl = nullptr) {
#ifdef NBASE_HAS_NUI
  GtkWidget *item = nui::gtk3::make_kv_item(key, value, out_val_lbl);
  add_class(item, "nb-lat-box");
  return item;
#else
  GtkWidget *lb = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
  add_class(lb, "nb-lat-box");
  GtkWidget *ll = gtk_label_new(key ? key : "");
  gtk_widget_set_halign(ll, GTK_ALIGN_START);
  add_class(ll, "nb-stat-label");
  GtkWidget *vl = gtk_label_new((value && value[0]) ? value : "\xE2\x80\x94");
  gtk_widget_set_halign(vl, GTK_ALIGN_START);
  add_class(vl, "nb-kv-val");
  gtk_box_pack_start(GTK_BOX(lb), ll, FALSE, FALSE, 0);
  gtk_box_pack_start(GTK_BOX(lb), vl, FALSE, FALSE, 0);
  if (out_val_lbl) *out_val_lbl = vl;
  return lb;
#endif
}

inline GtkWidget *make_table_row(
    const char *const *cells,
    size_t count,
    bool header = false,
    bool selected = false) {
#ifdef NBASE_HAS_NUI
  return nui::gtk3::make_table_row(cells, count, header, selected);
#else
  (void)header;
  (void)selected;
  GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
  gtk_box_set_homogeneous(GTK_BOX(row), TRUE);
  if (cells) {
    for (size_t i = 0U; i < count; i++) {
      GtkWidget *lbl = gtk_label_new(cells[i] ? cells[i] : "");
      gtk_widget_set_halign(lbl, GTK_ALIGN_START);
      add_class(lbl, "nb-mono");
      gtk_box_pack_start(GTK_BOX(row), lbl, TRUE, TRUE, 0);
    }
  }
  return row;
#endif
}

inline void copy_to_clipboard(const std::string &text) {
  GtkClipboard *cb = gtk_clipboard_get(GDK_SELECTION_CLIPBOARD);
  if (cb) {
    gtk_clipboard_set_text(cb, text.c_str(), static_cast<gint>(text.size()));
    gtk_clipboard_store(cb);
  }
}

inline void set_copy_button_text(GtkWidget *btn, const char *text_to_copy) {
  if (!btn) return;
  g_object_set_data_full(
      G_OBJECT(btn),
      "nui-copy-text",
      g_strdup(text_to_copy ? text_to_copy : ""),
      g_free);
}

inline GtkWidget *make_copy_button(
    const char *text_to_copy,
    const char *label = "Copy",
    const char *copied_label = "Copied!") {
#ifdef NBASE_HAS_NUI
  return nui::gtk3::make_copy_button(text_to_copy, label, copied_label);
#else
  const char *lbl = (label && label[0] != '\0') ? label : "Copy";
  const char *clbl = (copied_label && copied_label[0] != '\0') ? copied_label : "Copied!";
  GtkWidget *btn = gtk_button_new_with_label(lbl);
  gtk_style_context_add_class(gtk_widget_get_style_context(btn), "nui-btn");
  gtk_style_context_add_class(gtk_widget_get_style_context(btn), "nui-copy-btn");
  set_copy_button_text(btn, text_to_copy);
  g_object_set_data_full(G_OBJECT(btn), "nui-copy-label", g_strdup(lbl), g_free);
  g_object_set_data_full(G_OBJECT(btn), "nui-copy-copied-label", g_strdup(clbl), g_free);
  g_signal_connect(
      btn,
      "clicked",
      G_CALLBACK(+[](GtkButton *b, gpointer) {
        if (!b) return;
        const char *txt = static_cast<const char *>(g_object_get_data(G_OBJECT(b), "nui-copy-text"));
        const char *cl = static_cast<const char *>(g_object_get_data(G_OBJECT(b), "nui-copy-copied-label"));
        if (txt) copy_to_clipboard(txt);
        gtk_button_set_label(b, (cl && cl[0] != '\0') ? cl : "Copied!");
        gtk_style_context_add_class(gtk_widget_get_style_context(GTK_WIDGET(b)), "nui-copy-btn-copied");
        guint old_tid = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(b), "nui-copy-timer"));
        if (old_tid != 0U) g_source_remove(old_tid);
        guint tid = g_timeout_add(
            1500U,
            +[](gpointer data) -> gboolean {
              GtkWidget *w = GTK_WIDGET(data);
              const char *il = static_cast<const char *>(g_object_get_data(G_OBJECT(w), "nui-copy-label"));
              gtk_button_set_label(GTK_BUTTON(w), (il && il[0] != '\0') ? il : "Copy");
              gtk_style_context_remove_class(gtk_widget_get_style_context(w), "nui-copy-btn-copied");
              g_object_set_data(G_OBJECT(w), "nui-copy-timer", GUINT_TO_POINTER(0U));
              return G_SOURCE_REMOVE;
            },
            b);
        g_object_set_data(G_OBJECT(b), "nui-copy-timer", GUINT_TO_POINTER(tid));
      }),
      nullptr);
  g_signal_connect(
      btn,
      "destroy",
      G_CALLBACK(+[](GtkWidget *w, gpointer) {
        guint tid = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(w), "nui-copy-timer"));
        if (tid != 0U) {
          g_source_remove(tid);
          g_object_set_data(G_OBJECT(w), "nui-copy-timer", GUINT_TO_POINTER(0U));
        }
      }),
      nullptr);
  return btn;
#endif
}

inline void on_dialog_copy_code(GtkButton *btn, gpointer) {
  const char *txt = btn ? static_cast<const char *>(g_object_get_data(G_OBJECT(btn), "nbase-copy-text")) : nullptr;
  if (txt) {
    copy_to_clipboard(txt);
    gtk_button_set_label(btn, "Copied!");
  }
}

inline GtkWidget *make_code_block(
    const char *title,
    const char *code,
    GtkWidget *action_widget = nullptr,
    GtkWidget **out_text_view = nullptr) {
#ifdef NBASE_HAS_NUI
  GtkWidget *tv = nullptr;
  GtkWidget *block = nui::gtk3::make_code_block(title, code, action_widget, &tv);
  if (tv) {
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(tv), GTK_WRAP_WORD_CHAR);
  }
  if (out_text_view) *out_text_view = tv;
  return block;
#else
  GtkWidget *wrap = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
  add_class(wrap, "nb-lat-box");
  if ((title && title[0] != '\0') || action_widget) {
    GtkWidget *head = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    if (title && title[0] != '\0') {
      GtkWidget *t = gtk_label_new(title);
      gtk_widget_set_halign(t, GTK_ALIGN_START);
      add_class(t, "nb-stat-label");
      gtk_box_pack_start(GTK_BOX(head), t, TRUE, TRUE, 0);
    }
    if (action_widget) gtk_box_pack_end(GTK_BOX(head), action_widget, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(wrap), head, FALSE, FALSE, 0);
  }
  GtkWidget *tv = gtk_text_view_new();
  gtk_text_view_set_editable(GTK_TEXT_VIEW(tv), FALSE);
  gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(tv), FALSE);
  gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(tv), GTK_WRAP_WORD_CHAR);
  gtk_text_view_set_left_margin(GTK_TEXT_VIEW(tv), 10);
  gtk_text_view_set_right_margin(GTK_TEXT_VIEW(tv), 10);
  gtk_text_view_set_top_margin(GTK_TEXT_VIEW(tv), 6);
  gtk_text_view_set_bottom_margin(GTK_TEXT_VIEW(tv), 6);
  add_class(tv, "nb-mono");
  if (code) gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(tv)), code, -1);
  gtk_box_pack_start(GTK_BOX(wrap), tv, TRUE, TRUE, 0);
  if (out_text_view) *out_text_view = tv;
  return wrap;
#endif
}

inline void show_info_dialog(GtkWidget *parent, const char *title, const std::string &body) {
  GtkWidget *dlg = gtk_dialog_new_with_buttons(
      title, parent ? GTK_WINDOW(parent) : nullptr,
      static_cast<GtkDialogFlags>(GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT),
      "_Close", GTK_RESPONSE_CLOSE, nullptr);
  gtk_window_set_default_size(GTK_WINDOW(dlg), 660, 400);
  GtkWidget *content = gtk_dialog_get_content_area(GTK_DIALOG(dlg));
  GtkWidget *scroll = gtk_scrolled_window_new(nullptr, nullptr);
  gtk_widget_set_hexpand(scroll, TRUE);
  gtk_widget_set_vexpand(scroll, TRUE);
  GtkWidget *copy_btn = make_copy_button(body.c_str(), "Copy", "Copied!");
  gtk_container_add(GTK_CONTAINER(scroll), make_code_block(title, body.c_str(), copy_btn));
  gtk_box_pack_start(GTK_BOX(content), scroll, TRUE, TRUE, 6);
  gtk_widget_show_all(dlg);
  gtk_dialog_run(GTK_DIALOG(dlg));
  gtk_widget_destroy(dlg);
}

inline bool confirm_dialog(
    GtkWidget *parent,
    const char *title,
    const char *message,
    const char *confirm_label = "Confirm",
    bool danger = false) {
#ifdef NBASE_HAS_NUI
  return nui::gtk3::confirm_dialog(
      parent ? GTK_WINDOW(parent) : nullptr, title, message, confirm_label, danger);
#else
  GtkWidget *dlg = gtk_dialog_new();
  gtk_window_set_title(GTK_WINDOW(dlg), (title && title[0] != '\0') ? title : "Confirm");
  if (parent) gtk_window_set_transient_for(GTK_WINDOW(dlg), GTK_WINDOW(parent));
  gtk_window_set_modal(GTK_WINDOW(dlg), TRUE);
  gtk_window_set_destroy_with_parent(GTK_WINDOW(dlg), TRUE);
  GtkWidget *cancel_btn = make_button("Cancel", false);
  const char *ok_lbl = (confirm_label && confirm_label[0] != '\0') ? confirm_label : "Confirm";
  GtkWidget *ok_btn = danger ? make_danger_button(ok_lbl) : make_button(ok_lbl, true);
  gtk_dialog_add_action_widget(GTK_DIALOG(dlg), cancel_btn, GTK_RESPONSE_CANCEL);
  gtk_dialog_add_action_widget(GTK_DIALOG(dlg), ok_btn, GTK_RESPONSE_ACCEPT);
  gtk_dialog_set_default_response(GTK_DIALOG(dlg), danger ? GTK_RESPONSE_CANCEL : GTK_RESPONSE_ACCEPT);
  GtkWidget *area = gtk_dialog_get_content_area(GTK_DIALOG(dlg));
  gtk_container_set_border_width(GTK_CONTAINER(area), 12);
  GtkWidget *lbl = gtk_label_new(message ? message : "");
  gtk_label_set_line_wrap(GTK_LABEL(lbl), TRUE);
  gtk_box_pack_start(GTK_BOX(area), lbl, TRUE, TRUE, 0);
  gtk_widget_show_all(dlg);
  const gint resp = gtk_dialog_run(GTK_DIALOG(dlg));
  gtk_widget_destroy(dlg);
  return resp == GTK_RESPONSE_ACCEPT;
#endif
}

inline void open_url(const std::string &target) {
#ifdef NBASE_HAS_NUI
  nui::gtk3::open_url_safe(target.c_str());
#else
  (void)gtk_show_uri_on_window(nullptr, target.c_str(), GDK_CURRENT_TIME, nullptr);
#endif
}

inline bool open_dir(const std::string &dir_path) {
  if (!nbase_studio_cli::is_existing_dir_path(dir_path)) return false;
  std::string abs_path = dir_path;
  char resolved[4096];
  if (realpath(dir_path.c_str(), resolved) != nullptr) {
    abs_path = resolved;
  }
  std::string uri;
  if (!nbase_studio_cli::path_to_file_uri(abs_path, uri)) return false;
  open_url(uri);
  return true;
}

inline GtkWidget *make_chip_group(
    const char *const *labels,
    size_t count,
    size_t active_idx,
    std::vector<GtkWidget *> *out_chips) {
#ifdef NBASE_HAS_NUI
  return nui::gtk3::make_chip_group(labels, count, active_idx, out_chips);
#else
  GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
  if (out_chips) out_chips->clear();
  for (size_t i = 0U; i < count; i++) {
    GtkWidget *chip = make_button((labels && labels[i]) ? labels[i] : "", i == active_idx);
    gtk_box_pack_start(GTK_BOX(bar), chip, FALSE, FALSE, 0);
    if (out_chips) out_chips->push_back(chip);
  }
  return bar;
#endif
}

inline void set_active_chip(GtkWidget *const *chips, size_t count, size_t active_idx) {
#ifdef NBASE_HAS_NUI
  nui::gtk3::set_active_chip(chips, count, active_idx);
#else
  if (!chips) return;
  for (size_t i = 0U; i < count; i++) {
    if (!chips[i]) continue;
    GtkStyleContext *ctx = gtk_widget_get_style_context(chips[i]);
    if (i == active_idx) {
      gtk_style_context_add_class(ctx, "nb-btn-primary");
    } else {
      gtk_style_context_remove_class(ctx, "nb-btn-primary");
    }
  }
#endif
}

inline void set_chip_text(GtkWidget *chip, const char *label, size_t count) {
  if (!chip) return;
  std::string text = (label && label[0] != '\0') ? label : "";
  text += "  (";
  text += std::to_string(static_cast<unsigned long long>(count));
  text += ")";
  gtk_button_set_label(GTK_BUTTON(chip), text.c_str());
}

inline GtkWidget *make_switch(
    const char *label = nullptr,
    bool checked = false,
    GtkWidget **out_switch = nullptr) {
#ifdef NBASE_HAS_NUI
  return nui::gtk3::make_switch(label, checked, out_switch);
#else
  GtkWidget *chk = gtk_check_button_new_with_label(label ? label : "");
  gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(chk), checked ? TRUE : FALSE);
  if (out_switch) *out_switch = chk;
  return chk;
#endif
}

inline bool get_switch_active(GtkWidget *sw) {
  if (!sw) return false;
#ifdef NBASE_HAS_NUI
  return gtk_switch_get_active(GTK_SWITCH(sw)) != FALSE;
#else
  return gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(sw)) != FALSE;
#endif
}

inline GtkWidget *make_status_dot(
    const char *label = nullptr,
    const char *tone = "neutral") {
#ifdef NBASE_HAS_NUI
  return nui::gtk3::make_status_dot(label, to_nui_tone(tone));
#else
  GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
  const char *dot_markup = "<span foreground='#64748b'>&#9679;</span>";
  if (tone && std::strcmp(tone, "ok") == 0) {
    dot_markup = "<span foreground='#047857'>&#9679;</span>";
  } else if (tone && std::strcmp(tone, "warn") == 0) {
    dot_markup = "<span foreground='#b45309'>&#9679;</span>";
  } else if (tone && std::strcmp(tone, "err") == 0) {
    dot_markup = "<span foreground='#b91c1c'>&#9679;</span>";
  }
  GtkWidget *dot = gtk_label_new(nullptr);
  gtk_label_set_markup(GTK_LABEL(dot), dot_markup);
  gtk_widget_set_valign(dot, GTK_ALIGN_CENTER);
  gtk_box_pack_start(GTK_BOX(box), dot, FALSE, FALSE, 0);
  if (label && label[0] != '\0') {
    GtkWidget *lbl = gtk_label_new(label);
    gtk_widget_set_valign(lbl, GTK_ALIGN_CENTER);
    add_class(lbl, "nb-muted");
    gtk_box_pack_start(GTK_BOX(box), lbl, FALSE, FALSE, 0);
  }
  return box;
#endif
}

inline void set_status_dot(GtkWidget *slot, const char *label, const char *tone = "neutral") {
  if (!slot) return;
  clear_container(slot);
  GtkWidget *dot = make_status_dot(label, tone);
  gtk_widget_set_valign(dot, GTK_ALIGN_CENTER);
  gtk_box_pack_start(GTK_BOX(slot), dot, FALSE, FALSE, 0);
  gtk_widget_show_all(slot);
}

inline GtkWidget *make_accordion(
    const char *title,
    GtkWidget *child = nullptr,
    bool expanded = false) {
#ifdef NBASE_HAS_NUI
  return nui::gtk3::make_accordion(title, child, expanded);
#else
  GtkWidget *exp = gtk_expander_new(title ? title : "");
  gtk_expander_set_expanded(GTK_EXPANDER(exp), expanded ? TRUE : FALSE);
  if (child) {
    gtk_container_add(GTK_CONTAINER(exp), child);
  }
  return exp;
#endif
}

inline GtkWidget *make_skeleton_line(int height_px = 14, int width_px = -1) {
#ifdef NBASE_HAS_NUI
  return nui::gtk3::make_skeleton_line(height_px, width_px);
#else
  GtkWidget *line = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
  gtk_widget_set_size_request(line, width_px > 0 ? width_px : -1, height_px > 4 ? height_px : 4);
  gtk_widget_set_hexpand(line, width_px > 0 ? FALSE : TRUE);
  return line;
#endif
}

inline GtkWidget *make_skeleton_card(size_t lines = 3U, int line_height_px = 14) {
#ifdef NBASE_HAS_NUI
  return nui::gtk3::make_skeleton_card(lines, line_height_px);
#else
  GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
  size_t count = lines > 0U ? lines : 1U;
  if (count > 8U) count = 8U;
  for (size_t i = 0U; i < count; ++i) {
    gtk_box_pack_start(GTK_BOX(card), make_skeleton_line(line_height_px, -1), FALSE, FALSE, 0);
  }
  return card;
#endif
}

inline GtkWidget *make_breadcrumbs(
    const char *root,
    const char *section,
    const char *page) {
#ifdef NBASE_HAS_NUI
  const nui::gtk3::BreadcrumbItem items[3] = {
      {root ? root : "", false},
      {section ? section : "", false},
      {page ? page : "", true},
  };
  return nui::gtk3::make_breadcrumbs(items, 3U);
#else
  std::string text = std::string(root ? root : "") + " / " +
                     (section ? section : "") + " / " +
                     (page ? page : "");
  GtkWidget *lbl = gtk_label_new(text.c_str());
  gtk_widget_set_halign(lbl, GTK_ALIGN_START);
  add_class(lbl, "nb-muted");
  return lbl;
#endif
}

inline void set_breadcrumbs(
    GtkWidget *slot,
    const char *root,
    const char *section,
    const char *page) {
  if (!slot) return;
  clear_container(slot);
  GtkWidget *bc = make_breadcrumbs(root, section, page);
  gtk_widget_set_halign(bc, GTK_ALIGN_START);
  gtk_box_pack_start(GTK_BOX(slot), bc, FALSE, FALSE, 0);
  gtk_widget_show_all(slot);
}

inline GtkWidget *make_stepper(
    const char *const *labels,
    const int *states,
    size_t count) {
#ifdef NBASE_HAS_NUI
  if (!labels || count == 0U) return nui::gtk3::make_stepper(nullptr, 0U);
  std::vector<nui::gtk3::StepperItem> items(count);
  for (size_t i = 0U; i < count; ++i) {
    items[i].label = labels[i] ? labels[i] : "";
    const int st = states ? states[i] : 0;
    if (st == 2) {
      items[i].state = nui::gtk3::STEP_DONE;
    } else if (st == 1) {
      items[i].state = nui::gtk3::STEP_ACTIVE;
    } else {
      items[i].state = nui::gtk3::STEP_PENDING;
    }
  }
  return nui::gtk3::make_stepper(items.data(), count);
#else
  std::string text;
  if (labels) {
    for (size_t i = 0U; i < count; ++i) {
      if (i > 0U) text += "  ->  ";
      const int st = states ? states[i] : 0;
      if (st == 2) {
        text += "[v] ";
      } else if (st == 1) {
        text += "[>] ";
      } else {
        text += "[ ] ";
      }
      text += labels[i] ? labels[i] : "";
    }
  }
  GtkWidget *lbl = gtk_label_new(text.c_str());
  gtk_widget_set_halign(lbl, GTK_ALIGN_START);
  add_class(lbl, "nb-muted");
  return lbl;
#endif
}

inline void set_stepper(
    GtkWidget *slot,
    const char *const *labels,
    const int *states,
    size_t count) {
  if (!slot) return;
  clear_container(slot);
  GtkWidget *st = make_stepper(labels, states, count);
  gtk_widget_set_halign(st, GTK_ALIGN_START);
  gtk_box_pack_start(GTK_BOX(slot), st, FALSE, FALSE, 0);
  gtk_widget_show_all(slot);
}

inline GtkWidget *make_spinner(
    const char *label = nullptr,
    int size_px = 16,
    bool spinning = true) {
#ifdef NBASE_HAS_NUI
  return nui::gtk3::make_spinner(label, size_px, spinning);
#else
  GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
  const int sz = (size_px > 0) ? size_px : 16;
  GtkWidget *sp = gtk_spinner_new();
  gtk_widget_set_size_request(sp, sz, sz);
  if (spinning) {
    gtk_spinner_start(GTK_SPINNER(sp));
  } else {
    gtk_spinner_stop(GTK_SPINNER(sp));
  }
  gtk_box_pack_start(GTK_BOX(box), sp, FALSE, FALSE, 0);
  if (label && label[0] != '\0') {
    GtkWidget *lbl = gtk_label_new(label);
    add_class(lbl, "nb-muted");
    gtk_box_pack_start(GTK_BOX(box), lbl, FALSE, FALSE, 0);
  }
  return box;
#endif
}

inline void set_spinner(
    GtkWidget *slot,
    const char *label,
    bool active,
    int size_px = 14) {
  if (!slot) return;
  clear_container(slot);
  if (!active) {
    gtk_widget_set_no_show_all(slot, TRUE);
    gtk_widget_hide(slot);
    return;
  }
  gtk_widget_set_no_show_all(slot, FALSE);
  GtkWidget *sp = make_spinner(label, size_px, true);
  gtk_widget_set_halign(sp, GTK_ALIGN_START);
  gtk_box_pack_start(GTK_BOX(slot), sp, FALSE, FALSE, 0);
  gtk_widget_show_all(slot);
}

inline GtkWidget *make_kbd_group(
    const char *const *keys,
    size_t count,
    const char *sep = "+") {
#ifdef NBASE_HAS_NUI
  return nui::gtk3::make_kbd_group(keys, count, sep);
#else
  GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
  if (!keys || count == 0U) return box;
  const char *separator = (sep && sep[0] != '\0') ? sep : "+";
  for (size_t i = 0U; i < count; ++i) {
    if (i > 0U) {
      GtkWidget *s = gtk_label_new(separator);
      add_class(s, "nb-muted");
      gtk_box_pack_start(GTK_BOX(box), s, FALSE, FALSE, 0);
    }
    const std::string txt = std::string("[") + (keys[i] ? keys[i] : "") + "]";
    GtkWidget *k = gtk_label_new(txt.c_str());
    add_class(k, "nb-sub");
    gtk_box_pack_start(GTK_BOX(box), k, FALSE, FALSE, 0);
  }
  return box;
#endif
}

inline GtkWidget *make_tag(
    const char *label,
    const char *tone = "neutral",
    bool removable = false,
    GtkWidget **out_remove_btn = nullptr) {
#ifdef NBASE_HAS_NUI
  return nui::gtk3::make_tag(label, to_nui_tone(tone), removable, out_remove_btn);
#else
  GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
  const std::string txt = std::string("[") + (label ? label : "") + "]";
  GtkWidget *lbl = gtk_label_new(txt.c_str());
  add_class(lbl, (tone && std::strcmp(tone, "ok") == 0) ? "nb-badge-ok"
                 : ((tone && std::strcmp(tone, "warn") == 0) ? "nb-badge-warn"
                    : ((tone && std::strcmp(tone, "err") == 0) ? "nb-badge-err" : "nb-muted")));
  gtk_box_pack_start(GTK_BOX(box), lbl, FALSE, FALSE, 0);
  if (removable) {
    GtkWidget *rm = gtk_button_new_with_label("\xC3\x97");
    gtk_button_set_relief(GTK_BUTTON(rm), GTK_RELIEF_NONE);
    gtk_box_pack_start(GTK_BOX(box), rm, FALSE, FALSE, 0);
    if (out_remove_btn) *out_remove_btn = rm;
  } else if (out_remove_btn) {
    *out_remove_btn = nullptr;
  }
  return box;
#endif
}

inline void set_tag(GtkWidget *slot, const char *label, const char *tone = "neutral") {
  if (!slot) return;
  clear_container(slot);
  GtkWidget *tag = make_tag(label, tone, false, nullptr);
  gtk_widget_set_valign(tag, GTK_ALIGN_CENTER);
  gtk_box_pack_start(GTK_BOX(slot), tag, FALSE, FALSE, 0);
  gtk_widget_show_all(slot);
}

inline GtkWidget *make_avatar(
    const char *label,
    const char *tone = "neutral",
    int size_px = 32) {
#ifdef NBASE_HAS_NUI
  return nui::gtk3::make_avatar(label, to_nui_tone(tone), size_px);
#else
  const int sz = (size_px >= 16) ? size_px : 32;
  const auto av = nbase_studio_cli::format_collection_avatar(
      label ? label : "", tone && std::strcmp(tone, "ok") == 0);
  GtkWidget *lbl = gtk_label_new(av.initials.c_str());
  gtk_widget_set_size_request(lbl, sz, sz);
  gtk_widget_set_halign(lbl, GTK_ALIGN_CENTER);
  gtk_widget_set_valign(lbl, GTK_ALIGN_CENTER);
  add_class(lbl, (tone && std::strcmp(tone, "ok") == 0) ? "nb-badge" : "nb-score-badge");
  if (label && label[0] != '\0') {
    gtk_widget_set_tooltip_text(lbl, label);
  }
  return lbl;
#endif
}

inline void set_avatar(
    GtkWidget *slot,
    const char *label,
    const char *tone = "neutral",
    int size_px = 28) {
  if (!slot) return;
  clear_container(slot);
  GtkWidget *av = make_avatar(label, tone, size_px);
  gtk_widget_set_valign(av, GTK_ALIGN_CENTER);
  gtk_box_pack_start(GTK_BOX(slot), av, FALSE, FALSE, 0);
  gtk_widget_show_all(slot);
}

inline GtkWidget *make_timeline(
    const std::vector<nbase_studio_cli::StudioTimelineEntry> &entries) {
#ifdef NBASE_HAS_NUI
  std::vector<nui::gtk3::TimelineItem> items;
  items.reserve(entries.size());
  for (const auto &e : entries) {
    nui::gtk3::TimelineItem it;
    it.title = e.title.c_str();
    it.desc = e.desc.empty() ? nullptr : e.desc.c_str();
    it.meta = e.meta.empty() ? nullptr : e.meta.c_str();
    it.tone = to_nui_tone(e.tone);
    items.push_back(it);
  }
  return nui::gtk3::make_timeline(items.data(), items.size());
#else
  GtkWidget *list = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
  for (const auto &e : entries) {
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    const char *dot_markup = "<span foreground='#64748b'>&#9679;</span>";
    if (e.tone && std::strcmp(e.tone, "ok") == 0) {
      dot_markup = "<span foreground='#047857'>&#9679;</span>";
    } else if (e.tone && std::strcmp(e.tone, "warn") == 0) {
      dot_markup = "<span foreground='#b45309'>&#9679;</span>";
    } else if (e.tone && std::strcmp(e.tone, "err") == 0) {
      dot_markup = "<span foreground='#b91c1c'>&#9679;</span>";
    }
    GtkWidget *dot = gtk_label_new(nullptr);
    gtk_label_set_markup(GTK_LABEL(dot), dot_markup);
    gtk_widget_set_valign(dot, GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(row), dot, FALSE, FALSE, 0);

    GtkWidget *body = gtk_box_new(GTK_ORIENTATION_VERTICAL, 1);
    GtkWidget *tlbl = gtk_label_new(e.title.c_str());
    gtk_widget_set_halign(tlbl, GTK_ALIGN_START);
    add_class(tlbl, "nb-card-title");
    gtk_box_pack_start(GTK_BOX(body), tlbl, FALSE, FALSE, 0);
    if (!e.meta.empty()) {
      GtkWidget *mlbl = gtk_label_new(e.meta.c_str());
      gtk_widget_set_halign(mlbl, GTK_ALIGN_START);
      add_class(mlbl, "nb-kv-label");
      gtk_box_pack_start(GTK_BOX(body), mlbl, FALSE, FALSE, 0);
    }
    if (!e.desc.empty()) {
      GtkWidget *dlbl = gtk_label_new(e.desc.c_str());
      gtk_widget_set_halign(dlbl, GTK_ALIGN_START);
      gtk_label_set_line_wrap(GTK_LABEL(dlbl), TRUE);
      add_class(dlbl, "nb-result-meta");
      gtk_box_pack_start(GTK_BOX(body), dlbl, FALSE, FALSE, 0);
    }
    gtk_box_pack_start(GTK_BOX(row), body, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(list), row, FALSE, FALSE, 0);
  }
  return list;
#endif
}

inline void set_timeline(
    GtkWidget *slot,
    const std::vector<nbase_studio_cli::StudioTimelineEntry> &entries) {
  if (!slot) return;
  clear_container(slot);
  GtkWidget *tl = make_timeline(entries);
  gtk_box_pack_start(GTK_BOX(slot), tl, TRUE, TRUE, 0);
  gtk_widget_show_all(slot);
}

inline GtkWidget *make_callout(
    const char *title,
    const char *body,
    const char *tone = "neutral") {
#ifdef NBASE_HAS_NUI
  return nui::gtk3::make_callout(title, body, to_nui_tone(tone));
#else
  (void)tone;
  GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
  add_class(box, "nb-lat-box");
  if (title && title[0] != '\0') {
    GtkWidget *tlbl = gtk_label_new(title);
    gtk_widget_set_halign(tlbl, GTK_ALIGN_START);
    gtk_label_set_line_wrap(GTK_LABEL(tlbl), TRUE);
    add_class(tlbl, "nb-card-title");
    gtk_box_pack_start(GTK_BOX(box), tlbl, FALSE, FALSE, 0);
  }
  if (body && body[0] != '\0') {
    GtkWidget *blbl = gtk_label_new(body);
    gtk_widget_set_halign(blbl, GTK_ALIGN_START);
    gtk_label_set_line_wrap(GTK_LABEL(blbl), TRUE);
    add_class(blbl, "nb-result-meta");
    gtk_box_pack_start(GTK_BOX(box), blbl, FALSE, FALSE, 0);
  }
  return box;
#endif
}

inline GtkWidget *make_segmented(
    const char *const *labels,
    size_t count,
    int active_index = 0,
    std::vector<GtkWidget *> *out_buttons = nullptr,
    bool small = false) {
#ifdef NBASE_HAS_NUI
  return nui::gtk3::make_segmented(labels, count, active_index, out_buttons, small);
#else
  (void)small;
  GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
  if (out_buttons) out_buttons->clear();
  if (!labels || count == 0U) return bar;
  for (size_t i = 0U; i < count; ++i) {
    GtkWidget *btn = gtk_button_new_with_label(labels[i] ? labels[i] : "");
    add_class(btn, "nb-chip");
    if (static_cast<int>(i) == active_index) {
      add_class(btn, "nb-chip-active");
    }
    gtk_box_pack_start(GTK_BOX(bar), btn, FALSE, FALSE, 0);
    if (out_buttons) out_buttons->push_back(btn);
  }
  return bar;
#endif
}

inline void set_segmented_active(
    GtkWidget *const *buttons,
    size_t count,
    int active_index) {
#ifdef NBASE_HAS_NUI
  nui::gtk3::set_segmented_active(buttons, count, active_index);
#else
  if (!buttons) return;
  for (size_t i = 0U; i < count; ++i) {
    if (!buttons[i]) continue;
    GtkStyleContext *ctx = gtk_widget_get_style_context(buttons[i]);
    if (static_cast<int>(i) == active_index) {
      gtk_style_context_add_class(ctx, "nb-chip-active");
    } else {
      gtk_style_context_remove_class(ctx, "nb-chip-active");
    }
  }
#endif
}

}  // namespace linux_studio::ui

#endif  // !_WIN32
#endif  // NBASE_LINUX_STUDIO_COMPONENTS_UI_HPP
