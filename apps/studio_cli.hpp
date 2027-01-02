#ifndef NBASE_APPS_STUDIO_CLI_HPP
#define NBASE_APPS_STUDIO_CLI_HPP

#include "nbase.h"
extern "C" {
#include "rel_table.h"
void nbase_http_server_maintain(nbase_http_server_t *srv,
                                uint64_t wal_threshold_bytes,
                                uint32_t compact_tombstones);
int nbase_http_server_delete_collection(nbase_http_server_t *srv,
                                        const char *name);
}

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <direct.h>
#include <windows.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace nbase_studio_cli {

struct StudioCliOptions {
  uint16_t port = 1307U;
  uint32_t dim = 128U;
  std::string data_dir;
  bool show_help = false;
  bool show_version = false;
  bool dump_status = false;
};

struct NbvHeaderInfo {
  bool present = false;
  uint32_t dim = 0;
  uint32_t metric = 0;
  uint64_t slot_count = 0;
  uint64_t active_count = 0;
  uint64_t size_bytes = 0;
};

struct RelTableHeaderInfo {
  bool present = false;
  bool has_snapshot = false;
  bool has_wal = false;
  uint64_t active_rows = 0;
  uint64_t snapshot_bytes = 0;
  uint64_t wal_bytes = 0;
  uint64_t size_bytes = 0;
};

struct RelTableMaintenanceResult {
  uint64_t active_rows = 0;
  uint64_t tombstones = 0;
  uint32_t swept = 0;
  uint64_t snapshot_bytes = 0;
  uint64_t wal_bytes = 0;
  uint64_t size_bytes = 0;
};

struct CollectionItemSummary {
  std::string name;
  bool is_table = false;
  uint32_t dim = 0;
  uint32_t metric = 0;
  uint64_t active_count = 0;
  uint64_t size_bytes = 0;
  uint64_t wal_bytes = 0;
};

struct DataDirSummary {
  bool initialized = false;
  NbvHeaderInfo default_vectors;
  uint64_t wal_bytes = 0;
  uint64_t table_wal_bytes = 0;
  uint32_t vector_collections = 0;
  uint32_t table_collections = 0;
  std::vector<CollectionItemSummary> collections;
};

inline std::string format_size_human(uint64_t bytes) {
  char buf[32];
  if (bytes < 1024ULL * 1024ULL) {
    std::snprintf(buf, sizeof(buf), "%.1f KB", static_cast<double>(bytes) / 1024.0);
  } else {
    std::snprintf(buf, sizeof(buf), "%.2f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
  }
  return std::string(buf);
}

inline const char *platform_name() {
#ifdef _WIN32
  return "windows-win32";
#else
  return "linux-gtk3";
#endif
}

inline const char *metric_name(uint32_t metric) {
  switch (static_cast<nbase_metric_t>(metric)) {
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

inline bool parse_uint_range(const char *s, unsigned long lo, unsigned long hi,
                             unsigned long *out) {
  if (!s || s[0] < '0' || s[0] > '9') return false;
  errno = 0;
  char *end = nullptr;
  unsigned long val = std::strtoul(s, &end, 10);
  if (errno == ERANGE || !end || *end != '\0') return false;
  if (val < lo || val > hi) return false;
  if (out) *out = val;
  return true;
}

inline bool parse_studio_args(int argc, char **argv, const std::string &default_data_dir,
                              StudioCliOptions &out, std::string &err) {
  out = StudioCliOptions{};
  out.data_dir = default_data_dir;
  err.clear();

  for (int i = 1; i < argc; i++) {
    const char *arg = argv[i];
    if (!arg) continue;
    if (std::strcmp(arg, "--help") == 0 || std::strcmp(arg, "-h") == 0) {
      out.show_help = true;
    } else if (std::strcmp(arg, "--version") == 0 || std::strcmp(arg, "-v") == 0) {
      out.show_version = true;
    } else if (std::strcmp(arg, "--dump-status") == 0) {
      out.dump_status = true;
    } else if (std::strcmp(arg, "--port") == 0) {
      if (i + 1 >= argc) {
        err = "Missing value for --port";
        return false;
      }
      unsigned long parsed = 0;
      if (!parse_uint_range(argv[++i], 1UL, 65535UL, &parsed)) {
        err = std::string("Invalid --port (expected 1..65535): ") + argv[i];
        return false;
      }
      out.port = static_cast<uint16_t>(parsed);
    } else if (std::strcmp(arg, "--dim") == 0) {
      if (i + 1 >= argc) {
        err = "Missing value for --dim";
        return false;
      }
      unsigned long parsed = 0;
      if (!parse_uint_range(argv[++i], 1UL, 65536UL, &parsed)) {
        err = std::string("Invalid --dim (expected 1..65536): ") + argv[i];
        return false;
      }
      out.dim = static_cast<uint32_t>(parsed);
    } else if (std::strcmp(arg, "--data-dir") == 0) {
      if (i + 1 >= argc) {
        err = "Missing value for --data-dir";
        return false;
      }
      const char *val = argv[++i];
      if (!val || val[0] == '\0') {
        err = "Empty --data-dir";
        return false;
      }
      out.data_dir = val;
    } else {
      err = std::string("Unknown option: ") + arg;
      return false;
    }
  }
  return true;
}

inline void print_version() {
  std::printf("nbase-studio v%s (%s)\n", nbase_version(), platform_name());
}

inline void print_usage(const char *prog) {
  const char *name = (prog && prog[0]) ? prog : "nbase-studio";
  std::printf(
      "Usage: %s [--data-dir <path>] [--port <1..65535>] [--dim <1..65536>] "
      "[--dump-status] [--version] [--help]\n",
      name);
}

inline bool read_file_bytes(const std::string &path, uint64_t *size_out) {
#ifdef _WIN32
  WIN32_FILE_ATTRIBUTE_DATA fad;
  if (!GetFileAttributesExA(path.c_str(), GetFileExInfoStandard, &fad)) return false;
  if ((fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) return false;
  ULARGE_INTEGER sz;
  sz.LowPart = fad.nFileSizeLow;
  sz.HighPart = fad.nFileSizeHigh;
  if (size_out) *size_out = static_cast<uint64_t>(sz.QuadPart);
  return true;
#else
  struct stat sb;
  if (stat(path.c_str(), &sb) != 0 || !S_ISREG(sb.st_mode)) return false;
  if (size_out) *size_out = static_cast<uint64_t>(sb.st_size);
  return true;
#endif
}

inline bool is_existing_dir_path(const std::string &path) {
  if (path.empty()) return false;
#ifdef _WIN32
  DWORD attr = GetFileAttributesA(path.c_str());
  return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
#else
  struct stat sb;
  return stat(path.c_str(), &sb) == 0 && S_ISDIR(sb.st_mode);
#endif
}

inline bool path_to_file_uri(const std::string &dir_path, std::string &out_uri) {
  out_uri.clear();
  if (dir_path.empty()) return false;
  std::string norm;
  norm.reserve(dir_path.size());
  for (unsigned char ch : dir_path) {
    if (ch < 0x20U || ch == 0x7fU) return false;
    norm.push_back(ch == '\\' ? '/' : static_cast<char>(ch));
  }
  bool win_drive = (norm.size() >= 2U && std::isalpha(static_cast<unsigned char>(norm[0])) && norm[1] == ':');
  if (norm[0] != '/' && !win_drive) return false;
  if (win_drive && norm.size() > 2U && norm[2] != '/') return false;

  static const char hex[] = "0123456789ABCDEF";
  out_uri = win_drive ? "file:///" : "file://";
  for (size_t i = 0U; i < norm.size(); i++) {
    unsigned char c = static_cast<unsigned char>(norm[i]);
    bool unreserved = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                      (c >= '0' && c <= '9') || c == '-' || c == '.' ||
                      c == '_' || c == '~' || c == '/';
    bool drive_colon = (win_drive && i == 1U && c == ':');
    if (unreserved || drive_colon) {
      out_uri.push_back(static_cast<char>(c));
    } else {
      out_uri.push_back('%');
      out_uri.push_back(hex[(c >> 4U) & 0x0FU]);
      out_uri.push_back(hex[c & 0x0FU]);
    }
  }
  return true;
}

inline bool inspect_nbv_dir(const std::string &dir, NbvHeaderInfo &out) {
  out = NbvHeaderInfo{};
  if (dir.empty()) return false;
#ifdef _WIN32
  const std::string path = dir + "\\vectors.nbv";
#else
  const std::string path = dir + "/vectors.nbv";
#endif
  uint64_t bytes = 0;
  if (!read_file_bytes(path, &bytes)) return false;

  FILE *fp = std::fopen(path.c_str(), "rb");
  if (!fp) return false;
  struct NbvHdrDisk {
    uint8_t magic[8];
    uint32_t version;
    uint32_t dim;
    uint32_t metric;
    uint32_t flags;
    uint64_t slot_count;
    uint64_t active_count;
  } hdr;
  std::memset(&hdr, 0, sizeof(hdr));
  const size_t n = std::fread(&hdr, 1, sizeof(hdr), fp);
  std::fclose(fp);
  if (n != sizeof(hdr) || std::memcmp(hdr.magic, "NBASEVC1", 8) != 0) return false;

  out.present = true;
  out.dim = hdr.dim;
  out.metric = hdr.metric;
  out.slot_count = hdr.slot_count;
  out.active_count = hdr.active_count;
  out.size_bytes = bytes;
  return true;
}

inline bool inspect_rel_table_dir(const std::string &dir, RelTableHeaderInfo &out) {
  out = RelTableHeaderInfo{};
  if (dir.empty()) return false;
#ifdef _WIN32
  const std::string snap_path = dir + "\\table.nbt";
  const std::string wal_path = dir + "\\table.nbwt";
#else
  const std::string snap_path = dir + "/table.nbt";
  const std::string wal_path = dir + "/table.nbwt";
#endif
  uint64_t snap_bytes = 0;
  if (read_file_bytes(snap_path, &snap_bytes)) {
    FILE *fp = std::fopen(snap_path.c_str(), "rb");
    if (fp) {
      struct RelSnapHdrDisk {
        uint8_t magic[8];
        uint32_t version;
        uint32_t reserved;
        uint64_t active_rows;
        uint64_t payload_bytes;
        uint32_t payload_crc32;
        uint32_t header_crc32;
      } hdr;
      std::memset(&hdr, 0, sizeof(hdr));
      const size_t n = std::fread(&hdr, 1, sizeof(hdr), fp);
      std::fclose(fp);
      if (n == sizeof(hdr) && std::memcmp(hdr.magic, "NBASETB1", 8) == 0 && hdr.version == 1U) {
        out.has_snapshot = true;
        out.active_rows = hdr.active_rows;
        out.snapshot_bytes = snap_bytes;
        out.size_bytes += snap_bytes;
      }
    }
  }

  uint64_t wal_bytes = 0;
  if (read_file_bytes(wal_path, &wal_bytes)) {
    FILE *fp = std::fopen(wal_path.c_str(), "rb");
    if (fp) {
      uint8_t magic[8] = {0};
      const size_t n = std::fread(magic, 1, sizeof(magic), fp);
      std::fclose(fp);
      if (n == sizeof(magic) && std::memcmp(magic, "NBASETW1", 8) == 0) {
        out.has_wal = true;
        out.wal_bytes = wal_bytes;
        out.size_bytes += wal_bytes;
      }
    }
  }

  out.present = (out.has_snapshot || out.has_wal);
  return out.present;
}

inline void collect_dir_entry(const std::string &name, const std::string &full, DataDirSummary &sum) {
  NbvHeaderInfo nbv;
  RelTableHeaderInfo rel;
  if (inspect_rel_table_dir(full, rel)) {
    sum.table_collections++;
    sum.table_wal_bytes += rel.wal_bytes;
    CollectionItemSummary item;
    item.name = name;
    item.is_table = true;
    item.dim = 0U;
    item.metric = 0U;
    item.active_count = rel.active_rows;
    item.size_bytes = rel.size_bytes;
    item.wal_bytes = rel.wal_bytes;
    sum.collections.push_back(item);
  } else if (inspect_nbv_dir(full, nbv)) {
    sum.vector_collections++;
    uint64_t col_wal = 0;
#ifdef _WIN32
    (void)read_file_bytes(full + "\\wal.nbw", &col_wal);
#else
    (void)read_file_bytes(full + "/wal.nbw", &col_wal);
#endif
    CollectionItemSummary item;
    item.name = name;
    item.is_table = false;
    item.dim = nbv.dim;
    item.metric = nbv.metric;
    item.active_count = nbv.active_count;
    item.size_bytes = nbv.size_bytes;
    item.wal_bytes = col_wal;
    sum.collections.push_back(item);
  }
}

inline DataDirSummary inspect_data_dir(const std::string &data_dir) {
  DataDirSummary sum;
  if (data_dir.empty()) return sum;

  sum.initialized = inspect_nbv_dir(data_dir, sum.default_vectors);
#ifdef _WIN32
  (void)read_file_bytes(data_dir + "\\wal.nbw", &sum.wal_bytes);
  const std::string col_glob = data_dir + "\\collections\\*";
  WIN32_FIND_DATAA fd;
  HANDLE h = FindFirstFileA(col_glob.c_str(), &fd);
  if (h != INVALID_HANDLE_VALUE) {
    do {
      if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0 &&
          std::strcmp(fd.cFileName, ".") != 0 && std::strcmp(fd.cFileName, "..") != 0) {
        collect_dir_entry(fd.cFileName, data_dir + "\\collections\\" + fd.cFileName, sum);
      }
    } while (FindNextFileA(h, &fd));
    FindClose(h);
  }
#else
  (void)read_file_bytes(data_dir + "/wal.nbw", &sum.wal_bytes);
  const std::string col_dir = data_dir + "/collections";
  DIR *dir = opendir(col_dir.c_str());
  if (dir) {
    struct dirent *ent = nullptr;
    while ((ent = readdir(dir)) != nullptr) {
      if (std::strcmp(ent->d_name, ".") == 0 || std::strcmp(ent->d_name, "..") == 0) continue;
      const std::string full = col_dir + "/" + ent->d_name;
      struct stat sb;
      if (stat(full.c_str(), &sb) == 0 && S_ISDIR(sb.st_mode)) {
        collect_dir_entry(ent->d_name, full, sum);
      }
    }
    closedir(dir);
  }
#endif
  std::sort(sum.collections.begin(), sum.collections.end(),
            [](const CollectionItemSummary &a, const CollectionItemSummary &b) {
              return a.name < b.name;
            });
  return sum;
}

inline std::string json_escape(const std::string &s) {
  std::string out;
  out.reserve(s.size() + 8);
  for (unsigned char ch : s) {
    switch (ch) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\b': out += "\\b"; break;
      case '\f': out += "\\f"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (ch < 0x20) {
          char hex[8];
          std::snprintf(hex, sizeof(hex), "\\u%04x", static_cast<unsigned int>(ch));
          out += hex;
        } else {
          out += static_cast<char>(ch);
        }
        break;
    }
  }
  return out;
}

struct OverviewAlertCopy {
  std::string tone = "neutral";
  std::string title;
  std::string description;
};

inline OverviewAlertCopy format_overview_health_alert(
    uint64_t active_vectors,
    uint64_t total_slots,
    uint64_t tombstones,
    uint64_t text_docs,
    bool hnsw_enabled,
    uint64_t hnsw_active_nodes,
    uint64_t hnsw_deleted_nodes,
    bool mmap_backed,
    uint64_t pending_table_wal_bytes = 0ULL) {
  OverviewAlertCopy a;
  if (pending_table_wal_bytes > 16ULL) {
    a.tone = "warn";
    a.title = "Uncheckpointed Table WAL Detected";
    a.description = format_size_human(pending_table_wal_bytes) +
                    " pending across dim=0 table WAL files; run Maintain on Collections to checkpoint.";
    return a;
  }
  if (total_slots >= 16ULL && tombstones * 4ULL >= total_slots) {
    a.tone = "err";
    a.title = "Storage Compaction Recommended";
    a.description = std::to_string(static_cast<unsigned long long>(tombstones)) + " / " +
                    std::to_string(static_cast<unsigned long long>(total_slots)) +
                    " vector slots are tombstoned; click Compact to reclaim space.";
    return a;
  }
  if (hnsw_enabled && hnsw_active_nodes >= 16ULL &&
      hnsw_deleted_nodes * 4ULL >= hnsw_active_nodes) {
    a.tone = "warn";
    a.title = "HNSW Graph Rebuild Advised";
    a.description = std::to_string(static_cast<unsigned long long>(hnsw_deleted_nodes)) +
                    " deleted graph nodes vs " +
                    std::to_string(static_cast<unsigned long long>(hnsw_active_nodes)) +
                    " active nodes; click Rebuild HNSW to refresh recall.";
    return a;
  }
  if (active_vectors == 0ULL && text_docs == 0ULL) {
    a.tone = "neutral";
    a.title = "Workspace Ready (Empty Collection)";
    a.description = "Insert vectors or documents via HTTP API, CLI, or MCP, or create a dim=0 table.";
    return a;
  }
  a.tone = "ok";
  a.title = "Engine Healthy";
  a.description = std::to_string(static_cast<unsigned long long>(active_vectors)) +
                  " active vectors, " +
                  std::to_string(static_cast<unsigned long long>(text_docs)) +
                  " text docs (" + (mmap_backed ? "mmap-backed" : "in-memory") +
                  (hnsw_enabled ? ", HNSW active)." : ", HNSW off).");
  return a;
}

inline OverviewAlertCopy format_overview_alert(
    const nbase_stats_t &st,
    uint64_t pending_table_wal_bytes = 0ULL) {
  return format_overview_health_alert(
      st.active_vectors,
      st.total_slots,
      st.tombstones,
      st.text_docs,
      st.hnsw_enabled != 0,
      st.hnsw_active_nodes,
      st.hnsw_deleted_nodes,
      st.mmap_backed != 0,
      pending_table_wal_bytes);
}

struct HeaderHealthStatusCopy {
  std::string label = "Connecting...";
  const char *tone = "neutral";
};

inline HeaderHealthStatusCopy summarize_header_health_status(
    bool db_ready,
    const nbase_stats_t *st,
    uint64_t pending_table_wal_bytes = 0ULL) {
  HeaderHealthStatusCopy out;
  if (!db_ready || !st) return out;
  const OverviewAlertCopy al = format_overview_alert(*st, pending_table_wal_bytes);
  if (al.tone == "err") {
    out.label = "Compact Needed";
    out.tone = "err";
    return out;
  }
  if (al.tone == "warn") {
    out.label = (pending_table_wal_bytes > 16ULL) ? "WAL Pending" : "Rebuild Advised";
    out.tone = "warn";
    return out;
  }
  out.label = "Engine Online";
  out.tone = "ok";
  return out;
}

inline std::string build_status_json(const StudioCliOptions &opts) {
  const DataDirSummary sum = inspect_data_dir(opts.data_dir);
#ifdef NBASE_HAS_NUI
  const char *has_nui = "true";
#else
  const char *has_nui = "false";
#endif
  const std::string esc_dir = json_escape(opts.data_dir);
  const uint64_t def_dead =
      (sum.default_vectors.present && sum.default_vectors.slot_count > sum.default_vectors.active_count)
          ? (sum.default_vectors.slot_count - sum.default_vectors.active_count)
          : 0ULL;
  const OverviewAlertCopy oalert = format_overview_health_alert(
      sum.default_vectors.active_count,
      sum.default_vectors.slot_count,
      def_dead,
      0ULL,
      false,
      0ULL,
      0ULL,
      true,
      sum.table_wal_bytes);
  char buf[2560];
  std::snprintf(
      buf, sizeof(buf),
      "{\"name\":\"nbase-studio\",\"version\":\"%s\",\"platform\":\"%s\",\"nui\":%s,"
      "\"port\":%u,\"dim\":%u,\"data_dir\":\"%s\",\"initialized\":%s,"
      "\"wal_bytes\":%llu,\"table_wal_bytes\":%llu,\"vector_collections\":%u,\"table_collections\":%u,"
      "\"default_vectors\":{\"present\":%s,\"dim\":%u,\"metric\":\"%s\","
      "\"active\":%llu,\"slots\":%llu,\"size_bytes\":%llu},"
      "\"overview_alert\":{\"tone\":\"%s\",\"title\":\"%s\",\"description\":\"%s\"},\"collections\":[",
      nbase_version(), platform_name(), has_nui,
      static_cast<unsigned int>(opts.port), static_cast<unsigned int>(opts.dim),
      esc_dir.c_str(), sum.initialized ? "true" : "false",
      static_cast<unsigned long long>(sum.wal_bytes),
      static_cast<unsigned long long>(sum.table_wal_bytes),
      static_cast<unsigned int>(sum.vector_collections),
      static_cast<unsigned int>(sum.table_collections),
      sum.default_vectors.present ? "true" : "false",
      static_cast<unsigned int>(sum.default_vectors.dim),
      sum.default_vectors.present ? metric_name(sum.default_vectors.metric) : "none",
      static_cast<unsigned long long>(sum.default_vectors.active_count),
      static_cast<unsigned long long>(sum.default_vectors.slot_count),
      static_cast<unsigned long long>(sum.default_vectors.size_bytes),
      json_escape(oalert.tone).c_str(),
      json_escape(oalert.title).c_str(),
      json_escape(oalert.description).c_str());
  std::string out(buf);
  for (size_t i = 0; i < sum.collections.size(); i++) {
    const CollectionItemSummary &c = sum.collections[i];
    if (i > 0) out += ',';
    char cbuf[512];
    std::snprintf(
        cbuf, sizeof(cbuf),
        "{\"name\":\"%s\",\"kind\":\"%s\",\"dim\":%u,\"metric\":\"%s\","
        "\"active\":%llu,\"size_bytes\":%llu,\"wal_bytes\":%llu}",
        json_escape(c.name).c_str(),
        c.is_table ? "table" : "vector",
        static_cast<unsigned int>(c.dim),
        c.is_table ? "none" : metric_name(c.metric),
        static_cast<unsigned long long>(c.active_count),
        static_cast<unsigned long long>(c.size_bytes),
        static_cast<unsigned long long>(c.wal_bytes));
    out += cbuf;
  }
  out += "]}";
  return out;
}

inline bool is_valid_collection_name(const char *name) {
  if (!name || name[0] == '\0' || std::strcmp(name, "default") == 0) return false;
  size_t len = 0U;
  for (const char *p = name; *p != '\0'; ++p) {
    char c = *p;
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
          (c >= '0' && c <= '9') || c == '_' || c == '-')) {
      return false;
    }
    if (++len > 64U) return false;
  }
  return true;
}

inline bool create_collection_dir(const std::string &data_dir, const char *name,
                                  uint32_t dim, nbase_metric_t metric,
                                  std::string &err) {
  err.clear();
  if (data_dir.empty()) {
    err = "Empty data directory.";
    return false;
  }
  if (!is_valid_collection_name(name)) {
    err = "Collection name must match [A-Za-z0-9_-]{1,64} (not 'default').";
    return false;
  }
  if (dim > 65536U) {
    err = "Dimension must be 0 (table) or 1..65536 (vector).";
    return false;
  }
#ifdef _WIN32
  const std::string cols_root = data_dir + "\\collections";
  const std::string cdir = cols_root + "\\" + name;
#else
  const std::string cols_root = data_dir + "/collections";
  const std::string cdir = cols_root + "/" + name;
#endif
  NbvHeaderInfo existing_nbv;
  RelTableHeaderInfo existing_rel;
  if (inspect_nbv_dir(cdir, existing_nbv) || inspect_rel_table_dir(cdir, existing_rel)) {
    err = std::string("Collection '") + name + "' already exists.";
    return false;
  }
#ifdef _WIN32
  bool created_cdir = false;
  (void)CreateDirectoryA(cols_root.c_str(), nullptr);
  if (CreateDirectoryA(cdir.c_str(), nullptr) != FALSE) {
    created_cdir = true;
  }
#else
  bool created_cdir = false;
  (void)mkdir(cols_root.c_str(), 0755);
  if (mkdir(cdir.c_str(), 0755) == 0) {
    created_cdir = true;
  }
#endif
  auto cleanup_empty = [&]() {
    if (!created_cdir) return;
#ifdef _WIN32
    (void)_rmdir(cdir.c_str());
#else
    (void)rmdir(cdir.c_str());
#endif
  };
  if (dim == 0U) {
    nbase_rel_table_t *tbl = nullptr;
    nbase_status_t st = nbase_rel_table_open(cdir.c_str(), &tbl);
    if (st != NBASE_OK || !tbl) {
      cleanup_empty();
      err = std::string("Failed to initialize dim=0 table collection: ") + nbase_strerror(st);
      return false;
    }
    nbase_rel_table_close(tbl);
    return true;
  }
  nbase_config_t cfg = nbase_config_default(dim);
  cfg.metric = metric;
  nbase_db_t *tmp = nullptr;
  nbase_status_t st = nbase_create(&cfg, &tmp);
  if (st != NBASE_OK || !tmp) {
    cleanup_empty();
    err = std::string("Failed to create vector collection: ") + nbase_strerror(st);
    return false;
  }
  st = nbase_save(tmp, cdir.c_str());
  nbase_close(tmp);
  if (st != NBASE_OK) {
    cleanup_empty();
    err = std::string("Failed to save vector collection: ") + nbase_strerror(st);
    return false;
  }
  return true;
}

inline bool maintain_table_collection_dir(
    const std::string &coll_dir,
    RelTableMaintenanceResult &out,
    std::string &err) {
  out = RelTableMaintenanceResult{};
  err.clear();
  RelTableHeaderInfo pre;
  if (!inspect_rel_table_dir(coll_dir, pre)) {
    err = "Selected directory is not an initialized dim=0 table collection.";
    return false;
  }
  nbase_rel_table_t *tbl = nullptr;
  nbase_status_t st = nbase_rel_table_open(coll_dir.c_str(), &tbl);
  if (st != NBASE_OK || !tbl) {
    err = std::string("Failed to open table collection: ") + nbase_strerror(st);
    return false;
  }
  const int64_t now_ms = nbase_rel_now_ms();
  out.swept = nbase_rel_table_sweep_expired(tbl, now_ms, 0U);
  st = nbase_rel_table_compact(tbl, now_ms);
  if (st != NBASE_OK) {
    nbase_rel_table_close(tbl);
    err = std::string("Table compact failed: ") + nbase_strerror(st);
    return false;
  }
  st = nbase_rel_table_checkpoint(tbl);
  if (st != NBASE_OK) {
    nbase_rel_table_close(tbl);
    err = std::string("Table checkpoint failed: ") + nbase_strerror(st);
    return false;
  }
  nbase_rel_table_stats_t tst;
  std::memset(&tst, 0, sizeof(tst));
  nbase_rel_table_stats(tbl, now_ms, &tst);
  out.active_rows = tst.active_rows;
  out.tombstones = tst.tombstones;
  nbase_rel_table_close(tbl);

  RelTableHeaderInfo post;
  if (inspect_rel_table_dir(coll_dir, post)) {
    out.snapshot_bytes = post.snapshot_bytes;
    out.wal_bytes = post.wal_bytes;
    out.size_bytes = post.size_bytes;
  }
  return true;
}

inline bool maintain_collection_ui(
    const std::string &data_dir,
    const std::string &cname,
    const std::string &active_collection,
    nbase_db_t *active_db,
    nbase_http_server_t *srv,
    std::string &out_msg) {
  out_msg.clear();
  if (cname.empty()) {
    out_msg = "Select a collection to maintain.";
    return false;
  }
  if (cname == active_collection && active_db != nullptr) {
    nbase_status_t cst = nbase_compact(active_db);
    nbase_status_t wst = nbase_wal_checkpoint(active_db);
    if (cst != NBASE_OK || wst != NBASE_OK) {
      out_msg = std::string("Vector maintenance failed: ") +
                nbase_strerror(cst != NBASE_OK ? cst : wst);
      return false;
    }
    out_msg = "Maintained active vector collection '" + cname + "' (compact + WAL checkpoint).";
    return true;
  }
#ifdef _WIN32
  const std::string target_dir = (cname == "default") ? data_dir : (data_dir + "\\collections\\" + cname);
#else
  const std::string target_dir = (cname == "default") ? data_dir : (data_dir + "/collections/" + cname);
#endif
  RelTableHeaderInfo rel;
  if (cname != "default" && inspect_rel_table_dir(target_dir, rel)) {
    if (srv != nullptr) {
      nbase_http_server_maintain(srv, 1ULL, 1U);
      (void)inspect_rel_table_dir(target_dir, rel);
    }
    if (srv == nullptr || rel.wal_bytes > 16ULL) {
      RelTableMaintenanceResult mres;
      std::string merr;
      if (!maintain_table_collection_dir(target_dir, mres, merr)) {
        out_msg = merr.empty() ? "Table maintenance failed." : merr;
        return false;
      }
      out_msg = "Table '" + cname + "': " +
                std::to_string(static_cast<unsigned long long>(mres.active_rows)) +
                " rows, swept " + std::to_string(static_cast<unsigned int>(mres.swept)) +
                ", tombstones " + std::to_string(static_cast<unsigned long long>(mres.tombstones)) +
                ", " + format_size_human(mres.size_bytes) + ".";
      return true;
    }
    out_msg = "Maintained table '" + cname + "' (" +
              std::to_string(static_cast<unsigned long long>(rel.active_rows)) + " rows, " +
              format_size_human(rel.size_bytes) + ").";
    return true;
  }
  NbvHeaderInfo nbv;
  if (inspect_nbv_dir(target_dir, nbv)) {
    out_msg = "Switch to vector collection '" + cname + "' first to compact/checkpoint.";
    return false;
  }
  out_msg = "Select an initialized collection to maintain.";
  return false;
}

inline bool preview_table_collection_dir(
    const std::string &dir,
    uint32_t max_rows,
    std::string &out_text,
    std::string &err_out) {
  out_text.clear();
  err_out.clear();
  RelTableHeaderInfo rel;
  if (!inspect_rel_table_dir(dir, rel)) {
    err_out = "Not a dim: 0 table collection.";
    return false;
  }
  nbase_rel_table_t *tbl = nullptr;
  nbase_status_t st = nbase_rel_table_open(dir.c_str(), &tbl);
  if (st != NBASE_OK || !tbl) {
    err_out = std::string("Failed to open table: ") + nbase_strerror(st);
    return false;
  }
  const int64_t now = nbase_rel_now_ms();
  nbase_rel_table_stats_t rstats;
  std::memset(&rstats, 0, sizeof(rstats));
  nbase_rel_table_stats(tbl, now, &rstats);

  const uint32_t limit = (max_rows == 0U) ? 20U : ((max_rows > 100U) ? 100U : max_rows);
  nbase_rel_row_t *rows = nullptr;
  uint32_t count = 0U;
  uint64_t total = 0ULL;
  st = nbase_rel_table_query(tbl, nullptr, nullptr, false, limit, 0U, now, &rows, &count, &total);
  if (st != NBASE_OK) {
    nbase_rel_table_close(tbl);
    err_out = std::string("Failed to query table rows: ") + nbase_strerror(st);
    return false;
  }

  out_text = "Kind: Table (dim: 0)\n";
  out_text += "Active rows: " + std::to_string(static_cast<unsigned long long>(rstats.active_rows)) +
              "  |  Slots: " + std::to_string(static_cast<unsigned long long>(rstats.total_slots)) +
              "  |  Tombstones: " + std::to_string(static_cast<unsigned long long>(rstats.tombstones)) + "\n";
  out_text += "Memory: " + format_size_human(rstats.memory_bytes) +
              "  |  Disk: " + format_size_human(rel.size_bytes) +
              " (WAL: " + format_size_human(rel.wal_bytes) + ")\n\n";

  if (count == 0U) {
    out_text += "(no active rows)\n";
  } else {
    out_text += "Showing " + std::to_string(count) + " of " +
                std::to_string(static_cast<unsigned long long>(total)) + " row(s):\n";
    for (uint32_t i = 0U; i < count; i++) {
      const nbase_rel_row_t &row = rows[i];
      out_text += "  [" + std::to_string(i + 1U) + "] pk=\"" + (row.pk ? row.pk : "") + "\"";
      if (row.expires_at_ms > 0LL) {
        int64_t rem_s = (row.expires_at_ms > now) ? ((row.expires_at_ms - now + 999LL) / 1000LL) : 0LL;
        out_text += " (ttl=" + std::to_string(static_cast<long long>(rem_s)) + "s)";
      }
      out_text += " {";
      for (uint32_t j = 0U; j < row.field_count; j++) {
        if (j > 0U) out_text += ", ";
        const nbase_meta_field_t &fld = row.fields[j];
        out_text += (fld.key ? fld.key : "");
        out_text += "=";
        switch (fld.value.type) {
          case NBASE_META_INT64:
            out_text += std::to_string(static_cast<long long>(fld.value.as.i64));
            break;
          case NBASE_META_DOUBLE: {
            char fbuf[64];
            std::snprintf(fbuf, sizeof(fbuf), "%.6g", fld.value.as.f64);
            out_text += fbuf;
            break;
          }
          case NBASE_META_BOOL:
            out_text += (fld.value.as.b ? "true" : "false");
            break;
          case NBASE_META_STRING:
            out_text += "\"";
            out_text += (fld.value.as.str ? fld.value.as.str : "");
            out_text += "\"";
            break;
          default:
            out_text += "?";
            break;
        }
      }
      out_text += "}\n";
    }
  }
  nbase_rel_rows_free(rows, count);
  nbase_rel_table_close(tbl);
  return true;
}

inline bool inspect_collection_ui(
    const std::string &data_dir,
    const std::string &cname,
    const std::string &active_collection,
    nbase_db_t *active_db,
    uint32_t max_rows,
    std::string &out_title,
    std::string &out_body,
    std::string &err_out) {
  out_title.clear();
  out_body.clear();
  err_out.clear();
  if (cname.empty()) {
    err_out = "Select a collection to inspect.";
    return false;
  }
#ifdef _WIN32
  const std::string target_dir = (cname == "default") ? data_dir : (data_dir + "\\collections\\" + cname);
#else
  const std::string target_dir = (cname == "default") ? data_dir : (data_dir + "/collections/" + cname);
#endif
  RelTableHeaderInfo rel;
  if (cname != "default" && inspect_rel_table_dir(target_dir, rel)) {
    out_title = "Table Collection: " + cname;
    return preview_table_collection_dir(target_dir, max_rows, out_body, err_out);
  }
  NbvHeaderInfo nbv;
  if (inspect_nbv_dir(target_dir, nbv)) {
    uint64_t wal_bytes = 0ULL;
#ifdef _WIN32
    (void)read_file_bytes(target_dir + "\\wal.nbw", &wal_bytes);
#else
    (void)read_file_bytes(target_dir + "/wal.nbw", &wal_bytes);
#endif
    out_title = "Vector Collection: " + cname;
    if (cname == active_collection && active_db != nullptr) {
      nbase_stats_t st;
      std::memset(&st, 0, sizeof(st));
      if (nbase_stats(active_db, &st) == NBASE_OK) {
        out_body = "Kind: Vector (ACTIVE)\n";
        out_body += "Dim: " + std::to_string(st.dim) +
                    "  |  Metric: " + metric_name(static_cast<uint32_t>(st.metric)) + "\n";
        out_body += "Active vectors: " + std::to_string(static_cast<unsigned long long>(st.active_vectors)) +
                    "  |  Slots: " + std::to_string(static_cast<unsigned long long>(st.total_slots)) +
                    "  |  HNSW nodes: " + std::to_string(static_cast<unsigned long long>(st.hnsw_active_nodes)) + "\n";
        out_body += "Tombstones: " + std::to_string(static_cast<unsigned long long>(st.tombstones)) +
                    "  |  Text docs: " + std::to_string(static_cast<unsigned long long>(st.text_docs)) + "\n";
        out_body += "Memory: " + format_size_human(st.memory_bytes) +
                    "  |  Disk: " + format_size_human(nbv.size_bytes) +
                    " (WAL: " + format_size_human(wal_bytes) + ")\n";
        return true;
      }
    }
    out_body = "Kind: Vector (on-disk)\n";
    out_body += "Dim: " + std::to_string(nbv.dim) +
                "  |  Metric: " + metric_name(nbv.metric) + "\n";
    out_body += "Active vectors (snapshot): " + std::to_string(static_cast<unsigned long long>(nbv.active_count)) +
                "  |  Slots: " + std::to_string(static_cast<unsigned long long>(nbv.slot_count)) + "\n";
    out_body += "Disk: " + format_size_human(nbv.size_bytes) +
                " (WAL: " + format_size_human(wal_bytes) + ")\n";
    return true;
  }
  err_out = "Selected collection has no initialized table or vector snapshot.";
  return false;
}

inline bool remove_dir_recursive(const std::string &dir) {
  if (dir.empty()) return false;
#ifdef _WIN32
  DWORD attr = GetFileAttributesA(dir.c_str());
  if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
    return false;
  }
  WIN32_FIND_DATAA fd;
  HANDLE h = FindFirstFileA((dir + "\\*").c_str(), &fd);
  if (h != INVALID_HANDLE_VALUE) {
    do {
      if (std::strcmp(fd.cFileName, ".") == 0 || std::strcmp(fd.cFileName, "..") == 0) continue;
      std::string child = dir + "\\" + fd.cFileName;
      if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
        (void)remove_dir_recursive(child);
      } else {
        (void)DeleteFileA(child.c_str());
      }
    } while (FindNextFileA(h, &fd));
    FindClose(h);
  }
  return RemoveDirectoryA(dir.c_str()) != FALSE;
#else
  struct stat st;
  if (lstat(dir.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) {
    return false;
  }
  DIR *d = opendir(dir.c_str());
  if (!d) return false;
  struct dirent *ent;
  while ((ent = readdir(d)) != nullptr) {
    if (std::strcmp(ent->d_name, ".") == 0 || std::strcmp(ent->d_name, "..") == 0) continue;
    std::string child = dir + "/" + ent->d_name;
    struct stat cst;
    if (lstat(child.c_str(), &cst) == 0 && S_ISDIR(cst.st_mode)) {
      (void)remove_dir_recursive(child);
    } else {
      (void)unlink(child.c_str());
    }
  }
  closedir(d);
  return rmdir(dir.c_str()) == 0;
#endif
}

inline bool delete_collection_ui(
    const std::string &data_dir,
    const std::string &cname,
    const std::string &active_collection,
    nbase_http_server_t *srv,
    std::string &out_msg) {
  out_msg.clear();
  if (cname.empty() || cname == "default") {
    out_msg = "Select a non-default collection to delete.";
    return false;
  }
  if (!is_valid_collection_name(cname.c_str())) {
    out_msg = "Invalid collection name.";
    return false;
  }
  if (cname == active_collection) {
    out_msg = "Cannot delete the active collection. Switch to 'default' first.";
    return false;
  }
  if (srv != nullptr) {
    int rc = nbase_http_server_delete_collection(srv, cname.c_str());
    if (rc < 0) {
      out_msg = "Invalid or protected collection name.";
      return false;
    }
    if (rc == 1) {
      out_msg = "Deleted collection '" + cname + "'.";
      return true;
    }
  }
#ifdef _WIN32
  const std::string target_dir = data_dir + "\\collections\\" + cname;
#else
  const std::string target_dir = data_dir + "/collections/" + cname;
#endif
  if (!remove_dir_recursive(target_dir)) {
    out_msg = "Failed to remove collection directory '" + cname + "'.";
    return false;
  }
  out_msg = "Deleted collection '" + cname + "'.";
  return true;
}

inline void append_ndjson_meta_value(std::string &out, const nbase_meta_value_t &val) {
  switch (val.type) {
    case NBASE_META_INT64:
      out += std::to_string(static_cast<long long>(val.as.i64));
      break;
    case NBASE_META_DOUBLE:
      if (std::isfinite(val.as.f64)) {
        char fbuf[64];
        std::snprintf(fbuf, sizeof(fbuf), "%.17g", val.as.f64);
        out += fbuf;
      } else {
        out += "0";
      }
      break;
    case NBASE_META_BOOL:
      out += (val.as.b ? "true" : "false");
      break;
    case NBASE_META_STRING:
      out += "\"";
      out += json_escape(val.as.str ? val.as.str : "");
      out += "\"";
      break;
    default:
      out += "null";
      break;
  }
}

struct NdjsonMetaCtx {
  std::string *out;
  bool first;
};

inline bool ndjson_meta_iter_cb(const char *key, const nbase_meta_value_t *val, void *user_ctx) {
  auto *ctx = static_cast<NdjsonMetaCtx *>(user_ctx);
  if (!ctx || !ctx->out || !key || !val) return true;
  if (!ctx->first) *ctx->out += ',';
  ctx->first = false;
  *ctx->out += "\"";
  *ctx->out += json_escape(key);
  *ctx->out += "\":";
  append_ndjson_meta_value(*ctx->out, *val);
  return true;
}

inline bool export_collection_ndjson_ui(
    const std::string &data_dir,
    const std::string &cname,
    const std::string &active_collection,
    nbase_db_t *active_db,
    const std::string &out_path,
    uint64_t &out_records,
    std::string &out_msg) {
  out_records = 0ULL;
  out_msg.clear();
  if (cname.empty() || !is_valid_collection_name(cname.c_str())) {
    out_msg = "Invalid collection name.";
    return false;
  }
  if (out_path.empty()) {
    out_msg = "Output NDJSON file path is required.";
    return false;
  }
#ifdef _WIN32
  DWORD oattr = GetFileAttributesA(out_path.c_str());
  if (oattr != INVALID_FILE_ATTRIBUTES && (oattr & FILE_ATTRIBUTE_DIRECTORY) != 0) {
#else
  struct stat ost;
  if (stat(out_path.c_str(), &ost) == 0 && S_ISDIR(ost.st_mode)) {
#endif
    out_msg = "Output path cannot be a directory.";
    return false;
  }
#ifdef _WIN32
  const std::string target_dir = (cname == "default") ? data_dir : (data_dir + "\\collections\\" + cname);
#else
  const std::string target_dir = (cname == "default") ? data_dir : (data_dir + "/collections/" + cname);
#endif

  RelTableHeaderInfo rel;
  if (cname != "default" && inspect_rel_table_dir(target_dir, rel)) {
    nbase_rel_table_t *tbl = nullptr;
    nbase_status_t st = nbase_rel_table_open(target_dir.c_str(), &tbl);
    if (st != NBASE_OK || !tbl) {
      out_msg = std::string("Failed to open table: ") + nbase_strerror(st);
      return false;
    }
    FILE *fp = std::fopen(out_path.c_str(), "wb");
    if (!fp) {
      nbase_rel_table_close(tbl);
      out_msg = "Failed to open NDJSON output file for writing.";
      return false;
    }
    const int64_t now = nbase_rel_now_ms();
    uint32_t offset = 0U;
    bool io_ok = true;
    std::string line;
    for (;;) {
      nbase_rel_row_t *rows = nullptr;
      uint32_t count = 0U;
      uint64_t total = 0ULL;
      st = nbase_rel_table_query(tbl, nullptr, nullptr, false, 500U, offset, now, &rows, &count, &total);
      if (st != NBASE_OK) {
        io_ok = false;
        out_msg = std::string("Failed to query table rows: ") + nbase_strerror(st);
        break;
      }
      if (count == 0U) {
        nbase_rel_rows_free(rows, count);
        break;
      }
      for (uint32_t i = 0U; i < count; i++) {
        const nbase_rel_row_t &row = rows[i];
        line = "{\"pk\":\"";
        line += json_escape(row.pk ? row.pk : "");
        line += "\",\"expires_at_ms\":";
        line += std::to_string(static_cast<long long>(row.expires_at_ms));
        line += ",\"fields\":{";
        for (uint32_t j = 0U; j < row.field_count; j++) {
          if (j > 0U) line += ',';
          line += "\"";
          line += json_escape(row.fields[j].key ? row.fields[j].key : "");
          line += "\":";
          append_ndjson_meta_value(line, row.fields[j].value);
        }
        line += "}}\n";
        if (std::fwrite(line.data(), 1U, line.size(), fp) != line.size()) {
          io_ok = false;
          out_msg = "Failed writing NDJSON output file.";
          break;
        }
        out_records++;
      }
      nbase_rel_rows_free(rows, count);
      if (!io_ok) break;
      offset += count;
      if (out_records >= total) break;
    }
    if (std::ferror(fp)) io_ok = false;
    if (std::fclose(fp) != 0) io_ok = false;
    nbase_rel_table_close(tbl);
    if (!io_ok) {
      std::remove(out_path.c_str());
      out_records = 0ULL;
      if (out_msg.empty()) out_msg = "Failed writing NDJSON output file.";
      return false;
    }
    out_msg = "Exported " + std::to_string(static_cast<unsigned long long>(out_records)) +
              " table row(s) from '" + cname + "' to " + out_path + ".";
    return true;
  }

  NbvHeaderInfo nbv;
  if (!inspect_nbv_dir(target_dir, nbv)) {
    out_msg = "Selected collection has no initialized table or vector snapshot.";
    return false;
  }

  nbase_db_t *db = nullptr;
  nbase_db_t *opened_db = nullptr;
  if (cname == active_collection && active_db != nullptr) {
    db = active_db;
  } else {
    bool dummy_rebuild = false;
    nbase_status_t ost_db = nbase_open_wal_fast(target_dir.c_str(), &opened_db, &dummy_rebuild);
    if (ost_db != NBASE_OK || !opened_db) {
      out_msg = std::string("Failed to open collection: ") + nbase_strerror(ost_db);
      return false;
    }
    db = opened_db;
  }

  nbase_stats_t st;
  std::memset(&st, 0, sizeof(st));
  if (nbase_stats(db, &st) != NBASE_OK) {
    if (opened_db) nbase_close(opened_db);
    out_msg = "Failed to inspect vector collection stats.";
    return false;
  }

  FILE *fp = std::fopen(out_path.c_str(), "wb");
  if (!fp) {
    if (opened_db) nbase_close(opened_db);
    out_msg = "Failed to open NDJSON output file for writing.";
    return false;
  }

  std::vector<float> vec((st.dim > 0U && st.dim <= 65536U) ? st.dim : 1U, 0.0f);
  std::vector<char> tbuf(65536U, '\0');
  std::string line;
  uint64_t ids[256] = {0};
  uint64_t offset = 0ULL;
  bool io_ok = true;
  for (;;) {
    uint32_t count = 0U;
    uint64_t total = 0ULL;
    if (nbase_list_ids(db, offset, 256U, ids, &count, &total) != NBASE_OK) {
      io_ok = false;
      out_msg = "Failed to enumerate vector IDs.";
      break;
    }
    if (count == 0U) break;
    for (uint32_t i = 0U; i < count; i++) {
      uint64_t vid = ids[i];
      line = "{\"id\":";
      line += std::to_string(static_cast<unsigned long long>(vid));
      line += ",\"vector\":[";
      if (st.dim > 0U && st.dim <= 65536U && nbase_get(db, vid, vec.data(), st.dim) == NBASE_OK) {
        for (uint32_t d = 0U; d < st.dim; d++) {
          if (d > 0U) line += ',';
          if (std::isfinite(vec[d])) {
            char fbuf[32];
            std::snprintf(fbuf, sizeof(fbuf), "%.9g", vec[d]);
            line += fbuf;
          } else {
            line += "0";
          }
        }
      }
      line += "]";
      size_t tlen = 0U;
      if (nbase_get_text(db, vid, tbuf.data(), tbuf.size() - 1U, &tlen) == NBASE_OK && tlen > 0U) {
        size_t use = (tlen < tbuf.size() - 1U) ? tlen : (tbuf.size() - 1U);
        tbuf[use] = '\0';
        line += ",\"text\":\"";
        line += json_escape(tbuf.data());
        line += "\"";
      }
      line += ",\"metadata\":{";
      NdjsonMetaCtx mctx{&line, true};
      (void)nbase_foreach_meta(db, vid, ndjson_meta_iter_cb, &mctx);
      line += "}}\n";
      if (std::fwrite(line.data(), 1U, line.size(), fp) != line.size()) {
        io_ok = false;
        out_msg = "Failed writing NDJSON output file.";
        break;
      }
      out_records++;
    }
    if (!io_ok) break;
    offset += count;
    if (offset >= total) break;
  }
  if (std::ferror(fp)) io_ok = false;
  if (std::fclose(fp) != 0) io_ok = false;
  if (opened_db) nbase_close(opened_db);
  if (!io_ok) {
    std::remove(out_path.c_str());
    out_records = 0ULL;
    if (out_msg.empty()) out_msg = "Failed writing NDJSON output file.";
    return false;
  }
  out_msg = "Exported " + std::to_string(static_cast<unsigned long long>(out_records)) +
            " vector record(s) from '" + cname + "' to " + out_path + ".";
  return true;
}

inline bool run_studio_search(
    const nbase_db_t *db,
    int mode,
    const char *query,
    const float *query_vec,
    uint32_t query_dim,
    uint32_t k,
    bool rerank_mmr,
    float mmr_lambda,
    std::vector<nbase_scored_id_t> &out_results,
    std::string &out_err) {
  out_results.clear();
  out_err.clear();
  if (!db) {
    out_err = "Database handle is not initialized.";
    return false;
  }
  if (mode < 0 || mode > 2) {
    out_err = "Unsupported search mode.";
    return false;
  }
  if (rerank_mmr && (!std::isfinite(mmr_lambda) || mmr_lambda < 0.0f || mmr_lambda > 1.0f)) {
    out_err = "MMR lambda must be between 0.0 and 1.0.";
    return false;
  }
  if ((mode == 1 || mode == 2) && (!query_vec || query_dim == 0U)) {
    out_err = "Query embedding vector is required for Vector/Hybrid search.";
    return false;
  }

  uint32_t eff_k = (k == 0U || k > 100U) ? 10U : k;
  uint32_t fetch_k = eff_k;
  if (rerank_mmr) {
    fetch_k = eff_k * 3U;
    if (fetch_k < 20U) fetch_k = 20U;
    if (fetch_k > 100U) fetch_k = 100U;
  }

  const char *qtxt = query ? query : "";
  nbase_scored_id_t raw[100];
  std::memset(raw, 0, sizeof(raw));
  uint32_t count = 0U;
  nbase_status_t st = NBASE_OK;

  if (mode == 2) {
    st = nbase_search_hybrid(db, query_vec, query_dim, qtxt, fetch_k, 0.5f, 60.0f, nullptr, raw, &count);
  } else if (mode == 1) {
    nbase_result_t vres[100];
    std::memset(vres, 0, sizeof(vres));
    st = nbase_search(db, query_vec, query_dim, fetch_k, nullptr, vres, &count);
    for (uint32_t i = 0U; i < count; i++) {
      raw[i].id = vres[i].id;
      raw[i].score = vres[i].distance;
    }
  } else {
    st = nbase_search_text(db, qtxt, fetch_k, nullptr, raw, &count);
  }

  if (st != NBASE_OK) {
    out_err = nbase_strerror(st);
    return false;
  }
  if (count == 0U) {
    return true;
  }

  if (rerank_mmr && count > 1U) {
    std::vector<nbase_result_t> cands(count);
    for (uint32_t i = 0U; i < count; i++) {
      cands[i].id = raw[i].id;
      /* Vector mode returns smaller-is-better distance; BM25/Hybrid return larger-is-better score. */
      cands[i].distance = (mode == 1) ? raw[i].score : -raw[i].score;
    }
    std::vector<nbase_result_t> reranked(eff_k);
    uint32_t out_n = 0U;
    st = nbase_rerank_mmr(db, cands.data(), count, eff_k, mmr_lambda, reranked.data(), &out_n);
    if (st != NBASE_OK) {
      out_err = nbase_strerror(st);
      return false;
    }
    out_results.resize(out_n);
    for (uint32_t i = 0U; i < out_n; i++) {
      out_results[i].id = reranked[i].id;
      out_results[i].score = (mode == 1) ? reranked[i].distance : -reranked[i].distance;
    }
    return true;
  }

  uint32_t keep = (count < eff_k) ? count : eff_k;
  out_results.assign(raw, raw + keep);
  return true;
}

inline void compute_overview_rates(const nbase_stats_t &st, double &out_cache_pct, double &out_slot_pct) {
  const uint64_t lookups = st.cache_hits + st.cache_misses;
  out_cache_pct = (lookups > 0ULL)
                      ? (static_cast<double>(st.cache_hits) * 100.0) / static_cast<double>(lookups)
                      : 0.0;
  if (out_cache_pct > 100.0) out_cache_pct = 100.0;
  out_slot_pct = (st.total_slots > 0ULL)
                     ? (static_cast<double>(st.active_vectors) * 100.0) / static_cast<double>(st.total_slots)
                     : 0.0;
  if (out_slot_pct > 100.0) out_slot_pct = 100.0;
}

struct OverviewKvStrings {
  std::string hnsw_nodes;
  std::string hnsw_deleted;
  std::string cache_capacity;
};

inline OverviewKvStrings format_overview_kv(const nbase_stats_t &st) {
  OverviewKvStrings kv;
  kv.hnsw_nodes = std::to_string(static_cast<unsigned long long>(st.hnsw_active_nodes));
  kv.hnsw_deleted = std::to_string(static_cast<unsigned long long>(st.hnsw_deleted_nodes));
  kv.cache_capacity = std::to_string(static_cast<unsigned int>(st.cache_capacity));
  return kv;
}

inline const char *status_tone_from_code(nbase_status_t st) {
  return (st == NBASE_OK) ? "ok" : "err";
}

inline const char *action_tone(bool ok) {
  return ok ? "ok" : "err";
}

struct EmptyStateCopy {
  const char *title;
  const char *description;
};

inline EmptyStateCopy search_empty_state_copy(bool has_query) {
  if (has_query) {
    return {"No Matching Documents",
            "Try different keywords, increase Top K, or switch search mode."};
  }
  return {"Ready to Search",
          "Run a BM25 full-text, Vector, or Hybrid query above to inspect matching records."};
}

inline EmptyStateCopy vectors_empty_state_copy(bool lookup_missing) {
  if (lookup_missing) {
    return {"Vector Not Found",
            "No vector matches that uint64 ID in the active collection."};
  }
  return {"No Vectors Stored",
          "Insert embeddings via the HTTP API, CLI, or MCP server, then click Refresh."};
}

inline const char *const *search_mode_options(size_t *out_count) {
  static const char *const kModes[3] = {"BM25 Text", "Vector (Embed)", "Hybrid (RRF)"};
  if (out_count) *out_count = 3U;
  return kModes;
}

inline const char *const *search_rerank_options(size_t *out_count) {
  static const char *const kReranks[2] = {"Standard", "Diversity (MMR)"};
  if (out_count) *out_count = 2U;
  return kReranks;
}

inline const char *const *collection_metric_options(size_t *out_count) {
  static const char *const kMetrics[7] = {
      "cosine", "euclidean", "inner_product", "squared_euclidean",
      "manhattan", "chebyshev", "hamming"};
  if (out_count) *out_count = 7U;
  return kMetrics;
}

inline const char *option_label_at(
    const char *const *options,
    size_t count,
    int index,
    const char *fallback = "") {
  if (!options || index < 0 || static_cast<size_t>(index) >= count || !options[index]) {
    return fallback ? fallback : "";
  }
  return options[index];
}

struct StudioTabMeta {
  const char *name;
  const char *label;
  const char *title;
  const char *subtitle;
};

inline size_t studio_tab_count() {
  return 5U;
}

inline const char *const *studio_tab_labels(size_t *out_count = nullptr) {
  static const char *const kLabels[5] = {
      "Overview", "Collections", "Vectors", "Search", "Configuration"};
  if (out_count) *out_count = 5U;
  return kLabels;
}

inline StudioTabMeta studio_tab_meta(int index) {
  static const StudioTabMeta kMeta[5] = {
      {"overview", "Overview", "Engine Overview & Administration",
       "Live stats, WAL persistence, HNSW rebuild, and SHA-256 verified GitHub Release updates."},
      {"collections", "Collections", "Multi-Collection Management",
       "Inspect existing collections or create a new directory under your local data path."},
      {"vectors", "Vectors", "Vector Records Browser",
       "Paginate IDs, inspect vector values, UTF-8 text, and metadata, or delete records."},
      {"search", "Search", "BM25 Full-Text Search",
       "Run instant BM25 full-text queries directly against the embedded nbase engine."},
      {"config", "Configuration", "Configuration & Token",
       "Manage Bearer API token, local HTTP endpoint, and storage directory."}};
  if (index < 0 || index >= 5) return kMeta[0];
  return kMeta[index];
}

inline std::string sanitize_double_quoted_shell_arg(const std::string &in) {
  std::string out;
  out.reserve(in.size());
  for (unsigned char ch : in) {
    if (ch < 0x20U || ch == 0x7FU) continue;
    if (ch == '"' || ch == '\\' || ch == '$' || ch == '`') {
      out.push_back('\\');
    }
    out.push_back(static_cast<char>(ch));
  }
  return out;
}

inline std::string build_curl_quickstart(const std::string &url, const std::string &token) {
  const std::string eff_url = url.empty() ? std::string("http://127.0.0.1:1307") : url;
  const std::string safe_url = sanitize_double_quoted_shell_arg(eff_url);
  if (!token.empty()) {
    const std::string safe_tok = sanitize_double_quoted_shell_arg(token);
    if (!safe_tok.empty()) {
      return "curl -sS -H \"Authorization: Bearer " + safe_tok + "\" \"" + safe_url + "/stats\"";
    }
  }
  return "curl -sS \"" + safe_url + "/health\"";
}

inline int dump_status(const StudioCliOptions &opts) {
  const std::string json = build_status_json(opts);
  std::printf("%s\n", json.c_str());
  return 0;
}

enum class StudioButtonVariant {
  SECONDARY = 0,
  PRIMARY = 1,
  DANGER = 2
};

inline StudioButtonVariant classify_studio_button_variant(bool is_primary, bool is_danger) {
  if (is_danger) return StudioButtonVariant::DANGER;
  if (is_primary) return StudioButtonVariant::PRIMARY;
  return StudioButtonVariant::SECONDARY;
}

inline const char *studio_button_variant_name(StudioButtonVariant variant) {
  switch (variant) {
    case StudioButtonVariant::PRIMARY: return "primary";
    case StudioButtonVariant::DANGER: return "danger";
    case StudioButtonVariant::SECONDARY:
    default: return "secondary";
  }
}

inline const char *const *collections_table_columns(size_t *out_count) {
  static const char *const kCols[5] = {
      "COLLECTION", "TYPE / DIM", "RECORDS", "STORAGE", "STATE"};
  if (out_count) *out_count = 5U;
  return kCols;
}

struct CollectionTableCells {
  std::string name;
  std::string type_dim;
  std::string records;
  std::string storage;
  std::string state;
  bool active = false;
};

inline CollectionTableCells format_collection_table_cells(
    const std::string &name,
    bool is_table,
    uint32_t dim,
    const char *metric_name,
    uint64_t records,
    uint64_t storage_bytes,
    bool has_wal,
    bool is_active) {
  CollectionTableCells c;
  c.name = name.empty() ? std::string("default") : name;
  if (is_table) {
    c.type_dim = "table (dim: 0)";
    c.records = std::to_string(records) + " rows";
  } else if (dim == 0U && (!metric_name || metric_name[0] == '\0')) {
    c.type_dim = "on-disk";
    c.records = "-";
  } else {
    c.type_dim = std::to_string(dim) + "d " + (metric_name ? metric_name : "");
    c.records = std::to_string(records) + " vecs";
  }
  c.storage = (storage_bytes > 0ULL) ? format_size_human(storage_bytes) : std::string("-");
  if (is_table && has_wal) c.storage += " [+WAL]";
  c.active = is_active;
  c.state = is_active ? "ACTIVE" : "ON-DISK";
  return c;
}

struct StudioSectionCopy {
  const char *collections_create_divider;
  const char *mcp_setup_divider;
  const char *vectors_toolbar;
  const char *search_toolbar;
};

inline StudioSectionCopy studio_section_copy() {
  return {"CREATE COLLECTION OR TABLE",
          "AGENT MEMORY & MCP INTEGRATION",
          "VECTOR RECORDS NAVIGATION",
          "SEARCH MODE & RERANKING"};
}

struct SearchResultItemCopy {
  std::string title;
  std::string subtitle;
  std::string badge;
};

inline SearchResultItemCopy format_search_result_list_item(
    uint64_t id,
    float score,
    const char *text,
    const char *meta) {
  SearchResultItemCopy out;
  out.title = "#" + std::to_string(static_cast<unsigned long long>(id));
  if (text && text[0] != '\0') {
    out.title += "  \xE2\x80\x94  ";
    out.title += text;
  }
  out.subtitle = (meta && meta[0] != '\0')
                     ? std::string(meta)
                     : std::string("(no metadata) \xE2\x80\x94 double-click to inspect");
  char sbuf[48];
  std::snprintf(sbuf, sizeof(sbuf), "score: %.5f", static_cast<double>(score));
  out.badge = sbuf;
  return out;
}

struct StudioPageCopy {
  uint64_t page = 1ULL;
  uint64_t total_pages = 1ULL;
  bool can_prev = false;
  bool can_next = false;
  std::string info;
};

inline StudioPageCopy format_studio_pagination(
    uint64_t offset,
    uint64_t count,
    uint64_t total,
    uint64_t page_size) {
  StudioPageCopy p;
  const uint64_t ps = (page_size > 0ULL) ? page_size : 1ULL;
  p.total_pages = (total == 0ULL) ? 1ULL : ((total + ps - 1ULL) / ps);
  p.page = (offset / ps) + 1ULL;
  if (p.page > p.total_pages) p.page = p.total_pages;
  p.can_prev = (offset > 0ULL);
  p.can_next = (offset + ps < total);
  if (total == 0ULL || count == 0ULL) {
    p.info = "Page 1 of 1  (0 vectors)";
  } else {
    const uint64_t first = offset + 1ULL;
    const uint64_t last = offset + count;
    p.info = "Page " + std::to_string(static_cast<unsigned long long>(p.page)) +
             " of " + std::to_string(static_cast<unsigned long long>(p.total_pages)) +
             "  (" + std::to_string(static_cast<unsigned long long>(first)) +
             "-" + std::to_string(static_cast<unsigned long long>(last)) +
             " of " + std::to_string(static_cast<unsigned long long>(total)) + ")";
  }
  return p;
}

struct StudioConfirmCopy {
  std::string title;
  std::string message;
  const char *confirm_label = "Delete";
};

inline StudioConfirmCopy confirm_delete_collection_copy(const std::string &name) {
  const std::string safe = name.empty() ? std::string("collection") : name;
  return {
      "Delete Collection",
      "Delete collection '" + safe + "' and all its files permanently?",
      "Delete"};
}

inline StudioConfirmCopy confirm_delete_vector_copy(uint64_t id) {
  return {
      "Delete Vector",
      "Delete vector #" + std::to_string(static_cast<unsigned long long>(id)) + " permanently?",
      "Delete"};
}

struct VectorListItemCopy {
  std::string title;
  std::string subtitle;
  std::string badge;
};

inline VectorListItemCopy format_vector_list_item(
    uint64_t id,
    uint32_t dim,
    const float *vec,
    const char *text,
    const char *meta) {
  VectorListItemCopy out;
  out.title = "#" + std::to_string(static_cast<unsigned long long>(id));
  if (text && text[0] != '\0') {
    std::string clean(text);
    for (char &c : clean) {
      if (c == '\r' || c == '\n' || c == '\t') c = ' ';
    }
    if (clean.size() > 120U) clean.resize(120U);
    out.title += "  \xE2\x80\x94  ";
    out.title += clean;
  }
  out.subtitle = (meta && meta[0] != '\0')
                     ? std::string(meta)
                     : std::string("(no metadata) \xE2\x80\x94 double-click to inspect");
  if (dim > 0U && vec) {
    out.badge = "[";
    const uint32_t show = (dim < 4U) ? dim : 4U;
    for (uint32_t i = 0U; i < show; i++) {
      char fbuf[24];
      std::snprintf(fbuf, sizeof(fbuf), "%s%.3f", i == 0U ? "" : ", ", static_cast<double>(vec[i]));
      out.badge += fbuf;
    }
    if (dim > show) out.badge += ", \xE2\x80\xA6";
    out.badge += "]";
  }
  return out;
}

struct StudioSearchInputCopy {
  const char *placeholder;
  const char *button_label;
};

inline StudioSearchInputCopy search_tab_input_copy() {
  return {"Enter BM25, semantic, or hybrid query...", "Run Search"};
}

inline StudioSearchInputCopy vectors_lookup_input_copy() {
  return {"Lookup by ID (uint64)...", "Find"};
}

inline std::string format_search_results_status(uint32_t count, int mode, bool rerank_mmr) {
  const char *mode_name = (mode == 2) ? "Hybrid" : ((mode == 1) ? "Vector" : "BM25");
  if (count == 0U) {
    return std::string("No matching documents found (") + mode_name +
           (rerank_mmr ? " MMR" : "") + ").";
  }
  return std::string(mode_name) + " search" + (rerank_mmr ? " (MMR diversity)" : "") +
         " returned " + std::to_string(static_cast<unsigned int>(count)) +
         " result(s). Double-click a card to inspect.";
}

inline const char *search_result_tone(uint32_t count) {
  return (count > 0U) ? "ok" : "warn";
}

enum class CollectionFilterMode {
  ALL = 0,
  VECTOR = 1,
  TABLE = 2,
};

struct CollectionFilterCounts {
  size_t all = 0U;
  size_t vector = 0U;
  size_t table = 0U;
};

inline int collection_filter_index(CollectionFilterMode mode) {
  if (mode == CollectionFilterMode::VECTOR) return 1;
  if (mode == CollectionFilterMode::TABLE) return 2;
  return 0;
}

inline CollectionFilterMode parse_collection_filter_index(int index) {
  if (index == 1) return CollectionFilterMode::VECTOR;
  if (index == 2) return CollectionFilterMode::TABLE;
  return CollectionFilterMode::ALL;
}

inline const char *collection_filter_chip_label(int index) {
  if (index == 1) return "Vector";
  if (index == 2) return "Table";
  return "All";
}

inline const char *const *collection_filter_segmented_labels(size_t *out_count = nullptr) {
  static const char *const kLabels[3] = {
      collection_filter_chip_label(0),
      collection_filter_chip_label(1),
      collection_filter_chip_label(2)};
  if (out_count) *out_count = 3U;
  return kLabels;
}

inline bool collection_matches_filter(bool is_table, CollectionFilterMode mode) {
  if (mode == CollectionFilterMode::VECTOR) return !is_table;
  if (mode == CollectionFilterMode::TABLE) return is_table;
  return true;
}

inline void tally_collection_filter_counts(bool is_table, CollectionFilterCounts *out_counts) {
  if (!out_counts) return;
  out_counts->all++;
  if (is_table) {
    out_counts->table++;
  } else {
    out_counts->vector++;
  }
}

inline std::string format_collection_filter_status(
    size_t visible,
    size_t total,
    CollectionFilterMode mode) {
  return std::string("Showing ") + std::to_string(visible) + " / " + std::to_string(total) +
         " collections (" + collection_filter_chip_label(collection_filter_index(mode)) + ").";
}

inline std::string format_search_mmr_toggle_status(bool enabled) {
  return enabled
             ? std::string("MMR diversity rerank ON (lambda 0.50).")
             : std::string("MMR diversity rerank OFF (standard relevance ranking).");
}

struct CurlAccordionCopy {
  const char *title = "cURL Quickstart";
  const char *gtk_title = "cURL Quickstart (HTTP /api/health)";
  const char *summary = "Open";
};

inline CurlAccordionCopy format_curl_accordion_copy(bool expanded, bool has_token) {
  CurlAccordionCopy out;
  out.title = "cURL Quickstart";
  out.gtk_title = "cURL Quickstart (HTTP /api/health)";
  if (has_token) {
    out.summary = expanded ? "Bearer | Open" : "Bearer | Closed";
  } else {
    out.summary = expanded ? "Open Access | Open" : "Open Access | Closed";
  }
  return out;
}

struct StudioBreadcrumbCopy {
  const char *root_label = "nbase Studio";
  const char *section_label = "Overview";
  const char *page_label = "Engine Overview & Administration";
};

inline StudioBreadcrumbCopy format_studio_breadcrumbs(int active_tab) {
  StudioBreadcrumbCopy out;
  out.root_label = "nbase Studio";
  const auto meta = studio_tab_meta(active_tab);
  out.section_label = meta.label;
  out.page_label = meta.title;
  return out;
}

struct StudioUpdateStepper {
  const char *labels[3] = {"Check", "Verify SHA-256", "Install"};
  int states[3] = {0, 0, 0};  // 0=pending, 1=active, 2=done
};

inline StudioUpdateStepper format_update_stepper(const char *stage) {
  StudioUpdateStepper out;
  if (!stage || std::strcmp(stage, "not_checked") == 0) {
    out.states[0] = 0;
    out.states[1] = 0;
    out.states[2] = 0;
  } else if (std::strcmp(stage, "checking") == 0) {
    out.states[0] = 1;
    out.states[1] = 0;
    out.states[2] = 0;
  } else if (std::strcmp(stage, "update_available") == 0) {
    out.states[0] = 2;
    out.states[1] = 1;
    out.states[2] = 0;
  } else if (std::strcmp(stage, "up_to_date") == 0) {
    out.states[0] = 2;
    out.states[1] = 2;
    out.states[2] = 2;
  } else if (std::strcmp(stage, "error") == 0) {
    out.states[0] = 1;
    out.states[1] = 0;
    out.states[2] = 0;
  }
  return out;
}

struct StudioSpinnerState {
  bool active = false;
  int size_px = 16;
  const char *label = "";
};

inline StudioSpinnerState format_activity_spinner(
    bool overview_loaded,
    bool upd_busy,
    const char *upd_stage) {
  StudioSpinnerState out;
  if (upd_busy) {
    out.active = true;
    out.size_px = 14;
    if (upd_stage && std::strcmp(upd_stage, "update_available") == 0) {
      out.label = "Downloading & verifying SHA-256...";
    } else {
      out.label = "Checking GitHub Releases...";
    }
    return out;
  }
  if (!overview_loaded) {
    out.active = true;
    out.size_px = 16;
    out.label = "Loading engine telemetry...";
    return out;
  }
  return out;
}

enum class StudioShortcutAction {
  NONE = 0,
  TAB_OVERVIEW,
  TAB_COLLECTIONS,
  TAB_VECTORS,
  TAB_SEARCH,
  TAB_CONFIG,
  REFRESH,
  TOGGLE_THEME,
  FOCUS_SEARCH
};

struct StudioShortcutHint {
  const char *keys[2];
  size_t key_count;
  const char *label;
};

inline size_t studio_shortcut_hint_count() {
  return 4U;
}

inline const StudioShortcutHint *studio_shortcut_hints() {
  static const StudioShortcutHint kHints[4] = {
      {{"Ctrl", "1-5"}, 2U, "Tabs"},
      {{"Ctrl", "R"}, 2U, "Refresh"},
      {{"Ctrl", "F"}, 2U, "Search"},
      {{"Ctrl", "D"}, 2U, "Theme"},
  };
  return kHints;
}

inline StudioShortcutAction resolve_studio_shortcut(
    bool ctrl,
    unsigned int key_code,
    bool is_f5 = false) {
  if (is_f5) return StudioShortcutAction::REFRESH;
  if (!ctrl) return StudioShortcutAction::NONE;
  if (key_code >= 'a' && key_code <= 'z') {
    key_code -= static_cast<unsigned int>('a' - 'A');
  }
  switch (key_code) {
    case '1': return StudioShortcutAction::TAB_OVERVIEW;
    case '2': return StudioShortcutAction::TAB_COLLECTIONS;
    case '3': return StudioShortcutAction::TAB_VECTORS;
    case '4': return StudioShortcutAction::TAB_SEARCH;
    case '5': return StudioShortcutAction::TAB_CONFIG;
    case 'R': return StudioShortcutAction::REFRESH;
    case 'D': return StudioShortcutAction::TOGGLE_THEME;
    case 'F': return StudioShortcutAction::FOCUS_SEARCH;
    default: return StudioShortcutAction::NONE;
  }
}

inline int shortcut_target_tab(StudioShortcutAction action) {
  switch (action) {
    case StudioShortcutAction::TAB_OVERVIEW: return 0;
    case StudioShortcutAction::TAB_COLLECTIONS: return 1;
    case StudioShortcutAction::TAB_VECTORS: return 2;
    case StudioShortcutAction::TAB_SEARCH: return 3;
    case StudioShortcutAction::TAB_CONFIG: return 4;
    case StudioShortcutAction::FOCUS_SEARCH: return 3;
    default: return -1;
  }
}

inline const char *format_copy_button_label(const char *idle_label, bool copied) {
  if (copied) return "Copied!";
  return (idle_label && idle_label[0] != '\0') ? idle_label : "Copy";
}

struct CollectionFilterTagCopy {
  std::string label;
  const char *tone;
};

inline CollectionFilterTagCopy format_collection_filter_tag(
    CollectionFilterMode mode,
    size_t visible,
    size_t total) {
  CollectionFilterTagCopy out;
  const char *name = collection_filter_chip_label(collection_filter_index(mode));
  out.label = std::string(name) + ": " + std::to_string(visible) + "/" + std::to_string(total);
  if (mode == CollectionFilterMode::VECTOR) {
    out.tone = "ok";
  } else if (mode == CollectionFilterMode::TABLE) {
    out.tone = "warn";
  } else {
    out.tone = "neutral";
  }
  return out;
}

struct CollectionAvatarCopy {
  std::string label;
  std::string initials;
  const char *tone = "neutral";
};

inline CollectionAvatarCopy format_collection_avatar(
    const std::string &name,
    bool is_active) {
  CollectionAvatarCopy out;
  out.label = name.empty() ? "?" : name;
  bool take_next = true;
  for (unsigned char ch : name) {
    if (ch == ' ' || ch == '\t' || ch == '-' || ch == '_') {
      take_next = true;
      continue;
    }
    if (take_next && out.initials.size() < 2U) {
      char c = static_cast<char>(ch);
      if (c >= 'a' && c <= 'z') c = static_cast<char>(c - ('a' - 'A'));
      out.initials.push_back(c);
      take_next = false;
    }
  }
  if (out.initials.empty()) out.initials = "?";
  out.tone = is_active ? "ok" : "neutral";
  return out;
}

struct StudioTimelineEntry {
  std::string title;
  std::string desc;
  std::string meta;
  const char *tone = "neutral";
};

inline std::vector<StudioTimelineEntry> build_studio_timeline(
    bool server_online,
    const std::string &active_collection,
    size_t total_vectors,
    const std::string &upd_stage) {
  std::vector<StudioTimelineEntry> items;
  items.reserve(3U);

  StudioTimelineEntry srv;
  srv.title = "HTTP Service";
  srv.desc = server_online ? "Embedded server online" : "Server offline";
  srv.meta = server_online ? "Active" : "Offline";
  srv.tone = server_online ? "ok" : "err";
  items.push_back(srv);

  const std::string col = active_collection.empty() ? "default" : active_collection;
  StudioTimelineEntry col_it;
  col_it.title = "Active Collection";
  col_it.desc = col + " (" + std::to_string(total_vectors) + " vectors)";
  col_it.meta = (total_vectors > 0U) ? "Ready" : "Empty";
  col_it.tone = (total_vectors > 0U) ? "ok" : "neutral";
  items.push_back(col_it);

  StudioTimelineEntry upd;
  upd.title = "Updater";
  if (upd_stage == "checking") {
    upd.desc = "Checking GitHub releases...";
    upd.meta = "Busy";
    upd.tone = "neutral";
  } else if (upd_stage == "update_available") {
    upd.desc = "New release available";
    upd.meta = "SHA-256 verified";
    upd.tone = "warn";
  } else if (upd_stage == "up_to_date") {
    upd.desc = "Running latest release";
    upd.meta = "Up to date";
    upd.tone = "ok";
  } else if (upd_stage == "error") {
    upd.desc = "Release check failed";
    upd.meta = "Error";
    upd.tone = "err";
  } else {
    upd.desc = "Not checked yet";
    upd.meta = "Idle";
    upd.tone = "neutral";
  }
  items.push_back(upd);

  return items;
}

struct StudioCalloutCopy {
  std::string title;
  std::string body;
  const char *tone = "neutral";
};

inline StudioCalloutCopy format_token_callout(bool has_token) {
  StudioCalloutCopy out;
  if (has_token) {
    out.title = "API Token Configured";
    out.body = "Requests require Authorization: Bearer <token>. Keep nbase.env private and out of git.";
    out.tone = "ok";
  } else {
    out.title = "API Token Not Set";
    out.body = "Generate a token and save nbase.env before exposing the HTTP server beyond localhost.";
    out.tone = "warn";
  }
  return out;
}

}  // namespace nbase_studio_cli

#endif  // NBASE_APPS_STUDIO_CLI_HPP
