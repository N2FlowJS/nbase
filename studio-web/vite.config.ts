import { defineConfig } from "vite";
import react from "@vitejs/plugin-react";
import tailwindcss from "@tailwindcss/vite";

export default defineConfig({
  plugins: [react(), tailwindcss()],
  base: "./",
  build: {
    outDir: "dist",
    emptyOutDir: true,
    assetsDir: "",
    rollupOptions: {
      output: {
        entryFileNames: "app.js",
        chunkFileNames: "chunk.js",
        assetFileNames: (info) =>
          info.name && info.name.endsWith(".css") ? "style.css" : "[name][extname]",
      },
    },
  },
  server: {
    proxy: {
      "/api": "http://127.0.0.1:1307",
      "/health": "http://127.0.0.1:1307",
      "/stats": "http://127.0.0.1:1307",
      "/metrics": "http://127.0.0.1:1307",
    },
  },
});
