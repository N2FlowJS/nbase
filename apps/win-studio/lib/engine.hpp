#ifndef NBASE_WIN_STUDIO_ENGINE_HPP
#define NBASE_WIN_STUDIO_ENGINE_HPP

#ifdef _WIN32

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "state.hpp"

namespace win_studio::engine {

inline const char *metric_str(nbase_metric_t m) {
  switch (m) {
    case NBASE_METRIC_EUCLIDEAN: return "euclidean";
    case NBASE_METRIC_SQUARED_EUCLIDEAN: return "squared_euclidean";
    case NBASE_METRIC_COSINE: return "cosine";
    case NBASE_METRIC_INNER_PRODUCT: return "inner_product";
    case NBASE_METRIC_MANHATTAN: return "manhattan";
    case NBASE_METRIC_CHEBYSHEV: return "chebyshev";
    case NBASE_METRIC_HAMMING: return "hamming";
    default: return "unknown";
  }
}

inline nbase_metric_t metric_from_idx(int idx) {
  switch (idx) {
    case 0: return NBASE_METRIC_COSINE;
    case 1: return NBASE_METRIC_EUCLIDEAN;
    case 2: return NBASE_METRIC_INNER_PRODUCT;
    case 3: return NBASE_METRIC_SQUARED_EUCLIDEAN;
    case 4: return NBASE_METRIC_MANHATTAN;
    case 5: return NBASE_METRIC_CHEBYSHEV;
    case 6: return NBASE_METRIC_HAMMING;
    default: return NBASE_METRIC_COSINE;
  }
}

inline std::string wide_to_utf8(const std::wstring &w) {
  if (w.empty()) return std::string();
  int len = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
  if (len <= 0) return std::string();
  std::string out(static_cast<size_t>(len), '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), &out[0], len, nullptr, nullptr);
  return out;
}

inline std::wstring utf8_to_wide(const std::string &s) {
  if (s.empty()) return std::wstring();
  int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
  if (len <= 0) return std::wstring();
  std::wstring out(static_cast<size_t>(len), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), &out[0], len);
  return out;
}

inline bool meta_iter_cb(const char *key, const nbase_meta_value_t *val, void *user_ctx) {
  auto *out = static_cast<std::string *>(user_ctx);
  if (!key || !val || !out) return true;
  if (!out->empty()) *out += "  |  ";
  *out += key;
  *out += "=";
  char tmp[64];
  switch (val->type) {
    case NBASE_META_INT64:
      std::snprintf(tmp, sizeof(tmp), "%lld", static_cast<long long>(val->as.i64));
      *out += tmp;
      break;
    case NBASE_META_DOUBLE:
      std::snprintf(tmp, sizeof(tmp), "%.6g", val->as.f64);
      *out += tmp;
      break;
    case NBASE_META_BOOL:
      *out += val->as.b ? "true" : "false";
      break;
    case NBASE_META_STRING: {
      const char *sv = val->as.str ? val->as.str : "";
      if (std::strlen(sv) > 96U) {
        out->append(sv, 96U);
        *out += "...";
      } else {
        *out += sv;
      }
      break;
    }
    default:
      *out += "?";
      break;
  }
  return true;
}

inline std::string generate_token(HWND salt_hwnd) {
  static const char hex[] = "0123456789abcdef";
  unsigned int seed = static_cast<unsigned int>(GetTickCount64() ^ reinterpret_cast<uintptr_t>(salt_hwnd));
  std::string out;
  out.reserve(48);
  for (int i = 0; i < 48; i++) {
    seed = seed * 1664525U + 1013904223U;
    out.push_back(hex[(seed >> 16) & 0x0FU]);
  }
  return out;
}

inline void rm_dir_recursive(const std::string &dir) {
  std::string pat = dir + "\\*";
  WIN32_FIND_DATAA fd;
  HANDLE h = FindFirstFileA(pat.c_str(), &fd);
  if (h != INVALID_HANDLE_VALUE) {
    do {
      if (std::strcmp(fd.cFileName, ".") == 0 || std::strcmp(fd.cFileName, "..") == 0) continue;
      std::string full = dir + "\\" + fd.cFileName;
      if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
        rm_dir_recursive(full);
      } else {
        DeleteFileA(full.c_str());
      }
    } while (FindNextFileA(h, &fd));
    FindClose(h);
  }
  RemoveDirectoryA(dir.c_str());
}

inline void load_env_file(State &s) {
  std::string env_path = s.data_dir + "\\nbase.env";
  FILE *fp = std::fopen(env_path.c_str(), "rb");
  if (!fp) return;
  char line[512];
  while (std::fgets(line, static_cast<int>(sizeof(line)), fp)) {
    size_t len = std::strlen(line);
    while (len > 0U && (line[len - 1U] == '\n' || line[len - 1U] == '\r')) {
      line[--len] = '\0';
    }
    if (std::strncmp(line, "NBASE_API_KEY=", 14U) == 0) {
      s.api_token = line + 14U;
    }
  }
  std::fclose(fp);
}

inline void save_env_file(const State &s) {
  std::string env_path = s.data_dir + "\\nbase.env";
  FILE *fp = std::fopen(env_path.c_str(), "wb");
  if (!fp) {
    s.set_status("Failed to write nbase.env.");
    return;
  }
  char tok[256] = {0};
  if (s.cfg_token_edit) GetWindowTextA(s.cfg_token_edit, tok, static_cast<int>(sizeof(tok)));
  std::fprintf(fp, "NBASE_API_KEY=%s\nNBASE_PORT=%u\nNBASE_DATA_DIR=%s\n",
               tok, static_cast<unsigned int>(s.port), s.data_dir.c_str());
  std::fclose(fp);
  s.set_status("Saved configuration to nbase.env.");
}

}  // namespace win_studio::engine

#endif  // _WIN32
#endif  // NBASE_WIN_STUDIO_ENGINE_HPP
