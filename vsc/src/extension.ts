import * as vscode from "vscode";
import { readFileSync, existsSync } from "node:fs";
import { isAbsolute, join } from "node:path";
import {
  LanguageClient,
  type LanguageClientOptions,
  type ServerOptions,
} from "vscode-languageclient/node";

let client: LanguageClient | undefined;

const hoverCache = new Map<string, string | null>();

function shellQuote(value: string) {
  return `"${value.replace(/(["$`\\])/g, "\\$1")}"`;
}

/** The configured krb path. A relative path is resolved against the folder. */
function executablePath(folder: vscode.WorkspaceFolder | undefined) {
  const configured = vscode.workspace
    .getConfiguration("kirby")
    .get<string>("executablePath", "/usr/local/bin/krb");

  return isAbsolute(configured) || !folder
    ? configured
    : join(folder.uri.fsPath, configured);
}

async function startLanguageServer() {
  const folder = vscode.workspace.workspaceFolders?.[0];
  const serverOptions: ServerOptions = {
    command: executablePath(folder),
    args: ["lsp", "--stdio"],
    options: folder ? { cwd: folder.uri.fsPath } : {},
  };
  const clientOptions: LanguageClientOptions = {
    documentSelector: [
      { scheme: "file", language: "kirby" },
      { scheme: "untitled", language: "kirby" },
    ],
  };

  client = new LanguageClient(
    "kirby",
    "Kirby Language Server",
    serverOptions,
    clientOptions,
  );

  try {
    await client.start();
  } catch (error) {
    client = undefined;
    await vscode.window.showErrorMessage(
      `Could not start the Kirby language server: ${error instanceof Error ? error.message : error}. Check the kirby.executablePath setting.`,
    );
  }
}

async function stopLanguageServer() {
  const stopping = client;
  client = undefined;

  await stopping?.stop();
}

export function activate(context: vscode.ExtensionContext) {
  const EXT_ROOT = context.extensionPath;

  const hoverProvider = vscode.languages.registerHoverProvider("kirby", {
    provideHover(doc, position) {
      const wordRange = doc.getWordRangeAtPosition(position);

      if (!wordRange) {
        return;
      }

      const currentWord = doc.getText(wordRange);

      if (hoverCache.has(currentWord)) {
        const cached = hoverCache.get(currentWord);

        return cached
          ? new vscode.Hover(new vscode.MarkdownString(cached))
          : undefined;
      }

      const hoverFilePath = join(EXT_ROOT, "hovers", `${currentWord}.md`);

      if (!existsSync(hoverFilePath)) {
        hoverCache.set(currentWord, null);

        return;
      }

      const hoverText = readFileSync(hoverFilePath, "utf8");
      hoverCache.set(currentWord, hoverText);

      return new vscode.Hover(new vscode.MarkdownString(hoverText));
    },
  });

  const runCommand = vscode.commands.registerCommand("kirby.run", () => {
    const editor = vscode.window.activeTextEditor;
    if (!editor) return;

    const document = editor.document;
    const workspaceFolder = vscode.workspace.getWorkspaceFolder(document.uri);

    const executable = executablePath(workspaceFolder);

    const terminalOptions: vscode.TerminalOptions = { name: "Kirby" };

    if (workspaceFolder) {
      terminalOptions.cwd = workspaceFolder.uri;
    }

    const terminal = vscode.window.createTerminal(terminalOptions);
    terminal.show();

    terminal.sendText(
      `${shellQuote(executable)} run ${shellQuote(document.uri.fsPath)}`,
    );
  });

  const restartOnNewPath = vscode.workspace.onDidChangeConfiguration(
    async (event) => {
      if (event.affectsConfiguration("kirby.executablePath")) {
        await stopLanguageServer();
        await startLanguageServer();
      }
    },
  );

  context.subscriptions.push(hoverProvider, runCommand, restartOnNewPath);

  return startLanguageServer();
}

export function deactivate() {
  return stopLanguageServer();
}
