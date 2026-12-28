#!/usr/bin/env node
const {spawn} = require("node:child_process");
const path = require("node:path");
const fs = require("node:fs");
const target = (process.platform === "darwin" ? "macos" : process.platform) + "-" + process.arch;
const binary = path.join(__dirname, target, "zircon");
if (!fs.existsSync(binary)) {
  console.error("No Zircon binary for " + target);
  process.exit(1);
}
try {
  fs.accessSync(binary, fs.constants.X_OK);
} catch {
  fs.chmodSync(binary, 0o755);
}
const child = spawn(binary, process.argv.slice(2), {stdio: "inherit"});
for (const signal of ["SIGINT", "SIGTERM", "SIGHUP"]) {
  process.on(signal, () => child.kill(signal));
}
child.on("error", error => {
  console.error(error.message);
  process.exitCode = 1;
});
child.on("exit", code => { process.exitCode = code ?? 1; });
