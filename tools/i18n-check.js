#!/usr/bin/env node
// Checks the plugin's language files (lang/<code>.json, { "English text": "translation" }):
//   - every language has the same texts, none empty, the {0} {1} ... placeholders match the English text
//   - every text the plugin sends to MXB-UI is in the files (found in the source: labels, notes, tooltips, options, module
//     titles ...) plus the composed ones listed in tools/i18n-required.json (one entry per text built from pieces at run time)
//   - texts that appear in the files but nowhere in the source / required list are reported as unused (warning)
// Usage: node tools/i18n-check.js        Exit code 1 on a missing text, a wrong placeholder or an empty translation.
"use strict";
const fs = require("fs"), path = require("path");
const root = path.resolve(__dirname, "..");
const read = (f) => fs.readFileSync(path.join(root, f), "utf8");
const langDir = path.join(root, "lang");
const langs = fs.readdirSync(langDir).filter((f) => /^[a-z-]+\.json$/.test(f)).map((f) => f.slice(0, -5)).sort();
const data = {}; langs.forEach((l) => { data[l] = JSON.parse(read("lang/" + l + ".json")); });
const ph = (s) => (s.match(/\{\d\}/g) || []).sort().join("");
let errors = 0, warns = 0;
const err = (m) => { errors++; console.log("ERROR " + m); };
const warn = (m) => { warns++; console.log("warn  " + m); };

// 1) same texts in every language, placeholders, empty values
const all = new Set(); langs.forEach((l) => Object.keys(data[l]).forEach((k) => all.add(k)));
langs.forEach((l) => {
  all.forEach((k) => { if (!(k in data[l])) err(l + ": missing translation of " + JSON.stringify(k)); });
  Object.keys(data[l]).forEach((k) => {
    const v = data[l][k];
    if (typeof v !== "string" || !v.trim()) { err(l + ": empty translation of " + JSON.stringify(k)); return; }
    if (ph(k) !== ph(v)) err(l + ": placeholders differ in " + JSON.stringify(k) + " -> " + JSON.stringify(v));
    if (v === k && k.length > 25) warn(l + ": not translated (same as English): " + JSON.stringify(k.slice(0, 60)));
  });
});

// 2) the texts the source sends
const need = new Map();   // text -> where
const add = (t, w) => { if (t && t !== "pending" && !/: $/.test(t) && (/[A-Za-z]{2}/.test(t) || /\{\d\}/.test(t)) && !need.has(t)) need.set(t, w); };
const unesc = (s) => s.replace(/\\"/g, '"').replace(/\\\\/g, "\\").replace(/\\n/g, "\n").replace(/\\xc2\\xb7/g, "\u00b7");
const lit = (s) => (s.match(/"(?:[^"\\]|\\.)*"/g) || []).map((x) => unesc(x.slice(1, -1))).join("");
if (fs.existsSync(path.join(root, "src/tracktalk.cpp"))) {   // MXB TrackTalk
  const cpp = read("src/tracktalk.cpp");
  for (const m of cpp.matchAll(/\\"(label|text|tooltip)\\":\\"(.*?)\\"/g)) if (!/^%s$|^" ?\+|^"$/.test(m[2]) && !/"\s*\+|\+\s*"/.test(m[2])) add(unesc(m[2]).replace(/\\n/g, "\n"), "tracktalk.cpp " + m[1]);
  for (const m of cpp.matchAll(/\\"options\\":\[((?:\\"|[^\]])*)\]/g)) for (const o of m[1].matchAll(/\\"([^\\]*)\\"/g)) add(o[1], "tracktalk.cpp option");
  const js = read("web/voice.js");
  for (const m of js.matchAll(/status\(((?:[^()]|\([^()]*\))*)\)/g)) for (const s of m[1].matchAll(/"((?:[^"\\]|\\.)*)"/g)) add(s[1], "voice.js status");
  const ov = read("src/overlay.h");
  for (const m of ov.matchAll(/k\.badge = ("[^"]*")/g)) add(lit(m[1]), "overlay.h badge");
  for (const m of ov.matchAll(/kModes\[\] = \{([^}]*)\}/g)) lit(m[1]).split("\n"), (m[1].match(/"[^"]*"/g) || []).forEach((x) => add(x.slice(1, -1), "overlay.h mode"));
} else if (fs.existsSync(path.join(root, "src/ui.cpp"))) {   // MXB Runtime Fixes
  const ui = read("src/ui.cpp");
  for (const m of ui.matchAll(/(?:note|heading)\(j,\s*((?:"(?:[^"\\]|\\.)*"\s*)+)\)/g)) add(lit(m[1]), "ui.cpp note/heading");
  for (const m of ui.matchAll(/\\"label\\":\\"([A-Z][^"\\]*)\\"/g)) add(m[1], "ui.cpp page label");
  const pl = read("src/plugin.cpp");
  for (const m of pl.matchAll(/\{"([a-z_0-9]+)",\s*"((?:[^"\\]|\\.)*)",\s*"((?:[^"\\]|\\.)*)"/g)) { add(unesc(m[2]), "plugin.cpp title " + m[1]); add(unesc(m[3]), "plugin.cpp about " + m[1]); }
}
const reqFile = path.join(__dirname, "i18n-required.json");
if (fs.existsSync(reqFile)) JSON.parse(fs.readFileSync(reqFile, "utf8")).forEach((t) => add(t, "i18n-required.json"));
need.forEach((where, t) => { langs.forEach((l) => { if (!(t in data[l])) err(l + ": text from " + where + " has no entry: " + JSON.stringify(t.slice(0, 90))); }); });
all.forEach((k) => { if (!need.has(k)) warn("unused (not found in the source / required list): " + JSON.stringify(k.slice(0, 70))); });

console.log(langs.length + " languages (" + langs.join(", ") + "), " + all.size + " texts, " + need.size + " required, " + errors + " errors, " + warns + " warnings");
process.exit(errors ? 1 : 0);
