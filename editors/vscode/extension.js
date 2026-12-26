"use strict";

const fs = require("fs");
const path = require("path");
const vscode = require("vscode");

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

async function nbaseFetch(path, body) {
  const { url, apiKey } = getConfig();
  const headers = { Accept: "application/json" };
  if (apiKey) headers.Authorization = `Bearer ${apiKey}`;
  const init = { method: body ? "POST" : "GET", headers };
  if (body) {
    headers["Content-Type"] = "application/json";
    init.body = JSON.stringify(body);
  }
  const res = await fetch(`${url}${path}`, init);
  const text = await res.text();
  if (!res.ok) {
    throw new Error(`HTTP ${res.status}: ${text || res.statusText}`);
  }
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

function activate(context) {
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
  context.subscriptions.push(statusItem, { dispose: () => clearInterval(timer) });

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

module.exports = { activate, deactivate };
