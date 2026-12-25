#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct asset_spec {
  const char *route;
  const char *file;
  const char *ident;
  const char *mime;
} asset_spec_t;

static const asset_spec_t g_assets[] = {
    {"/", "index.html", "g_studio_index_html", "text/html; charset=utf-8"},
    {"/index.html", "index.html", "g_studio_index_html", "text/html; charset=utf-8"},
    {"/app.js", "app.js", "g_studio_app_js", "application/javascript; charset=utf-8"},
    {"/style.css", "style.css", "g_studio_style_css", "text/css; charset=utf-8"},
    {"/favicon.png", "favicon.png", "g_studio_favicon_png", "image/png"},
    {"/logo.svg", "logo.svg", "g_studio_logo_svg", "image/svg+xml"},
    {"/fonts/Prompt-Regular.ttf", "fonts/Prompt-Regular.ttf", "g_studio_prompt_regular_ttf", "font/ttf"},
    {"/fonts/Prompt-Bold.ttf", "fonts/Prompt-Bold.ttf", "g_studio_prompt_bold_ttf", "font/ttf"},
};

static unsigned char *read_all(const char *path, size_t *out_len) {
  FILE *fp = fopen(path, "rb");
  if (!fp) return NULL;
  if (fseek(fp, 0, SEEK_END) != 0) {
    fclose(fp);
    return NULL;
  }
  long sz = ftell(fp);
  if (sz < 0 || fseek(fp, 0, SEEK_SET) != 0) {
    fclose(fp);
    return NULL;
  }
  unsigned char *buf = (unsigned char *)malloc((sz > 0) ? (size_t)sz : 1U);
  if (!buf) {
    fclose(fp);
    return NULL;
  }
  size_t nread = (sz > 0) ? fread(buf, 1U, (size_t)sz, fp) : 0U;
  fclose(fp);
  if (nread != (size_t)sz) {
    free(buf);
    return NULL;
  }
  *out_len = (size_t)sz;
  return buf;
}

int main(int argc, char **argv) {
  if (argc != 3) {
    fprintf(stderr, "Usage: %s <studio_dir> <output_header.h>\n", argv[0]);
    return 1;
  }
  const char *studio_dir = argv[1];
  const char *out_path = argv[2];

  FILE *out = fopen(out_path, "wb");
  if (!out) {
    fprintf(stderr, "Failed to open output: %s\n", out_path);
    return 1;
  }

  fprintf(out,
          "#ifndef NBASE_STUDIO_ASSETS_GEN_H\n"
          "#define NBASE_STUDIO_ASSETS_GEN_H\n\n"
          "#include <stddef.h>\n"
          "#include <string.h>\n\n");

  const size_t n = sizeof(g_assets) / sizeof(g_assets[0]);
  size_t sizes[sizeof(g_assets) / sizeof(g_assets[0])];

  for (size_t i = 0U; i < n; i++) {
    /* Deduplicate identical symbol (e.g. "/" and "/index.html") */
    int dup_idx = -1;
    for (size_t j = 0U; j < i; j++) {
      if (strcmp(g_assets[i].ident, g_assets[j].ident) == 0) {
        dup_idx = (int)j;
        break;
      }
    }
    if (dup_idx >= 0) {
      sizes[i] = sizes[dup_idx];
      continue;
    }

    char path[1024];
    snprintf(path, sizeof(path), "%s/%s", studio_dir, g_assets[i].file);
    size_t len = 0U;
    unsigned char *data = read_all(path, &len);
    if (!data) {
      fprintf(stderr, "Failed to read asset: %s\n", path);
      fclose(out);
      return 1;
    }
    sizes[i] = len;

    fprintf(out, "static const unsigned char %s[%llu] = {\n",
            g_assets[i].ident, (unsigned long long)(len > 0U ? len : 1U));
    for (size_t k = 0U; k < len; k++) {
      if ((k % 16U) == 0U) fprintf(out, "  ");
      fprintf(out, "0x%02x%s", data[k], (k + 1U < len) ? "," : "");
      if (((k + 1U) % 16U) == 0U || k + 1U == len) fprintf(out, "\n");
    }
    if (len == 0U) fprintf(out, "  0x00\n");
    fprintf(out, "};\n\n");
    free(data);
  }

  fprintf(out,
          "typedef struct nbase_embedded_asset {\n"
          "  const char *route;\n"
          "  const unsigned char *data;\n"
          "  size_t len;\n"
          "  const char *mime;\n"
          "} nbase_embedded_asset_t;\n\n"
          "static const nbase_embedded_asset_t g_nbase_embedded_studio[] = {\n");
  for (size_t i = 0U; i < n; i++) {
    fprintf(out, "  {\"%s\", %s, %lluU, \"%s\"},\n",
            g_assets[i].route, g_assets[i].ident,
            (unsigned long long)sizes[i], g_assets[i].mime);
  }
  fprintf(out,
          "};\n\n"
          "static inline const nbase_embedded_asset_t *nbase_find_embedded_studio(const char *path) {\n"
          "  if (!path) return NULL;\n"
          "  for (size_t i = 0U; i < sizeof(g_nbase_embedded_studio) / sizeof(g_nbase_embedded_studio[0]); i++) {\n"
          "    if (strcmp(path, g_nbase_embedded_studio[i].route) == 0) {\n"
          "      return &g_nbase_embedded_studio[i];\n"
          "    }\n"
          "  }\n"
          "  return NULL;\n"
          "}\n\n"
          "#endif /* NBASE_STUDIO_ASSETS_GEN_H */\n");

  fclose(out);
  return 0;
}
