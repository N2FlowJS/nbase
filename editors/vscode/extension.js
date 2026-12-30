"use strict";

const crypto = require("crypto");
const fs = require("fs");
const os = require("os");
const path = require("path");
const vscode = require("vscode");

const UPDATE_REPO = "N2FlowJS/nbase";
const EXT_NAME = "nbase-copilot";

function cmpSemver(a, b) {
  const pa = String(a).replace(/^v/i, "").split(/[-+]/)[0].split(".").map((n) => parseInt(n, 10) || 0);
  const pb = String(b).replace(/^v/i, "").split(/[-+]/)[0].split(".").map((n) => parseInt(n, 10) || 0);
  for (let i = 0; i < 3; i++) {
    if ((pa[i] || 0) !== (pb[i] || 0)) return (pa[i] || 0) > (pb[i] || 0) ? 1 : -1;
  }
  return 0;
}

function escapeHtml(s) {
  return String(s ?? "")
    .replace(/&/g, "&amp;")
    .replace(/</g, "&lt;")
    .replace(/>/g, "&gt;")
    .replace(/"/g, "&quot;")
    .replace(/'/g, "&#39;");
}

function requireHttpsUrl(rawUrl) {
  const u = new URL(String(rawUrl || ""));
  if (u.protocol !== "https:") {
    throw new Error(`Refusing non-HTTPS URL: ${u.protocol}`);
  }
  return u.toString();
}

async function fetchWithTimeout(url, options, timeoutMs, token) {
  const controller = new AbortController();
  const timer = setTimeout(() => controller.abort(new Error(`Request timed out after ${timeoutMs}ms`)), timeoutMs);
  let sub = null;
  if (token && typeof token.onCancellationRequested === "function") {
    if (token.isCancellationRequested) {
      clearTimeout(timer);
      throw new Error("Cancelled by user");
    }
    sub = token.onCancellationRequested(() => controller.abort(new Error("Cancelled by user")));
  }
  try {
    const res = await fetch(url, { ...(options || {}), signal: controller.signal });
    if (!res.ok) throw new Error(`HTTP ${res.status}`);
    return res;
  } finally {
    clearTimeout(timer);
    if (sub && typeof sub.dispose === "function") sub.dispose();
  }
}

function createUpdater(repo, extName, onStateChange) {
  const state = {
    status: "idle",
    current: "0.0.0",
    latest: "",
    message: "Not checked yet.",
    htmlUrl: "",
  };
  let inFlight = null;

  function setState(patch) {
    Object.assign(state, patch);
    if (typeof onStateChange === "function") onStateChange(state);
  }

  async function installVerifiedVsix(vsixUrl, vsixName, sumsUrl, latest) {
    let didInstall = false;
    await vscode.window.withProgress(
      {
        location: vscode.ProgressLocation.Notification,
        title: `Updating ${extName} to v${latest}...`,
        cancellable: true,
      },
      async (progress, token) => {
        progress.report({ message: "Fetching SHA256SUMS.txt..." });
        const sumsRes = await fetchWithTimeout(requireHttpsUrl(sumsUrl), {
          headers: { "User-Agent": `${extName}-updater/1.0` },
        }, 15000, token);
        const sumsText = await sumsRes.text();
        const line = sumsText.split(/\r?\n/).find((l) => l.trim().endsWith(vsixName));
        const expected = line ? line.trim().split(/\s+/)[0].toLowerCase() : "";
        if (!/^[0-9a-f]{64}$/.test(expected)) throw new Error("SHA-256 entry not found in SHA256SUMS.txt");

        progress.report({ message: `Downloading ${vsixName}...` });
        const vsixRes = await fetchWithTimeout(requireHttpsUrl(vsixUrl), {
          headers: { "User-Agent": `${extName}-updater/1.0` },
        }, 60000, token);
        const buf = Buffer.from(await vsixRes.arrayBuffer());
        const actual = crypto.createHash("sha256").update(buf).digest("hex");
        if (actual !== expected) throw new Error("SHA-256 verification failed");

        progress.report({ message: "Installing extension..." });
        const dest = path.join(os.tmpdir(), `${extName}-${process.pid}-${path.basename(vsixName)}`);
        fs.writeFileSync(dest, buf);
        try {
          await vscode.commands.executeCommand("workbench.extensions.installExtension", vscode.Uri.file(dest));
          didInstall = true;
        } finally {
          try {
            if (fs.existsSync(dest)) fs.unlinkSync(dest);
          } catch {}
        }
      }
    );

    if (didInstall) {
      setState({
        status: "installed",
        latest,
        message: `Installed v${latest} (reload window to activate).`,
      });
      const reload = await vscode.window.showInformationMessage(
        `${extName} v${latest} installed (SHA-256 verified). Reload window to activate.`,
        "Reload Window"
      );
      if (reload === "Reload Window") {
        await vscode.commands.executeCommand("workbench.action.reloadWindow");
      }
    }
  }

  async function runCheck(context, silent) {
    const current = (context && context.extension && context.extension.packageJSON && context.extension.packageJSON.version) || "0.0.0";
    let userInitiated = !silent;
    setState({ status: "checking", current, message: "Checking GitHub Releases..." });
    try {
      const fetchRelease = async (token) => {
        const res = await fetchWithTimeout(
          `https://api.github.com/repos/${repo}/releases/latest`,
          { headers: { Accept: "application/vnd.github+json", "User-Agent": `${extName}-updater/1.0` } },
          12000,
          token
        );
        return res.json();
      };

      const rel = silent
        ? await fetchRelease(null)
        : await vscode.window.withProgress(
            {
              location: vscode.ProgressLocation.Notification,
              title: `Checking ${extName} updates...`,
              cancellable: true,
            },
            (_progress, token) => fetchRelease(token)
          );

      const latest = String(rel.tag_name || "").replace(/^v/i, "");
      const htmlUrl = typeof rel.html_url === "string" ? rel.html_url : "";
      if (!latest || cmpSemver(latest, current) <= 0) {
        setState({
          status: "up_to_date",
          current,
          latest: latest || current,
          htmlUrl,
          message: `Up to date (v${current}).`,
        });
        if (!silent) vscode.window.showInformationMessage(`${extName} is up to date (v${current}).`);
        return state;
      }

      setState({
        status: "available",
        current,
        latest,
        htmlUrl,
        message: `Update available: v${current} -> v${latest}`,
      });

      const assets = Array.isArray(rel.assets) ? rel.assets : [];
      const vsix = assets.find((a) => typeof a.name === "string" && a.name.endsWith(".vsix"));
      const sums = assets.find((a) => a.name === "SHA256SUMS.txt");
      const choice = await vscode.window.showInformationMessage(
        `${extName} update available: v${current} → v${latest}`,
        ...(vsix && sums ? ["Install Update"] : []),
        "Open Release"
      );
      if (choice === "Open Release" && htmlUrl) {
        await vscode.env.openExternal(vscode.Uri.parse(requireHttpsUrl(htmlUrl)));
        return state;
      }
      if (choice !== "Install Update" || !vsix || !sums) return state;

      userInitiated = true;
      setState({
        status: "installing",
        current,
        latest,
        htmlUrl,
        message: `Updating to v${latest}...`,
      });
      await installVerifiedVsix(vsix.browser_download_url, vsix.name, sums.browser_download_url, latest);
      return state;
    } catch (err) {
      const msg = err && err.message ? err.message : String(err);
      setState({ status: "error", current, message: `Update check failed: ${msg}` });
      if (userInitiated) {
        vscode.window.showWarningMessage(`${extName} update check failed: ${msg}`);
      }
      return state;
    }
  }

  function checkAndPromptUpdate(context, silent) {
    if (inFlight) {
      if (!silent) {
        vscode.window.showInformationMessage(`${extName} update check is already in progress.`);
      }
      return inFlight;
    }
    inFlight = Promise.resolve()
      .then(() => runCheck(context, silent))
      .finally(() => {
        inFlight = null;
      });
    return inFlight;
  }

  return { state, checkAndPromptUpdate };
}

function resolveMcpCommand(rawCmd) {
  if (rawCmd && rawCmd !== "nbase-mcp") return rawCmd;
  if (process.platform === "win32") {
    const candidates = [
      process.env.LOCALAPPDATA ? path.join(process.env.LOCALAPPDATA, "nbase", "bin", "nbase-mcp.exe") : "",
      process.env.ProgramFiles ? path.join(process.env.ProgramFiles, "nbase", "bin", "nbase-mcp.exe") : "",
    ].filter(Boolean);
    for (const c of candidates) {
      if (fs.existsSync(c)) return c;
    }
  }
  return rawCmd || "nbase-mcp";
}

function getConfig() {
  const cfg = vscode.workspace.getConfiguration("nbase");
  const url = String(cfg.get("url", "http://127.0.0.1:1307")).replace(/\/+$/, "");
  const apiKey = String(cfg.get("apiKey", "")).trim();
  const mcpCommand = resolveMcpCommand(String(cfg.get("mcpCommand", "nbase-mcp")).trim() || "nbase-mcp");
  return { url, apiKey, mcpCommand };
}

function buildMcpArgs({ url, apiKey }) {
  const args = ["--url", url];
  if (apiKey) args.push("--api-key", apiKey);
  return args;
}

async function nbaseFetch(reqPath, body) {
  const { url, apiKey } = getConfig();
  const headers = { Accept: "application/json" };
  if (apiKey) headers.Authorization = `Bearer ${apiKey}`;
  const init = { method: body ? "POST" : "GET", headers };
  if (body) {
    headers["Content-Type"] = "application/json";
    init.body = JSON.stringify(body);
  }
  const res = await fetchWithTimeout(`${url}${reqPath}`, init, 8000, null);
  const text = await res.text();
  return text ? JSON.parse(text) : {};
}

function formatResults(data) {
  const rows = Array.isArray(data.results) ? data.results : [];
  if (rows.length === 0) return "No matching records found.";
  return rows
    .map((r, i) => {
      const score = typeof r.score === "number" ? r.score.toFixed(4) : r.distance?.toFixed(4) ?? "—";
      const snippet = (r.text || "").replace(/\s+/g, " ").slice(0, 180);
      return `${i + 1}. **#${r.id}** (score: \`${score}\`)\n   ${snippet || "_(no text)_"}`;
    })
    .join("\n");
}

function renderUpdateStatusBadge(status) {
  if (status === "up_to_date" || status === "installed") {
    return `<span style="background:#065f46;color:#6ee7b7;padding:1px 6px;border-radius:4px;font-size:9px;font-weight:700;">OK</span>`;
  }
  if (status === "available") {
    return `<span style="background:#78350f;color:#fcd34d;padding:1px 6px;border-radius:4px;font-size:9px;font-weight:700;">UPDATE</span>`;
  }
  if (status === "error") {
    return `<span style="background:#7f1d1d;color:#fca5a5;padding:1px 6px;border-radius:4px;font-size:9px;font-weight:700;">ERR</span>`;
  }
  if (status === "checking" || status === "installing") {
    return `<span style="background:#075985;color:#bae6fd;padding:1px 6px;border-radius:4px;font-size:9px;font-weight:700;">...</span>`;
  }
  return `<span style="border:1px solid var(--vscode-panel-border);padding:1px 6px;border-radius:4px;font-size:9px;opacity:.8;">IDLE</span>`;
}

function activate(context) {
  const pkgVersion = (context && context.extension && context.extension.packageJSON && context.extension.packageJSON.version) || "0.0.0";
  let refreshSidebar = null;
  const updater = createUpdater(UPDATE_REPO, EXT_NAME, () => {
    if (typeof refreshSidebar === "function") void refreshSidebar();
  });
  updater.state.current = pkgVersion;

  // 1. Register nbase-mcp with GitHub Copilot Agent Mode (VS Code 1.99+)
  if (vscode.lm && typeof vscode.lm.registerMcpServerDefinitionProvider === "function") {
    const provider = {
      provideMcpServerDefinitions() {
        const cfg = getConfig();
        return [new vscode.McpStdioServerDefinition("nbase", cfg.mcpCommand, buildMcpArgs(cfg))];
      },
    };
    context.subscriptions.push(
      vscode.lm.registerMcpServerDefinitionProvider("nbase.mcp", provider)
    );
  }

  // 2. Register @nbase chat participant for GitHub Copilot Chat
  if (vscode.chat && typeof vscode.chat.createChatParticipant === "function") {
    const participant = vscode.chat.createChatParticipant("nbase.chat", async (request, _chatCtx, stream) => {
      const cmd = request.command || "search";
      const prompt = (request.prompt || "").trim();
      try {
        if (cmd === "health") {
          const data = await nbaseFetch("/health");
          stream.markdown(`### nbase Health\n\`\`\`json\n${JSON.stringify(data, null, 2)}\n\`\`\``);
        } else if (cmd === "stats") {
          const data = await nbaseFetch("/stats");
          stream.markdown(`### nbase Stats\n\`\`\`json\n${JSON.stringify(data, null, 2)}\n\`\`\``);
        } else if (cmd === "recall") {
          if (!prompt) {
            stream.markdown("Usage: `@nbase /recall <query>`");
            return;
          }
          const data = await nbaseFetch("/api/search/text", {
            query: prompt,
            k: 5,
            filters: { kind: "agent_memory" },
            includeMetadata: true,
            includeText: true,
          });
          stream.markdown(`### Agent Memory Recall: "${prompt}"\n\n${formatResults(data)}`);
        } else {
          if (!prompt) {
            stream.markdown("Usage: `@nbase /search <query>` (or `/recall`, `/stats`, `/health`)");
            return;
          }
          const data = await nbaseFetch("/api/search/text", {
            query: prompt,
            k: 5,
            includeMetadata: true,
            includeText: true,
          });
          stream.markdown(`### BM25 Search: "${prompt}"\n\n${formatResults(data)}`);
        }
      } catch (err) {
        stream.markdown(`Failed to query nbase (${getConfig().url}): \`${err.message}\``);
      }
    });
    context.subscriptions.push(participant);
  }

  // 3. Status bar health indicator (auto-refreshes every 30s)
  const statusItem = vscode.window.createStatusBarItem(vscode.StatusBarAlignment.Right, 100);
  statusItem.command = "nbase.health";
  const updateStatus = async () => {
    try {
      await nbaseFetch("/health");
      statusItem.text = "$(database) nbase: ON";
      statusItem.tooltip = `Connected to ${getConfig().url}`;
      statusItem.color = undefined;
    } catch {
      statusItem.text = "$(database) nbase: OFF";
      statusItem.tooltip = `Unreachable: ${getConfig().url}`;
      statusItem.color = new vscode.ThemeColor("statusBarItem.warningForeground");
    }
  };
  statusItem.show();
  void updateStatus();
  const timer = setInterval(() => void updateStatus(), 30000);
  const startupUpdateTimer = setTimeout(() => void updater.checkAndPromptUpdate(context, true), 5000);
  context.subscriptions.push(
    statusItem,
    { dispose: () => clearInterval(timer) },
    { dispose: () => clearTimeout(startupUpdateTimer) }
  );

  // 3b. Activity Bar Sidebar Webview Panel
  context.subscriptions.push(
    vscode.window.registerWebviewViewProvider("nbase.panel", {
      resolveWebviewView(webviewView) {
        webviewView.webview.options = { enableScripts: true };
        const render = async () => {
          const cfg = getConfig();
          let online = false;
          let stats = {};
          try {
            stats = await nbaseFetch("/stats");
            online = true;
          } catch {}
          const vecs = online ? (stats.active_vectors ?? stats.count ?? 0) : "—";
          const dim = online ? (stats.dim ?? "—") : "—";
          const docs = online ? (stats.text_docs ?? 0) : "—";
          const badge = online
            ? `<span style="background:#065f46;color:#6ee7b7;padding:2px 8px;border-radius:4px;font-size:10px;font-weight:700;">RUNNING</span>`
            : `<span style="background:#7f1d1d;color:#fca5a5;padding:2px 8px;border-radius:4px;font-size:10px;font-weight:700;">OFFLINE</span>`;
          const busy = updater.state.status === "checking" || updater.state.status === "installing";
          const updBtnLabel = updater.state.status === "available"
            ? `Install v${escapeHtml(updater.state.latest)}`
            : (busy ? "Checking..." : "Check Update");
          webviewView.webview.html = `<!DOCTYPE html><html><body style="font-family:var(--vscode-font-family);padding:12px;color:var(--vscode-foreground);margin:0;">
            <div style="height:3px;background:linear-gradient(90deg,#0b3c78 75%,#dc2626 25%);margin:-12px -12px 12px -12px;"></div>
            <div style="display:flex;align-items:center;justify-content:space-between;margin-bottom:10px;">
              <div><b style="font-size:14px;">nbase Studio</b><div style="font-size:10px;opacity:.7;">${escapeHtml(cfg.url)}</div></div>${badge}
            </div>
            <div style="display:grid;grid-template-columns:1fr 1fr;gap:6px;margin-bottom:10px;">
              <div style="border:1px solid var(--vscode-panel-border);border-left:3px solid #0b3c78;border-radius:4px;padding:6px 8px;"><div style="font-size:9px;opacity:.7;">VECTORS</div><b style="font-size:15px;">${escapeHtml(vecs)}</b></div>
              <div style="border:1px solid var(--vscode-panel-border);border-left:3px solid #0b3c78;border-radius:4px;padding:6px 8px;"><div style="font-size:9px;opacity:.7;">DIM / DOCS</div><b style="font-size:15px;">${escapeHtml(dim)} / ${escapeHtml(docs)}</b></div>
            </div>
            <div style="display:flex;gap:4px;margin-bottom:8px;">
              <input id="q" placeholder="Recall Agent Memory..." style="flex:1;padding:5px;border:1px solid var(--vscode-input-border);background:var(--vscode-input-background);color:var(--vscode-input-foreground);border-radius:3px;font-size:11px;"/>
              <button onclick="vscode.postMessage({cmd:'recall',q:document.getElementById('q').value})" style="background:#0b3c78;color:#fff;border:none;border-radius:3px;padding:5px 8px;font-size:11px;cursor:pointer;">Go</button>
            </div>
            <div style="display:grid;grid-template-columns:1fr 1fr;gap:6px;margin-bottom:10px;">
              <button onclick="vscode.postMessage({cmd:'refresh'})" style="padding:6px;border:1px solid var(--vscode-button-border,var(--vscode-panel-border));background:var(--vscode-button-secondaryBackground);color:var(--vscode-button-secondaryForeground);border-radius:3px;font-size:11px;cursor:pointer;">Refresh</button>
              <button onclick="vscode.postMessage({cmd:'openStudio'})" style="padding:6px;border:none;background:#0b3c78;color:#fff;border-radius:3px;font-size:11px;cursor:pointer;">Open Studio</button>
              <button onclick="vscode.postMessage({cmd:'copyMcp'})" style="padding:6px;border:1px solid var(--vscode-panel-border);background:var(--vscode-button-secondaryBackground);color:var(--vscode-button-secondaryForeground);border-radius:3px;font-size:11px;cursor:pointer;">Copy .mcp.json</button>
              <button onclick="vscode.postMessage({cmd:'checkUpdate'})" ${busy ? "disabled" : ""} style="padding:6px;border:1px solid var(--vscode-panel-border);background:${updater.state.status === "available" ? "#0b3c78" : "var(--vscode-button-secondaryBackground)"};color:${updater.state.status === "available" ? "#fff" : "var(--vscode-button-secondaryForeground)"};border-radius:3px;font-size:11px;cursor:pointer;">${updBtnLabel}</button>
            </div>
            <div style="border:1px solid var(--vscode-panel-border);border-radius:4px;padding:7px 8px;font-size:11px;">
              <div style="display:flex;align-items:center;justify-content:space-between;margin-bottom:3px;">
                <span style="font-size:10px;opacity:.75;font-weight:700;">EXTENSION v${escapeHtml(updater.state.current)}</span>
                ${renderUpdateStatusBadge(updater.state.status)}
              </div>
              <div style="opacity:.85;word-break:break-word;">${escapeHtml(updater.state.message)}</div>
            </div>
            <script>const vscode = acquireVsCodeApi();</script>
          </body></html>`;
        };
        refreshSidebar = render;
        webviewView.onDidDispose(() => {
          if (refreshSidebar === render) refreshSidebar = null;
        });
        webviewView.webview.onDidReceiveMessage(async (msg) => {
          if (msg.cmd === "refresh") await render();
          else if (msg.cmd === "openStudio") vscode.commands.executeCommand("nbase.openStudio");
          else if (msg.cmd === "copyMcp") vscode.commands.executeCommand("nbase.copyMcpConfig");
          else if (msg.cmd === "checkUpdate") vscode.commands.executeCommand("nbase.checkUpdate");
          else if (msg.cmd === "recall" && msg.q) {
            try {
              const data = await nbaseFetch("/api/search/text", {
                query: msg.q, k: 5, filters: { kind: "agent_memory" }, includeMetadata: true, includeText: true,
              });
              const doc = await vscode.workspace.openTextDocument({
                language: "markdown", content: `# nbase Recall: ${msg.q}\n\n${formatResults(data)}\n`,
              });
              await vscode.window.showTextDocument(doc, { preview: true });
            } catch (err) {
              vscode.window.showErrorMessage(`nbase recall failed: ${err.message}`);
            }
          }
        });
        void render();
      },
    })
  );

  // 4. Utility commands
  context.subscriptions.push(
    vscode.commands.registerCommand("nbase.openStudio", () => {
      vscode.env.openExternal(vscode.Uri.parse(getConfig().url));
    }),
    vscode.commands.registerCommand("nbase.health", async () => {
      try {
        const data = await nbaseFetch("/health");
        await updateStatus();
        vscode.window.showInformationMessage(`nbase OK (${getConfig().url}): ${JSON.stringify(data)}`);
      } catch (err) {
        await updateStatus();
        vscode.window.showErrorMessage(`nbase unreachable (${getConfig().url}): ${err.message}`);
      }
    }),
    vscode.commands.registerCommand("nbase.recall", async () => {
      const query = await vscode.window.showInputBox({
        prompt: "Recall Agent Memory from nbase",
        placeHolder: "e.g. architecture decision, user preference...",
      });
      if (!query) return;
      try {
        const data = await nbaseFetch("/api/search/text", {
          query,
          k: 5,
          filters: { kind: "agent_memory" },
          includeMetadata: true,
          includeText: true,
        });
        const doc = await vscode.workspace.openTextDocument({
          language: "markdown",
          content: `# nbase Recall: ${query}\n\n${formatResults(data)}\n`,
        });
        await vscode.window.showTextDocument(doc, { preview: true });
      } catch (err) {
        vscode.window.showErrorMessage(`nbase recall failed: ${err.message}`);
      }
    }),
    vscode.commands.registerCommand("nbase.checkUpdate", () => updater.checkAndPromptUpdate(context, false)),
    vscode.commands.registerCommand("nbase.copyMcpConfig", async () => {
      const cfg = getConfig();
      const snippet = JSON.stringify(
        { mcpServers: { nbase: { command: cfg.mcpCommand, args: buildMcpArgs(cfg) } } },
        null,
        2
      );
      await vscode.env.clipboard.writeText(snippet);
      vscode.window.showInformationMessage("Copied nbase mcp.json snippet to clipboard.");
    })
  );
}

function deactivate() {}

module.exports = {
  activate,
  deactivate,
  _internals: { cmpSemver, escapeHtml, requireHttpsUrl, createUpdater },
};
