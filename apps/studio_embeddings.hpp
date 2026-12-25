#ifndef NBASE_STUDIO_EMBEDDINGS_HPP
#define NBASE_STUDIO_EMBEDDINGS_HPP

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winhttp.h>
#endif

namespace studio_emb {

struct ModelConfig {
  std::string name;
  std::string base_url;
  std::string model;
  std::string api_key;
  uint32_t dimensions = 0U;
};

inline std::string sanitize_tsv(const std::string &s) {
  std::string out;
  out.reserve(s.size());
  for (char c : s) {
    if (c == '\t' || c == '\r' || c == '\n') out.push_back(' ');
    else out.push_back(c);
  }
  return out;
}

inline std::string resolve_url(const std::string &base_url) {
  std::string url = base_url;
  while (!url.empty() && (url.back() == '/' || url.back() == ' ')) url.pop_back();
  while (!url.empty() && url.front() == ' ') url.erase(url.begin());
  if (url.empty()) return "";
  const std::string suffix = "/embeddings";
  if (url.size() >= suffix.size() && url.compare(url.size() - suffix.size(), suffix.size(), suffix) == 0) {
    return url;
  }
  return url + suffix;
}

inline std::string json_escape(const std::string &s) {
  std::string out;
  out.reserve(s.size() + 8U);
  for (unsigned char c : s) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\b': out += "\\b"; break;
      case '\f': out += "\\f"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (c < 0x20U) {
          char buf[8];
          std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned int>(c));
          out += buf;
        } else {
          out.push_back(static_cast<char>(c));
        }
        break;
    }
  }
  return out;
}

inline std::vector<ModelConfig> load_models(const std::string &data_dir) {
  std::vector<ModelConfig> list;
#ifdef _WIN32
  std::string path = data_dir + "\\embeddings.tsv";
#else
  std::string path = data_dir + "/embeddings.tsv";
#endif
  std::ifstream in(path);
  if (!in.is_open()) return list;
  std::string line;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.empty() || line[0] == '#') continue;
    std::stringstream ss(line);
    ModelConfig m;
    std::string dim_s;
    std::getline(ss, m.name, '\t');
    std::getline(ss, m.base_url, '\t');
    std::getline(ss, m.model, '\t');
    std::getline(ss, m.api_key, '\t');
    std::getline(ss, dim_s, '\t');
    if (m.model.empty() || m.base_url.empty()) continue;
    if (m.name.empty()) m.name = m.model;
    if (!dim_s.empty()) m.dimensions = static_cast<uint32_t>(std::strtoul(dim_s.c_str(), nullptr, 10));
    list.push_back(std::move(m));
  }
  return list;
}

inline bool save_models(const std::string &data_dir, const std::vector<ModelConfig> &list) {
#ifdef _WIN32
  std::string path = data_dir + "\\embeddings.tsv";
#else
  std::string path = data_dir + "/embeddings.tsv";
#endif
  std::ofstream out(path, std::ios::trunc);
  if (!out.is_open()) return false;
  out << "# name\tbase_url\tmodel\tapi_key\tdimensions\n";
  for (const auto &m : list) {
    out << sanitize_tsv(m.name) << '\t'
        << sanitize_tsv(m.base_url) << '\t'
        << sanitize_tsv(m.model) << '\t'
        << sanitize_tsv(m.api_key) << '\t'
        << m.dimensions << '\n';
  }
  return out.good();
}

inline bool parse_embedding_json(const std::string &json, std::vector<float> &out_vec, std::string &err) {
  size_t pos = json.find("\"embedding\"");
  if (pos == std::string::npos) {
    err = "Response missing \"embedding\" array.";
    return false;
  }
  pos = json.find('[', pos);
  if (pos == std::string::npos) {
    err = "Malformed \"embedding\" field in response.";
    return false;
  }
  ++pos;
  out_vec.clear();
  const char *p = json.c_str() + pos;
  while (*p) {
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n' || *p == ',') ++p;
    if (*p == ']') break;
    char *end = nullptr;
    float v = std::strtof(p, &end);
    if (end == p) {
      err = "Non-numeric value inside \"embedding\" array.";
      return false;
    }
    out_vec.push_back(v);
    p = end;
  }
  if (out_vec.empty()) {
    err = "Embedding vector is empty.";
    return false;
  }
  return true;
}

#ifdef _WIN32
inline bool http_post_json(const std::string &url, const std::string &api_key,
                           const std::string &body, std::string &resp, std::string &err) {
  int wlen = MultiByteToWideChar(CP_UTF8, 0, url.c_str(), -1, nullptr, 0);
  if (wlen <= 0) { err = "Invalid URL."; return false; }
  std::wstring wurl(static_cast<size_t>(wlen), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, url.c_str(), -1, &wurl[0], wlen);

  URL_COMPONENTS uc;
  std::memset(&uc, 0, sizeof(uc));
  uc.dwStructSize = sizeof(uc);
  wchar_t host[256] = {0};
  wchar_t path[1024] = {0};
  uc.lpszHostName = host;
  uc.dwHostNameLength = 256;
  uc.lpszUrlPath = path;
  uc.dwUrlPathLength = 1024;
  if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &uc)) {
    err = "Failed to parse embedding server URL.";
    return false;
  }

  HINTERNET hSession = WinHttpOpen(L"nbase-studio/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                   WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  if (!hSession) { err = "WinHttpOpen failed."; return false; }
  WinHttpSetTimeouts(hSession, 5000, 5000, 15000, 30000);

  HINTERNET hConnect = WinHttpConnect(hSession, host, uc.nPort, 0);
  if (!hConnect) {
    WinHttpCloseHandle(hSession);
    err = "Failed to connect to embedding server.";
    return false;
  }

  DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
  HINTERNET hReq = WinHttpOpenRequest(hConnect, L"POST", path[0] ? path : L"/embeddings",
                                      nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
  if (!hReq) {
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    err = "WinHttpOpenRequest failed.";
    return false;
  }

  std::wstring headers = L"Content-Type: application/json\r\n";
  if (!api_key.empty()) {
    std::string auth = "Authorization: Bearer " + api_key + "\r\n";
    int alen = MultiByteToWideChar(CP_UTF8, 0, auth.c_str(), -1, nullptr, 0);
    if (alen > 1) {
      std::wstring wauth(static_cast<size_t>(alen), L'\0');
      MultiByteToWideChar(CP_UTF8, 0, auth.c_str(), -1, &wauth[0], alen);
      wauth.resize(static_cast<size_t>(alen - 1));
      headers += wauth;
    }
  }

  BOOL ok = WinHttpSendRequest(hReq, headers.c_str(), static_cast<DWORD>(headers.size()),
                               const_cast<char *>(body.data()), static_cast<DWORD>(body.size()),
                               static_cast<DWORD>(body.size()), 0);
  if (ok) ok = WinHttpReceiveResponse(hReq, nullptr);
  if (!ok) {
    WinHttpCloseHandle(hReq);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    err = "HTTP request to embedding server failed.";
    return false;
  }

  DWORD status = 0;
  DWORD slen = sizeof(status);
  WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                      WINHTTP_HEADER_NAME_BY_INDEX, &status, &slen, WINHTTP_NO_HEADER_INDEX);

  resp.clear();
  DWORD avail = 0;
  while (WinHttpQueryDataAvailable(hReq, &avail) && avail > 0) {
    std::string chunk(avail, '\0');
    DWORD got = 0;
    if (WinHttpReadData(hReq, &chunk[0], avail, &got) && got > 0) {
      resp.append(chunk.data(), got);
    } else {
      break;
    }
  }
  WinHttpCloseHandle(hReq);
  WinHttpCloseHandle(hConnect);
  WinHttpCloseHandle(hSession);

  if (status < 200 || status >= 300) {
    char buf[160];
    std::snprintf(buf, sizeof(buf), "Embedding server returned HTTP %lu.", static_cast<unsigned long>(status));
    err = buf;
    return false;
  }
  return true;
}
#else
inline std::string shell_quote(const std::string &s) {
  std::string out = "'";
  for (char c : s) {
    if (c == '\'') out += "'\\''";
    else out.push_back(c);
  }
  out.push_back('\'');
  return out;
}

inline bool http_post_json(const std::string &url, const std::string &api_key,
                           const std::string &body, std::string &resp, std::string &err) {
  std::string cmd = "curl -sS --max-time 30 -w \"\\n%{http_code}\" -X POST -H 'Content-Type: application/json' ";
  if (!api_key.empty()) {
    cmd += "-H " + shell_quote("Authorization: Bearer " + api_key) + " ";
  }
  cmd += "-d " + shell_quote(body) + " " + shell_quote(url) + " 2>&1";
  FILE *fp = popen(cmd.c_str(), "r");
  if (!fp) { err = "Failed to invoke curl."; return false; }
  std::string full;
  char buf[4096];
  while (size_t n = std::fread(buf, 1, sizeof(buf), fp)) {
    full.append(buf, n);
  }
  int rc = pclose(fp);
  if (rc != 0) {
    err = full.empty() ? "curl request failed." : full.substr(0, 180);
    return false;
  }
  size_t nl = full.rfind('\n');
  if (nl == std::string::npos) {
    err = "Unexpected curl response.";
    return false;
  }
  int status = std::atoi(full.c_str() + nl + 1);
  resp = full.substr(0, nl);
  if (status < 200 || status >= 300) {
    char sbuf[160];
    std::snprintf(sbuf, sizeof(sbuf), "Embedding server returned HTTP %d.", status);
    err = sbuf;
    return false;
  }
  return true;
}
#endif

inline bool fetch_embedding(const ModelConfig &cfg, const std::string &input,
                            std::vector<float> &out_vec, double &out_ms, std::string &err) {
  std::string url = resolve_url(cfg.base_url);
  if (url.empty()) { err = "Embedding server URL is empty."; return false; }
  if (cfg.model.empty()) { err = "Embedding model ID is empty."; return false; }
  if (input.empty()) { err = "Enter text to embed."; return false; }

  std::string body = "{\"model\":\"" + json_escape(cfg.model) + "\",\"input\":\"" + json_escape(input) + "\"";
  if (cfg.dimensions > 0U) {
    body += ",\"dimensions\":" + std::to_string(cfg.dimensions);
  }
  body += "}";

  auto t0 = std::chrono::steady_clock::now();
  std::string resp;
  if (!http_post_json(url, cfg.api_key, body, resp, err)) {
    return false;
  }
  auto t1 = std::chrono::steady_clock::now();
  out_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
  return parse_embedding_json(resp, out_vec, err);
}

}  // namespace studio_emb

#endif  // NBASE_STUDIO_EMBEDDINGS_HPP
