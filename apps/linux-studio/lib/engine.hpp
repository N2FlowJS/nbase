#ifndef NBASE_LINUX_STUDIO_LIB_ENGINE_HPP
#define NBASE_LINUX_STUDIO_LIB_ENGINE_HPP

#ifndef _WIN32

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>

#include "state.hpp"

namespace linux_studio::engine {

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

inline bool is_valid_collection_name(const char *name) {
  if (!name || !name[0] || std::strcmp(name, "default") == 0) return false;
  for (const char *p = name; *p; ++p) {
    char c = *p;
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
          (c >= '0' && c <= '9') || c == '_' || c == '-')) {
      return false;
    }
  }
  return true;
}

inline bool meta_iter_cb(const char *key, const nbase_meta_value_t *val, void *ctx) {
  if (!ctx || !key || !val) return true;
  std::string *out = static_cast<std::string *>(ctx);
  if (!out->empty()) *out += "  ·  ";
  *out += key;
  *out += ": ";
  char vbuf[128];
  switch (val->type) {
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
    case NBASE_META_INT64:
      std::snprintf(vbuf, sizeof(vbuf), "%lld", static_cast<long long>(val->as.i64));
      *out += vbuf;
      break;
    case NBASE_META_DOUBLE:
      std::snprintf(vbuf, sizeof(vbuf), "%.6g", val->as.f64);
      *out += vbuf;
      break;
    case NBASE_META_BOOL:
      *out += val->as.b ? "true" : "false";
      break;
    default:
      *out += "null";
      break;
  }
  return true;
}

inline std::string generate_token() {
  unsigned char bytes[24] = {0};
  FILE *fp = std::fopen("/dev/urandom", "rb");
  if (fp) {
    size_t got = std::fread(bytes, 1, sizeof(bytes), fp);
    (void)got;
    std::fclose(fp);
  }
  static const char HEX[] = "0123456789abcdef";
  std::string out;
  out.reserve(sizeof(bytes) * 2U);
  for (unsigned char b : bytes) {
    out.push_back(HEX[(b >> 4) & 0xFU]);
    out.push_back(HEX[b & 0xFU]);
  }
  return out;
}

inline void load_env_file(State &s) {
  std::string path = s.data_dir + "/nbase.env";
  std::ifstream in(path);
  if (!in.is_open()) return;
  std::string line;
  while (std::getline(in, line)) {
    if (line.rfind("NBASE_API_KEY=", 0) == 0) {
      s.api_token = line.substr(14);
      while (!s.api_token.empty() && (s.api_token.back() == '\r' || s.api_token.back() == '\n')) {
        s.api_token.pop_back();
      }
      break;
    }
  }
}

inline void save_env_file(State &s) {
  std::string path = s.data_dir + "/nbase.env";
  std::ofstream out(path, std::ios::trunc);
  if (!out.is_open()) {
    s.set_status("Failed to write nbase.env.");
    return;
  }
  const char *tok = s.cfg_token_entry ? gtk_entry_get_text(GTK_ENTRY(s.cfg_token_entry)) : "";
  s.api_token = tok ? tok : "";
  out << "NBASE_API_KEY=" << s.api_token << "\n";
  out << "NBASE_SERVER_URL=" << s.url << "\n";
  out.close();
  s.set_status("Saved nbase.env in data directory.");
}

inline void rm_dir_recursive(const std::string &path) {
  DIR *dir = opendir(path.c_str());
  if (!dir) return;
  struct dirent *ent;
  while ((ent = readdir(dir)) != nullptr) {
    if (std::strcmp(ent->d_name, ".") == 0 || std::strcmp(ent->d_name, "..") == 0) continue;
    std::string full = path + "/" + ent->d_name;
    struct stat st;
    if (stat(full.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) {
      rm_dir_recursive(full);
    } else {
      unlink(full.c_str());
    }
  }
  closedir(dir);
  rmdir(path.c_str());
}

}  // namespace linux_studio::engine

#endif  // !_WIN32
#endif  // NBASE_LINUX_STUDIO_LIB_ENGINE_HPP
