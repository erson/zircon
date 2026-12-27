import { readdirSync, readFileSync, writeFileSync } from "node:fs";
import { gzipSync } from "node:zlib";

for (const name of readdirSync("dist", { recursive: true })) {
  if (!/\.(js|css|txt)$/.test(name)) continue;
  const input = readFileSync("dist/" + name);
  const compressed = gzipSync(input);
  if (compressed.length < input.length)
    writeFileSync("dist/" + name + ".gz", compressed);
}
