#ifndef NBASE_LINUX_STUDIO_STATE_HPP
#define NBASE_LINUX_STUDIO_STATE_HPP

#ifndef _WIN32

#include <gtk/gtk.h>

#include <cstdint>
#include <string>
#include <vector>

extern "C" {
#include "nbase.h"
#include "nbase_updater.h"
}
#include "components/ui.hpp"
#include "../studio_embeddings.hpp"

namespace linux_studio {

struct SearchResultItem {
  uint64_t id = 0ULL;
  double score = 0.0;
  std::string text;
  std::string meta;
};

struct State {
  nbase_db_t *db = nullptr;
  nbase_http_server_t *srv = nullptr;
  uint16_t port = 1307U;
  std::string url = "http://127.0.0.1:1307";
  std::string data_dir;
  std::string active_collection = "default";
  std::string api_token;
  nbase_update_info_t pending_update = {};
  bool has_update_info = false;
  bool show_token = false;
  bool dark_mode = false;
  int active_tab = 0;

  GtkWidget *window = nullptr;
  GtkWidget *btn_theme = nullptr;
  GtkWidget *stack = nullptr;
  GtkWidget *tab_btns[5] = {nullptr, nullptr, nullptr, nullptr, nullptr};
  GtkWidget *lbl_page_title = nullptr;
  GtkWidget *lbl_page_sub = nullptr;
  GtkWidget *breadcrumb_slot = nullptr;
  GtkWidget *status_toast_slot = nullptr;
  GtkWidget *hdr_health_slot = nullptr;

  /* Overview */
  GtkWidget *ov_stat_val[4] = {nullptr, nullptr, nullptr, nullptr};
  GtkWidget *ov_stat_sub[4] = {nullptr, nullptr, nullptr, nullptr};
  GtkWidget *ov_lat_val[3] = {nullptr, nullptr, nullptr};
  GtkWidget *ov_cache_lbl = nullptr;
  GtkWidget *ov_cache_val_lbl = nullptr;
  GtkWidget *ov_cache_bar = nullptr;
  GtkWidget *ov_slot_lbl = nullptr;
  GtkWidget *ov_slot_val_lbl = nullptr;
  GtkWidget *ov_slot_bar = nullptr;
  GtkWidget *ov_tag_entry = nullptr;
  GtkWidget *ov_upd_lbl = nullptr;
  GtkWidget *ov_upd_stepper_slot = nullptr;
  GtkWidget *ov_upd_spinner_slot = nullptr;
  GtkWidget *ov_install_btn = nullptr;
  GtkWidget *ov_skeleton_slot = nullptr;
  GtkWidget *ov_alert_slot = nullptr;
  GtkWidget *ov_col_avatar_slot = nullptr;
  GtkWidget *ov_timeline_slot = nullptr;
  std::string upd_stage = "not_checked";
  bool upd_busy = false;
  bool overview_loaded = false;

  /* Collections */
  GtkWidget *col_list = nullptr;
  GtkWidget *col_name_entry = nullptr;
  GtkWidget *col_dim_entry = nullptr;
  GtkWidget *col_metric_combo = nullptr;
  GtkWidget *col_filter_tag_slot = nullptr;
  std::vector<GtkWidget *> col_chips;
  GtkWidget *col_match_lbl = nullptr;
  nbase_studio_cli::CollectionFilterMode col_filter = nbase_studio_cli::CollectionFilterMode::ALL;
  nbase_studio_cli::CollectionFilterCounts col_counts;
  std::vector<std::string> col_names;

  /* Vectors */
  GtkWidget *vec_id_entry = nullptr;
  GtkWidget *vec_list = nullptr;
  GtkWidget *vec_pg_slot = nullptr;
  GtkWidget *vec_detail_view = nullptr;
  uint64_t vec_offset = 0ULL;
  uint64_t vec_total = 0ULL;
  std::vector<uint64_t> vec_ids;

  /* Search */
  GtkWidget *srch_query_entry = nullptr;
  GtkWidget *srch_k_entry = nullptr;
  GtkWidget *srch_mode_combo = nullptr;
  GtkWidget *srch_emb_combo = nullptr;
  GtkWidget *srch_rerank_sw = nullptr;
  GtkWidget *srch_list = nullptr;
  GtkWidget *srch_count_lbl = nullptr;
  std::vector<SearchResultItem> srch_items;

  /* Embedding Models */
  std::vector<studio_emb::ModelConfig> emb_models;
  GtkWidget *cfg_emb_combo = nullptr;
  GtkWidget *cfg_emb_name = nullptr;
  GtkWidget *cfg_emb_url = nullptr;
  GtkWidget *cfg_emb_model = nullptr;
  GtkWidget *cfg_emb_key = nullptr;
  GtkWidget *cfg_emb_dim = nullptr;

  /* Configuration */
  GtkWidget *cfg_token_entry = nullptr;
  GtkWidget *cfg_show_btn = nullptr;
  GtkWidget *cfg_url_entry = nullptr;
  GtkWidget *cfg_data_entry = nullptr;
  GtkWidget *cfg_curl_tv = nullptr;
  GtkWidget *cfg_copy_curl_btn = nullptr;
  GtkWidget *cfg_copy_tok_btn = nullptr;

  void set_status(const char *msg, const char *tone = "neutral") const {
    if (status_toast_slot && msg) {
      ui::set_toast(status_toast_slot, msg, tone);
    }
  }

  void set_header_health(const char *label, const char *tone = "neutral") const {
    if (hdr_health_slot) {
      ui::set_status_dot(hdr_health_slot, label, tone);
    }
  }

  void set_breadcrumbs(int tab) const {
    if (breadcrumb_slot) {
      const auto bc = nbase_studio_cli::format_studio_breadcrumbs(tab);
      ui::set_breadcrumbs(breadcrumb_slot, bc.root_label, bc.section_label, bc.page_label);
    }
  }

  void set_active_collection_avatar() const {
    if (ov_col_avatar_slot) {
      const std::string col = active_collection.empty() ? "default" : active_collection;
      const auto av = nbase_studio_cli::format_collection_avatar(col, db != nullptr);
      ui::set_avatar(ov_col_avatar_slot, av.label.c_str(), av.tone, 28);
    }
  }

  void set_update_stepper(const char *stage, bool busy = false) {
    upd_stage = (stage && stage[0] != '\0') ? stage : "not_checked";
    upd_busy = busy;
    if (ov_upd_stepper_slot) {
      const auto st = nbase_studio_cli::format_update_stepper(upd_stage.c_str());
      ui::set_stepper(ov_upd_stepper_slot, st.labels, st.states, 3U);
    }
    if (ov_upd_spinner_slot) {
      const auto sp = nbase_studio_cli::format_activity_spinner(true, upd_busy, upd_stage.c_str());
      ui::set_spinner(ov_upd_spinner_slot, sp.label, sp.active, sp.size_px);
    }
  }
};

}  // namespace linux_studio

#endif  // !_WIN32
#endif  // NBASE_LINUX_STUDIO_STATE_HPP
