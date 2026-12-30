import * as vscode from "vscode";
import { isAbsolute, join } from "node:path";
import {
  LanguageClient,
  type LanguageClientOptions,
  type ServerOptions,
} from "vscode-languageclient/node";

let client: LanguageClient | undefined;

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
    initializationOptions: {
      completion: {
        addParentheses: vscode.workspace
          .getConfiguration("kirby")
          .get<boolean>("completion.addParentheses", false),
      },
      codeAction: { renameAfterExtract: true },
    },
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

  // The server sends this with an edit that adds a name it had to guess
  const renameAt = vscode.commands.registerCommand(
    "kirby.renameAt",
    (uri: string, position: { line: number; character: number }) =>
      vscode.commands.executeCommand("editor.action.rename", [
        vscode.Uri.parse(uri),
        new vscode.Position(position.line, position.character),
      ]),
  );

  const restartOnNewSettings = vscode.workspace.onDidChangeConfiguration(
    async (event) => {
      if (
        event.affectsConfiguration("kirby.executablePath") ||
        event.affectsConfiguration("kirby.completion")
      ) {
        await stopLanguageServer();
        await startLanguageServer();
      }
    },
  );

  context.subscriptions.push(runCommand, renameAt, restartOnNewSettings);

  return startLanguageServer();
}

export function deactivate() {
  return stopLanguageServer();
}
