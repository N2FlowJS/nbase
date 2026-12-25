#ifndef NBASE_UPDATER_H
#define NBASE_UPDATER_H

#include "nbase.h"
#include "nbase_json.h"

#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define nbase_upd_popen _popen
#define nbase_upd_pclose _pclose
#else
#include <unistd.h>
#define nbase_upd_popen popen
#define nbase_upd_pclose pclose
#endif

#define NBASE_UPDATE_DEFAULT_REPO "N2FlowJS/nbase"

typedef struct nbase_update_info {
  char current[32];
  char latest[32];
  char release_url[512];
  char asset_name[128];
  char download_url[512];
  char checksums_url[512];
  bool update_available;
} nbase_update_info_t;

static inline bool nbase_upd_valid_repo(const char *repo) {
  if (!repo || repo[0] == '\0' || strlen(repo) > 120U) {
    return false;
  }
  const char *slash = strchr(repo, '/');
  if (!slash || slash == repo || slash[1] == '\0' || strchr(slash + 1, '/') != NULL) {
    return false;
  }
  for (const char *p = repo; *p != '\0'; p++) {
    if (*p == '/') {
      continue;
    }
    unsigned char ch = (unsigned char)*p;
    if (!(isalnum(ch) || ch == '.' || ch == '_' || ch == '-')) {
      return false;
    }
  }
  return true;
}

static inline bool nbase_upd_valid_url(const char *url) {
  if (!url || url[0] == '\0' || strlen(url) > 500U) {
    return false;
  }
  if (strncmp(url, "https://github.com/", 19U) != 0 &&
      strncmp(url, "https://objects.githubusercontent.com/", 38U) != 0) {
    return false;
  }
  for (const char *p = url; *p != '\0'; p++) {
    unsigned char ch = (unsigned char)*p;
    if (ch <= 32U || ch >= 127U ||
        ch == '\'' || ch == '"' || ch == '`' || ch == '$' || ch == ';' ||
        ch == '|' || ch == '&' || ch == '<' || ch == '>' || ch == '\\') {
      return false;
    }
  }
  return true;
}

static inline bool nbase_upd_valid_asset(const char *name) {
  if (!name || name[0] == '\0' || strlen(name) > 120U || strstr(name, "..") != NULL) {
    return false;
  }
  for (const char *p = name; *p != '\0'; p++) {
    unsigned char ch = (unsigned char)*p;
    if (!(isalnum(ch) || ch == '.' || ch == '_' || ch == '-')) {
      return false;
    }
  }
  return true;
}

static inline bool nbase_upd_parse_semver(const char *s, int *maj, int *min, int *pat) {
  if (!s || !maj || !min || !pat) {
    return false;
  }
  if (s[0] == 'v' || s[0] == 'V') {
    s++;
  }
  int a = 0;
  int b = 0;
  int c = 0;
  if (sscanf(s, "%d.%d.%d", &a, &b, &c) != 3) {
    return false;
  }
  if (a < 0 || b < 0 || c < 0) {
    return false;
  }
  *maj = a;
  *min = b;
  *pat = c;
  return true;
}

static inline int nbase_upd_cmp_semver(const char *a, const char *b) {
  int ma = 0, mna = 0, pa = 0;
  int mb = 0, mnb = 0, pb = 0;
  if (!nbase_upd_parse_semver(a, &ma, &mna, &pa) ||
      !nbase_upd_parse_semver(b, &mb, &mnb, &pb)) {
    return strcmp(a ? a : "", b ? b : "");
  }
  if (ma != mb) return (ma > mb) ? 1 : -1;
  if (mna != mnb) return (mna > mnb) ? 1 : -1;
  if (pa != pb) return (pa > pb) ? 1 : -1;
  return 0;
}

static inline bool nbase_upd_ends_with(const char *s, const char *suffix) {
  size_t sl = strlen(s);
  size_t xl = strlen(suffix);
  return sl >= xl && strcmp(s + sl - xl, suffix) == 0;
}

static inline bool nbase_upd_cmd_capture(const char *cmd, char **out_buf, size_t *out_len) {
  *out_buf = NULL;
  *out_len = 0U;
  FILE *fp = nbase_upd_popen(cmd, "r");
  if (!fp) {
    return false;
  }
  size_t cap = 4096U;
  size_t len = 0U;
  char *buf = (char *)malloc(cap);
  if (!buf) {
    (void)nbase_upd_pclose(fp);
    return false;
  }
  char tmp[1024];
  size_t nread = 0U;
  while ((nread = fread(tmp, 1U, sizeof(tmp), fp)) > 0U) {
    if (len + nread + 1U > cap) {
      if (cap > (4U * 1024U * 1024U)) {
        free(buf);
        (void)nbase_upd_pclose(fp);
        return false;
      }
      cap *= 2U;
      char *nb = (char *)realloc(buf, cap);
      if (!nb) {
        free(buf);
        (void)nbase_upd_pclose(fp);
        return false;
      }
      buf = nb;
    }
    memcpy(buf + len, tmp, nread);
    len += nread;
  }
  int rc = nbase_upd_pclose(fp);
  if (rc != 0 || len == 0U) {
    free(buf);
    return false;
  }
  buf[len] = '\0';
  *out_buf = buf;
  *out_len = len;
  return true;
}

static inline bool nbase_upd_has_tool(const char *tool) {
#ifdef _WIN32
  (void)tool;
  return false;
#else
  char cmd[128];
  snprintf(cmd, sizeof(cmd), "command -v %s >/dev/null 2>&1", tool);
  return system(cmd) == 0;
#endif
}

static inline bool nbase_upd_valid_tag(const char *tag) {
  if (!tag || tag[0] == '\0' || strlen(tag) > 64U || strstr(tag, "..") != NULL) {
    return false;
  }
  for (const char *p = tag; *p != '\0'; p++) {
    unsigned char ch = (unsigned char)*p;
    if (!(isalnum(ch) || ch == '.' || ch == '_' || ch == '-')) {
      return false;
    }
  }
  return true;
}

static inline bool nbase_updater_check_tag(
    const char *repo,
    const char *tag,
    nbase_update_info_t *out,
    char *err_buf,
    size_t err_cap) {
  if (!out) {
    return false;
  }
  memset(out, 0, sizeof(*out));
  snprintf(out->current, sizeof(out->current), "%s", nbase_version());

  const char *eff_repo = (repo && repo[0] != '\0') ? repo : NBASE_UPDATE_DEFAULT_REPO;
  if (!nbase_upd_valid_repo(eff_repo)) {
    if (err_buf && err_cap > 0U) {
      snprintf(err_buf, err_cap, "invalid repository format (expected owner/name)");
    }
    return false;
  }

  char endpoint[256];
  if (!tag || tag[0] == '\0' || strcmp(tag, "latest") == 0) {
    snprintf(endpoint, sizeof(endpoint), "https://api.github.com/repos/%s/releases/latest", eff_repo);
  } else {
    if (!nbase_upd_valid_tag(tag)) {
      if (err_buf && err_cap > 0U) {
        snprintf(err_buf, err_cap, "invalid release tag format");
      }
      return false;
    }
    snprintf(endpoint, sizeof(endpoint), "https://api.github.com/repos/%s/releases/tags/%s", eff_repo, tag);
  }

  char cmd[896];
#ifdef _WIN32
  snprintf(
      cmd,
      sizeof(cmd),
      "powershell -NoProfile -ExecutionPolicy Bypass -Command \""
      "[Net.ServicePointManager]::SecurityProtocol=[Net.SecurityProtocolType]::Tls12; "
      "(Invoke-WebRequest -UseBasicParsing -TimeoutSec 15 "
      "-Headers @{'User-Agent'='nbase-updater';'Accept'='application/vnd.github+json'} "
      "-Uri '%s').Content\"",
      endpoint);
#else
  snprintf(
      cmd,
      sizeof(cmd),
      "curl -fsSL --max-time 15 -H \"Accept: application/vnd.github+json\" "
      "-H \"User-Agent: nbase-updater\" "
      "\"%s\" 2>/dev/null",
      endpoint);
#endif

  char *raw = NULL;
  size_t raw_len = 0U;
  if (!nbase_upd_cmd_capture(cmd, &raw, &raw_len)) {
    if (err_buf && err_cap > 0U) {
      snprintf(err_buf, err_cap, "failed to fetch latest release from GitHub (%s)", eff_repo);
    }
    return false;
  }

  nbase_json_t *root = NULL;
  if (nbase_json_parse(raw, raw_len, &root) != NBASE_OK || !root || root->type != NBASE_JSON_OBJECT) {
    free(raw);
    nbase_json_free(root);
    if (err_buf && err_cap > 0U) {
      snprintf(err_buf, err_cap, "invalid JSON returned by GitHub Releases API");
    }
    return false;
  }
  free(raw);

  const nbase_json_t *jtag = nbase_json_obj_get(root, "tag_name");
  if (!jtag || jtag->type != NBASE_JSON_STRING || jtag->str[0] == '\0') {
    nbase_json_free(root);
    if (err_buf && err_cap > 0U) {
      snprintf(err_buf, err_cap, "missing tag_name in GitHub release metadata");
    }
    return false;
  }

  const char *ver = (jtag->str[0] == 'v' || jtag->str[0] == 'V') ? (jtag->str + 1) : jtag->str;
  snprintf(out->latest, sizeof(out->latest), "%s", ver);
  out->update_available = (nbase_upd_cmp_semver(out->latest, out->current) > 0);

  const nbase_json_t *jhtml = nbase_json_obj_get(root, "html_url");
  if (jhtml && jhtml->type == NBASE_JSON_STRING && nbase_upd_valid_url(jhtml->str)) {
    snprintf(out->release_url, sizeof(out->release_url), "%s", jhtml->str);
  }

  const nbase_json_t *jassets = nbase_json_obj_get(root, "assets");
  if (jassets && jassets->type == NBASE_JSON_ARRAY) {
#ifdef _WIN32
    const char *pref1 = "-Windows-x86_64-setup.exe";
    const char *pref2 = "-Windows-x86_64.zip";
#else
    bool has_dpkg = nbase_upd_has_tool("dpkg");
    bool has_rpm = nbase_upd_has_tool("rpm");
    const char *pref1 = has_dpkg ? "_amd64.deb" : (has_rpm ? ".x86_64.rpm" : "-Linux-x86_64.tar.gz");
    const char *pref2 = "-Linux-x86_64.tar.gz";
#endif
    int best_rank = 0;
    for (size_t i = 0U; i < jassets->len; i++) {
      const nbase_json_t *a = jassets->items[i];
      if (!a || a->type != NBASE_JSON_OBJECT) {
        continue;
      }
      const nbase_json_t *aname = nbase_json_obj_get(a, "name");
      const nbase_json_t *aurl = nbase_json_obj_get(a, "browser_download_url");
      if (!aname || aname->type != NBASE_JSON_STRING || !aurl || aurl->type != NBASE_JSON_STRING) {
        continue;
      }
      if (!nbase_upd_valid_asset(aname->str) || !nbase_upd_valid_url(aurl->str)) {
        continue;
      }
      if (strcmp(aname->str, "SHA256SUMS.txt") == 0) {
        snprintf(out->checksums_url, sizeof(out->checksums_url), "%s", aurl->str);
        continue;
      }
      int rank = 0;
      if (nbase_upd_ends_with(aname->str, pref1)) {
        rank = 2;
      } else if (nbase_upd_ends_with(aname->str, pref2)) {
        rank = 1;
      }
      if (rank > best_rank) {
        best_rank = rank;
        snprintf(out->asset_name, sizeof(out->asset_name), "%s", aname->str);
        snprintf(out->download_url, sizeof(out->download_url), "%s", aurl->str);
      }
    }
  }

  nbase_json_free(root);
  return true;
}

static inline bool nbase_updater_check(
    const char *repo,
    nbase_update_info_t *out,
    char *err_buf,
    size_t err_cap) {
  return nbase_updater_check_tag(repo, "latest", out, err_buf, err_cap);
}

static inline bool nbase_updater_download_file(const char *url, const char *dest_path) {
  if (!nbase_upd_valid_url(url) || !dest_path || dest_path[0] == '\0') {
    return false;
  }
  char cmd[1280];
#ifdef _WIN32
  snprintf(
      cmd,
      sizeof(cmd),
      "powershell -NoProfile -ExecutionPolicy Bypass -Command \""
      "[Net.ServicePointManager]::SecurityProtocol=[Net.SecurityProtocolType]::Tls12; "
      "Invoke-WebRequest -UseBasicParsing -TimeoutSec 120 -Uri '%s' -OutFile '%s'\"",
      url,
      dest_path);
#else
  snprintf(
      cmd,
      sizeof(cmd),
      "curl -fsSL --max-time 120 -o \"%s\" \"%s\"",
      dest_path,
      url);
#endif
  return system(cmd) == 0;
}

static inline bool nbase_updater_find_expected_sha256(
    const char *sums_path,
    const char *asset_name,
    char out_hex[65]) {
  FILE *fp = fopen(sums_path, "r");
  if (!fp) {
    return false;
  }
  char line[512];
  bool found = false;
  while (fgets(line, sizeof(line), fp) != NULL) {
    char hex[128];
    char fname[256];
    if (sscanf(line, "%127s %255s", hex, fname) == 2 && strlen(hex) == 64U) {
      const char *base = fname;
      if (base[0] == '*') base++;
      if (strcmp(base, asset_name) == 0) {
        for (size_t i = 0U; i < 64U; i++) {
          out_hex[i] = (char)tolower((unsigned char)hex[i]);
        }
        out_hex[64] = '\0';
        found = true;
        break;
      }
    }
  }
  fclose(fp);
  return found;
}

static inline bool nbase_updater_compute_sha256(const char *path, char out_hex[65]) {
  char cmd[1024];
#ifdef _WIN32
  snprintf(
      cmd,
      sizeof(cmd),
      "powershell -NoProfile -ExecutionPolicy Bypass -Command \""
      "(Get-FileHash -Algorithm SHA256 -Path '%s').Hash.ToLower()\"",
      path);
#else
  snprintf(cmd, sizeof(cmd), "sha256sum \"%s\" 2>/dev/null", path);
#endif
  char *out = NULL;
  size_t len = 0U;
  if (!nbase_upd_cmd_capture(cmd, &out, &len)) {
    return false;
  }
  bool ok = false;
  if (len >= 64U) {
    ok = true;
    for (size_t i = 0U; i < 64U; i++) {
      if (!isxdigit((unsigned char)out[i])) {
        ok = false;
        break;
      }
      out_hex[i] = (char)tolower((unsigned char)out[i]);
    }
    out_hex[64] = '\0';
  }
  free(out);
  return ok;
}

static inline bool nbase_updater_install(
    const nbase_update_info_t *info,
    char *err_buf,
    size_t err_cap) {
  if (!info || !nbase_upd_valid_asset(info->asset_name) ||
      !nbase_upd_valid_url(info->download_url) ||
      !nbase_upd_valid_url(info->checksums_url)) {
    if (err_buf && err_cap > 0U) {
      snprintf(err_buf, err_cap, "missing valid asset or SHA256SUMS.txt URL for this platform");
    }
    return false;
  }

  char asset_path[512];
  char sums_path[512];
#ifdef _WIN32
  const char *tmp = getenv("TEMP");
  if (!tmp || tmp[0] == '\0') tmp = ".";
  snprintf(asset_path, sizeof(asset_path), "%s\\%s", tmp, info->asset_name);
  snprintf(sums_path, sizeof(sums_path), "%s\\nbase-SHA256SUMS.txt", tmp);
#else
  snprintf(asset_path, sizeof(asset_path), "/tmp/%s", info->asset_name);
  snprintf(sums_path, sizeof(sums_path), "/tmp/nbase-SHA256SUMS.txt");
#endif

  if (!nbase_updater_download_file(info->checksums_url, sums_path)) {
    if (err_buf && err_cap > 0U) {
      snprintf(err_buf, err_cap, "failed to download SHA256SUMS.txt");
    }
    return false;
  }

  char expected[65];
  if (!nbase_updater_find_expected_sha256(sums_path, info->asset_name, expected)) {
    if (err_buf && err_cap > 0U) {
      snprintf(err_buf, err_cap, "checksum for %s not found in SHA256SUMS.txt", info->asset_name);
    }
    return false;
  }

  if (!nbase_updater_download_file(info->download_url, asset_path)) {
    if (err_buf && err_cap > 0U) {
      snprintf(err_buf, err_cap, "failed to download %s", info->asset_name);
    }
    return false;
  }

  char actual[65];
  if (!nbase_updater_compute_sha256(asset_path, actual) || strcmp(expected, actual) != 0) {
    (void)remove(asset_path);
    if (err_buf && err_cap > 0U) {
      snprintf(err_buf, err_cap, "SHA-256 verification failed for %s", info->asset_name);
    }
    return false;
  }

  char cmd[1024];
#ifdef _WIN32
  if (nbase_upd_ends_with(info->asset_name, ".exe")) {
    snprintf(
        cmd,
        sizeof(cmd),
        "powershell -NoProfile -ExecutionPolicy Bypass -Command \""
        "Start-Process -FilePath '%s' -ArgumentList '/S'\"",
        asset_path);
    if (system(cmd) != 0) {
      if (err_buf && err_cap > 0U) {
        snprintf(err_buf, err_cap, "failed to launch Windows installer %s", info->asset_name);
      }
      return false;
    }
    return true;
  }
  if (err_buf && err_cap > 0U) {
    snprintf(err_buf, err_cap, "verified archive downloaded (%s); extract manually", info->asset_name);
  }
  return false;
#else
  bool is_root = (geteuid() == 0);
  if (nbase_upd_ends_with(info->asset_name, ".deb")) {
    snprintf(cmd, sizeof(cmd), "%sdpkg -i \"%s\"", is_root ? "" : "sudo ", asset_path);
    if (system(cmd) != 0) {
      if (err_buf && err_cap > 0U) {
        snprintf(err_buf, err_cap, "failed to install %s via dpkg", info->asset_name);
      }
      return false;
    }
    return true;
  }
  if (nbase_upd_ends_with(info->asset_name, ".rpm")) {
    snprintf(cmd, sizeof(cmd), "%srpm -Uvh \"%s\"", is_root ? "" : "sudo ", asset_path);
    if (system(cmd) != 0) {
      if (err_buf && err_cap > 0U) {
        snprintf(err_buf, err_cap, "failed to install %s via rpm", info->asset_name);
      }
      return false;
    }
    return true;
  }
  if (err_buf && err_cap > 0U) {
    snprintf(err_buf, err_cap, "verified archive downloaded (%s); extract manually", info->asset_name);
  }
  return false;
#endif
}

#endif /* NBASE_UPDATER_H */
