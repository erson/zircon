const vscode = require("vscode");

exports.activate = context => {
  for (const command of ["preview", "doctor"]) {
    context.subscriptions.push(vscode.commands.registerCommand("zircon." + command, async () => {
      const doctor = command === "doctor";
      const folders = await vscode.window.showOpenDialog({
        canSelectFolders: true, canSelectFiles: false, canSelectMany: false,
        openLabel: doctor ? "Inspect public output" : "Preview built project"
      });
      if (!folders) return;
      const task = new vscode.Task(
        { type: "zircon", command }, vscode.TaskScope.Workspace, command, "Zircon",
        new vscode.ProcessExecution("zircon", [command, folders[0].fsPath])
      );
      await vscode.tasks.executeTask(task);
    }));
  }
};
