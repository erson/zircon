const byId = id => document.getElementById(id);
const screenText = byId("session");
const sessions = [
  screenText.textContent,
  "$ zircon preview examples --no-open\nStatic · examples/dist\nZircon   http://127.0.0.1:52195\n  Root   examples/dist\n  Workers   1\n  Live reload enabled",
  "$ zircon doctor examples/dist\nZircon Doctor   3 files   3 valid links   0 broken\n1208 bytes, estimated compressed 1208 bytes, savings 0 bytes"
];
let active = 0, timer;
const buttons = document.querySelectorAll("[aria-pressed]");
function display(index, replay = false) {
  clearInterval(timer);
  active = index;
  buttons.forEach((button, i) => button.setAttribute("aria-pressed", String(i === index)));
  const lines = sessions[index].split("\n");
  if (!replay || matchMedia("(prefers-reduced-motion: reduce)").matches) {
    screenText.textContent = sessions[index];
    return;
  }
  screenText.textContent = lines.shift();
  timer = setInterval(() => {
    screenText.textContent += "\n" + lines.shift();
    if (!lines.length) clearInterval(timer);
  }, 340);
}
buttons.forEach((button, i) => button.onclick = () => display(i));
byId("replay").onclick = () => display(active, true);
byId("copy").onclick = async () => {
  const code = document.querySelector("#copy code");
  try {
    await navigator.clipboard.writeText(code.textContent);
    byId("notice").textContent = "Copied. Paste in a terminal to build Zircon.";
  } catch {
    getSelection().selectAllChildren(code);
    byId("notice").textContent = "Command selected. Press Ctrl+C or ⌘C to copy.";
  }
};

// Local previews work offline. Only enable links to published release assets.
if (location.hostname === "erson.github.io") {
  fetch("https://api.github.com/repos/erson/zircon/releases/latest")
    .then(response => response.ok ? response.json() : null)
    .then(release => {
      if (!release || !/^v\d+\.\d+\.\d+$/.test(release.tag_name)) return;
      const tag = release.tag_name;
      const code = document.querySelector("#copy code");
      code.textContent = code.textContent.replace("git clone ", "git clone -b " + tag + " ");
      byId("notice").textContent = "Build " + tag + " · macOS and Linux";
      for (const row of document.querySelectorAll("[data-id]")) {
        const file = "zircon-" + tag + "-" + row.dataset.id + ".tar.gz";
        if (!release.assets.some(asset => asset.name === file)) continue;
        const link = document.createElement("a");
        link.href = "https://github.com/erson/zircon/releases/download/" + tag + "/" + file;
        link.textContent = "Download ↗";
        row.classList.add("available");
        row.append(link);
        byId("release").textContent = "Zircon " + tag + " · tar.gz archives";
      }
    }).catch(() => {});
}

const crystal = byId("crystal");
const motion = matchMedia("(prefers-reduced-motion: reduce)");
function rotate(running) {
  crystal.classList.toggle("running", running);
  const action = running ? "Pause" : "Rotate";
  crystal.title = action + " crystal";
  crystal.setAttribute("aria-label", crystal.title);
  byId("motion").textContent = (running ? "Ⅱ " : "↻ ") + action;
}
crystal.hidden = false;
rotate(!motion.matches);
motion.addEventListener("change", () => rotate(!motion.matches));
crystal.onclick = () => rotate(!crystal.classList.contains("running"));
