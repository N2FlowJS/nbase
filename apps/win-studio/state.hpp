#ifndef NBASE_WIN_STUDIO_STATE_HPP
#define NBASE_WIN_STUDIO_STATE_HPP

#ifdef _WIN32

#include <cstdint>
#include <string>
#include <vector>

#include "components/ui.hpp"

extern "C" {
#include "nbase.h"
#include "nbase_updater.h"
}
#include "../studio_embeddings.hpp"

namespace win_studio {

enum ControlId {
  ID_TAB_0 = 100,
  ID_TAB_1 = 101,
  ID_TAB_2 = 102,
  ID_TAB_3 = 103,
  ID_TAB_4 = 104,
  ID_BTN_OPEN_WEB = 110,
  ID_BTN_THEME = 111,
  ID_BTN_SAVE = 120,
  ID_BTN_CHECKPOINT = 121,
  ID_BTN_COMPACT = 122,
  ID_BTN_REBUILD = 123,
  ID_BTN_CLEAR_CACHE = 126,
  ID_BTN_CHECK_UPDATE = 124,
  ID_BTN_INSTALL_UPDATE = 125,
  ID_BTN_COL_REFRESH = 130,
  ID_BTN_COL_CREATE = 131,
  ID_BTN_COL_DELETE = 132,
  ID_BTN_COL_OPEN = 133,
  ID_BTN_COL_SWITCH = 134,
  ID_BTN_COL_MAINTAIN = 135,
  ID_BTN_COL_INSPECT = 136,
  ID_BTN_COL_EXPORT = 137,
  ID_BTN_SRCH_RUN = 140,
  ID_BTN_SRCH_COPY = 141,
  ID_BTN_SRCH_CLEAR = 142,
  ID_SRCH_LIST = 143,
  ID_BTN_SRCH_MMR = 144,
  ID_BTN_CFG_SHOW = 150,
  ID_BTN_CFG_GEN = 151,
  ID_BTN_CFG_COPY_TOK = 152,
  ID_BTN_CFG_COPY_URL = 153,
  ID_BTN_CFG_OPEN_DATA = 154,
  ID_BTN_CFG_SAVE_ENV = 155,
  ID_BTN_CFG_COPY_CURL = 156,
  ID_CFG_EMB_COMBO = 157,
  ID_BTN_CFG_EMB_SAVE = 158,
  ID_BTN_CFG_EMB_DEL = 159,
  ID_BTN_CFG_EMB_TEST = 167,
  ID_BTN_CFG_MCP_VSCODE = 168,
  ID_BTN_CFG_MCP_ANTIGRAVITY = 169,
  ID_BTN_CFG_MCP_CLAUDE = 170,
  ID_BTN_CFG_MCP_CODEX = 171,
  ID_BTN_CFG_MCP_OPENCODE = 172,
  ID_BTN_VEC_REFRESH = 160,
  ID_BTN_VEC_PREV = 161,
  ID_BTN_VEC_NEXT = 162,
  ID_BTN_VEC_LOOKUP = 163,
  ID_BTN_VEC_DELETE = 164,
  ID_BTN_VEC_COPY = 165,
  ID_VEC_LIST = 166,
  ID_TIMER_STATS = 201,
  ID_TIMER_SPINNER = 202,
  ID_TIMER_COPY_FEEDBACK = 203
};

struct SearchResultItem {
  uint64_t id = 0ULL;
  double score = 0.0;
  std::wstring text;
  std::wstring meta;
};

struct VectorListEntry {
  uint64_t id = 0ULL;
  nbase_studio_cli::VectorListItemCopy copy;
};

struct State {
  nbase_db_t *db = nullptr;
  nbase_http_server_t *srv = nullptr;
  uint16_t port = 1307U;
  char url[64] = "http://127.0.0.1:1307";
  std::string data_dir;
  std::string active_collection = "default";
  std::string api_token;
  nbase_update_info_t pending_update = {};
  bool has_update_info = false;
  bool show_token = false;
  int cfg_copied_btn_id = 0;
  int active_tab = 0;

  ui::Theme theme;
  HWND hwnd_main = nullptr;
  HWND tab_btns[5] = {nullptr, nullptr, nullptr, nullptr, nullptr};
  HWND btn_open_web = nullptr;
  HWND btn_theme = nullptr;
  mutable std::string status_text = "Ready.";
  mutable std::string status_tone = "neutral";
  nbase_studio_cli::HeaderHealthStatusCopy header_health =
      nbase_studio_cli::summarize_header_health_status(false, nullptr, 0ULL);

  ui::ControlGroup ov_group, col_group, vec_group, srch_group, cfg_group;

  /* Vectors */
  HWND vec_id_edit = nullptr;
  HWND vec_list = nullptr;
  HWND vec_detail = nullptr;
  HWND vec_prev_btn = nullptr;
  HWND vec_next_btn = nullptr;
  uint64_t vec_offset = 0ULL;
  uint64_t vec_total = 0ULL;
  uint32_t vec_count = 0U;
  bool vec_has_items = true;
  bool vec_lookup_missing = false;
  std::vector<VectorListEntry> vec_items;

  /* Overview */
  HWND ov_stats = nullptr;
  HWND ov_tag_edit = nullptr;
  HWND ov_upd_lbl = nullptr;
  HWND ov_check_btn = nullptr;
  bool upd_busy = false;
  std::string upd_stage = "not_checked";
  bool overview_loaded = false;
  int spinner_phase = 0;

  /* Collections */
  HWND col_list = nullptr;
  HWND col_name = nullptr;
  HWND col_dim = nullptr;
  HWND col_metric = nullptr;
  nbase_studio_cli::CollectionFilterMode col_filter = nbase_studio_cli::CollectionFilterMode::ALL;
  nbase_studio_cli::CollectionFilterCounts col_counts;
  size_t col_visible_count = 0U;

  /* Search */
  HWND srch_query = nullptr;
  HWND srch_k = nullptr;
  HWND srch_mode_combo = nullptr;
  HWND srch_emb_combo = nullptr;
  HWND srch_mmr_btn = nullptr;
  bool srch_mmr_on = false;
  HWND srch_list = nullptr;
  bool srch_ran = false;
  std::vector<SearchResultItem> srch_items;

  /* Embedding Models */
  std::vector<studio_emb::ModelConfig> emb_models;
  HWND cfg_emb_combo = nullptr;
  HWND cfg_emb_name = nullptr;
  HWND cfg_emb_url = nullptr;
  HWND cfg_emb_model = nullptr;
  HWND cfg_emb_dim = nullptr;

  /* Config */
  HWND cfg_token_edit = nullptr;
  HWND cfg_show_btn = nullptr;
  HWND cfg_url_edit = nullptr;
  HWND cfg_data_edit = nullptr;
  bool cfg_curl_expanded = true;

  void set_status(const char *msg, const char *tone = "neutral") const {
    if (msg) status_text = msg;
    status_tone = (tone && tone[0] != '\0') ? tone : "neutral";
    if (hwnd_main) {
      RECT cli;
      GetClientRect(hwnd_main, &cli);
      RECT ftr = {0, (cli.bottom > 34) ? (cli.bottom - 34) : 0, cli.right, cli.bottom};
      InvalidateRect(hwnd_main, &ftr, FALSE);
    }
  }

  void set_update_stage(const char *stage) {
    upd_stage = (stage && stage[0] != '\0') ? stage : "not_checked";
    if (hwnd_main && active_tab == 0) {
      RECT rc = {22, 384, 938, 476};
      InvalidateRect(hwnd_main, &rc, FALSE);
    }
  }
};

}  // namespace win_studio

#endif  // _WIN32
#endif  // NBASE_WIN_STUDIO_STATE_HPP
