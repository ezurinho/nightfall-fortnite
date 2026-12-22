// Print the CHANGELOG section for a version as release notes.
// Usage: node tools/release-notes.mjs 1.68 [--title]
import { readFileSync } from "node:fs";

const version = process.argv[2];
const wantTitle = process.argv.includes("--title");
if (!version) {
  console.error("usage: node tools/release-notes.mjs <version> [--title]");
  process.exit(1);
}
const text = readFileSync("CHANGELOG.md", "utf8");
const lines = text.split(/\r?\n/);
const start = lines.findIndex((line) => line.startsWith("## " + version + " ") || line === "## " + version);
if (start < 0) {
  console.error("no CHANGELOG section for " + version);
  process.exit(1);
}
const heading = lines[start].slice(3).trim();
if (wantTitle) {
  console.log("nightfall " + heading);
  process.exit(0);
}
let end = lines.length;
for (let i = start + 1; i < lines.length; i++) {
  if (lines[i].startsWith("## ")) {
    end = i;
    break;
  }
}
console.log(lines.slice(start + 1, end).join("\n").trim());
