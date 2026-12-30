"use strict";

const assert = require("assert");
const crypto = require("crypto");
const Module = require("module");
const path = require("path");

function makeMockVscode(options) {
  const opts = options || {};
  const events = [];
  let progressActive = false;
  let progressActiveDuringReloadPrompt = false;
  const commands = [];

  const mock = {
    ProgressLocation: { Notification: 15 },
    StatusBarAlignment: { Right: 2 },
    ThemeColor: function ThemeColor(id) {
      this.id = id;
    },
    Uri: {
      file(p) {
        return { scheme: "file", fsPath: p };
      },
      parse(u) {
        return { scheme: "https", toString: () => u };
      },
    },
    window: {
      async withProgress(progOpts, task) {
        events.push(`withProgress:start:${progOpts.title}`);
        progressActive = true;
        try {
          const token = {
            isCancellationRequested: false,
            onCancellationRequested() {
              return { dispose() {} };
            },
          };
          return await task({ report(item) { events.push(`progress:${item && item.message}`); } }, token);
        } finally {
          progressActive = false;
          events.push(`withProgress:end:${progOpts.title}`);
        }
      },
      async showInformationMessage(msg, ...buttons) {
        events.push(`info:${msg}`);
        if (String(msg).includes("Reload window to activate")) {
          if (progressActive) progressActiveDuringReloadPrompt = true;
          return opts.reloadChoice || undefined;
        }
        if (String(msg).includes("update available")) {
          return opts.updateChoice || undefined;
        }
        return buttons[0];
      },
      async showWarningMessage(msg) {
        events.push(`warn:${msg}`);
      },
    },
    commands: {
      async executeCommand(cmd, arg) {
        commands.push({ cmd, arg });
      },
    },
    env: {
      async openExternal() {},
    },
    _state() {
      return { events, commands, progressActiveDuringReloadPrompt };
    },
  };
  return mock;
}

function loadExtensionWithMock(vscodeMock) {
  const origLoad = Module._load;
  Module._load = function (request, parent, isMain) {
    if (request === "vscode") return vscodeMock;
    return origLoad.apply(this, arguments);
  };
  try {
    const extPath = path.join(__dirname, "..", "editors", "vscode", "extension.js");
    delete require.cache[require.resolve(extPath)];
    return require(extPath);
  } finally {
    Module._load = origLoad;
  }
}

(async () => {
  /* 1. Verify Reload prompt happens AFTER withProgress closes (no hanging spinner) */
  {
    const mock = makeMockVscode({ updateChoice: "Install Update" });
    const ext = loadExtensionWithMock(mock);
    const { cmpSemver, createUpdater } = ext._internals;

    assert.strictEqual(cmpSemver("1.35.54", "1.35.53"), 1);
    assert.strictEqual(cmpSemver("v1.35.53", "1.35.53"), 0);
    assert.strictEqual(cmpSemver("1.35.53-rc.1", "1.35.53"), 0);

    const vsixBuf = Buffer.from("fake-vsix-payload");
    const sha = crypto.createHash("sha256").update(vsixBuf).digest("hex");

    const origFetch = global.fetch;
    global.fetch = async (url) => {
      if (String(url).includes("/releases/latest")) {
        return {
          ok: true,
          status: 200,
          async json() {
            return {
              tag_name: "v1.35.54",
              html_url: "https://github.com/N2FlowJS/nbase/releases/tag/v1.35.54",
              assets: [
                { name: "nbase-copilot-1.35.54.vsix", browser_download_url: "https://example.com/nbase.vsix" },
                { name: "SHA256SUMS.txt", browser_download_url: "https://example.com/SHA256SUMS.txt" },
              ],
            };
          },
        };
      }
      if (String(url).includes("SHA256SUMS.txt")) {
        return { ok: true, status: 200, async text() { return `${sha}  nbase-copilot-1.35.54.vsix\n`; } };
      }
      return { ok: true, status: 200, async arrayBuffer() { return vsixBuf; } };
    };

    try {
      const states = [];
      const updater = createUpdater("N2FlowJS/nbase", "nbase-copilot", (s) => states.push(s.status));
      await updater.checkAndPromptUpdate({ extension: { packageJSON: { version: "1.35.53" } } }, false);

      const st = mock._state();
      assert.strictEqual(st.progressActiveDuringReloadPrompt, false, "Reload prompt must wait until withProgress finishes");
      assert.strictEqual(updater.state.status, "installed");
      assert.ok(states.includes("checking") && states.includes("available") && states.includes("installing") && states.includes("installed"));
      assert.strictEqual(st.commands.some((c) => c.cmd === "workbench.extensions.installExtension"), true);
    } finally {
      global.fetch = origFetch;
    }
  }

  /* 2. Verify download HTTP error surfaces warning even if started silently and frees in-flight lock */
  {
    const mock = makeMockVscode({ updateChoice: "Install Update" });
    const ext = loadExtensionWithMock(mock);
    const { createUpdater } = ext._internals;
    const origFetch = global.fetch;
    global.fetch = async (url) => {
      if (String(url).includes("/releases/latest")) {
        return {
          ok: true,
          status: 200,
          async json() {
            return {
              tag_name: "v1.35.54",
              html_url: "https://github.com/N2FlowJS/nbase/releases/tag/v1.35.54",
              assets: [
                { name: "nbase-copilot-1.35.54.vsix", browser_download_url: "https://example.com/nbase.vsix" },
                { name: "SHA256SUMS.txt", browser_download_url: "https://example.com/SHA256SUMS.txt" },
              ],
            };
          },
        };
      }
      return { ok: false, status: 502 };
    };

    try {
      const updater = createUpdater("N2FlowJS/nbase", "nbase-copilot");
      await updater.checkAndPromptUpdate({ extension: { packageJSON: { version: "1.35.53" } } }, true);
      assert.strictEqual(updater.state.status, "error");
      const st = mock._state();
      assert.ok(st.events.some((e) => e.startsWith("warn:nbase-copilot update check failed: HTTP 502")));
      /* Re-run after error confirms in-flight lock cleared cleanly */
      await updater.checkAndPromptUpdate({ extension: { packageJSON: { version: "1.35.53" } } }, true);
      assert.strictEqual(updater.state.status, "error");
    } finally {
      global.fetch = origFetch;
    }
  }

  console.log("nbase vscode extension updater test passed");
})();
