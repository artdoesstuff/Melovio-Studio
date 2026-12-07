const vscode = require("vscode");
const { execFile } = require("child_process");
const path = require("path");

const BUILTINS = [
  ["time", "Seconds elapsed inside the active shot."],
  ["global_time", "Global timeline timestamp in seconds."],
  ["duration", "Active shot duration in seconds."],
  ["frame", "Zero-based frame index."],
  ["width", "Canvas width in pixels."],
  ["height", "Canvas height in pixels."],
  ["audio_level", "Normalized RMS loudness [0..1]."],
  ["bass", "Normalized low-pass bass energy (<150 Hz) [0..1]."],
  ["audio_mid", "Normalized mid-band energy (150-2000 Hz) [0..1]."],
  ["audio_high", "Normalized high-band energy (>2000 Hz) [0..1]."],
  ["beat", "Decaying onset beat pulse [0..1]."],
  ["pi", "3.141592653589793."]
];

const EASINGS = [
  "linear", "sine_in", "sine_out", "sine_inout",
  "quad_in", "quad_out", "quad_inout",
  "cubic_in", "cubic_out", "cubic_inout",
  "quint_in", "quint_out", "quint_inout",
  "back_out", "back_inout", "elastic_out", "bounce_out"
];

function checkDocument(doc, collection) {
  if (!doc || doc.languageId !== "masl" || doc.isUntitled) return;
  const cfg = vscode.workspace.getConfiguration("masl");
  const bin = cfg.get("exporterPath", "masl_export");
  const cwd = path.dirname(doc.fileName);

  execFile(bin, ["--check", "--json", doc.fileName], { cwd }, (err, stdout, stderr) => {
    const raw = (stdout || stderr || "").trim();
    if (!raw) {
      if (!err) collection.delete(doc.uri);
      return;
    }
    try {
      const res = JSON.parse(raw);
      if (res.ok) {
        collection.delete(doc.uri);
      } else {
        const ln = Math.max(0, (res.line || 1) - 1);
        const lineText = ln < doc.lineCount ? doc.lineAt(ln).text : "";
        const range = new vscode.Range(ln, 0, ln, Math.max(1, lineText.length));
        const diag = new vscode.Diagnostic(range, res.message || "MASL compile error", vscode.DiagnosticSeverity.Error);
        collection.set(doc.uri, [diag]);
      }
    } catch (_) {
      // Ignore non-JSON failure when masl_export is not installed on PATH
    }
  });
}

function activate(context) {
  const collection = vscode.languages.createDiagnosticCollection("masl");
  context.subscriptions.push(collection);

  if (vscode.window.activeTextEditor) {
    checkDocument(vscode.window.activeTextEditor.document, collection);
  }
  context.subscriptions.push(
    vscode.workspace.onDidOpenTextDocument((doc) => checkDocument(doc, collection)),
    vscode.workspace.onDidSaveTextDocument((doc) => checkDocument(doc, collection)),
    vscode.workspace.onDidCloseTextDocument((doc) => collection.delete(doc.uri))
  );

  context.subscriptions.push(
    vscode.languages.registerCompletionItemProvider("masl", {
      provideCompletionItems() {
        const items = [];
        for (const [name, desc] of BUILTINS) {
          const it = new vscode.CompletionItem(name, vscode.CompletionItemKind.Variable);
          it.detail = desc;
          items.push(it);
        }
        for (const e of EASINGS) {
          const it = new vscode.CompletionItem(e, vscode.CompletionItemKind.EnumMember);
          it.detail = "MASL easing curve";
          items.push(it);
        }
        return items;
      }
    }),
    vscode.languages.registerHoverProvider("masl", {
      provideHover(doc, pos) {
        const range = doc.getWordRangeAtPosition(pos);
        if (!range) return null;
        const word = doc.getText(range);
        const found = BUILTINS.find(([n]) => n === word);
        if (found) return new vscode.Hover(`**${found[0]}**: ${found[1]}`);
        if (EASINGS.includes(word)) return new vscode.Hover(`**${word}**: MASL easing curve`);
        return null;
      }
    })
  );
}

function deactivate() {}

module.exports = { activate, deactivate };
