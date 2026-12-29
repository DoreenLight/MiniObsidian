import { build } from "esbuild";
import fs from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const outDir = path.resolve(__dirname, "../resources/editor");
const fontsOutDir = path.join(outDir, "fonts");

fs.mkdirSync(fontsOutDir, { recursive: true });

await build({
  entryPoints: [path.join(__dirname, "src/main.js")],
  bundle: true,
  minify: true,
  format: "iife",
  platform: "browser",
  target: ["chrome122"],
  outfile: path.join(outDir, "editor.bundle.js"),
  logLevel: "info"
});

const stylesCss = fs.readFileSync(path.join(__dirname, "src/styles.css"), "utf8");
const katexCssPath = path.join(__dirname, "node_modules/katex/dist/katex.min.css");
const hljsCssPath = path.join(__dirname, "node_modules/highlight.js/styles/github.min.css");
const katexCss = fs.existsSync(katexCssPath) ? fs.readFileSync(katexCssPath, "utf8") : "";
const hljsCss = fs.existsSync(hljsCssPath) ? fs.readFileSync(hljsCssPath, "utf8") : "";

fs.writeFileSync(
  path.join(outDir, "editor.bundle.css"),
  [katexCss, hljsCss, stylesCss].join("\n\n"),
  "utf8"
);

fs.copyFileSync(path.join(__dirname, "src/index.html"), path.join(outDir, "index.html"));

const katexFontsDir = path.join(__dirname, "node_modules/katex/dist/fonts");
const copiedFonts = [];
if (fs.existsSync(katexFontsDir)) {
  for (const name of fs.readdirSync(katexFontsDir)) {
    if (name.endsWith(".woff2")) {
      fs.copyFileSync(path.join(katexFontsDir, name), path.join(fontsOutDir, name));
      copiedFonts.push(name);
    }
  }
}

const qrcLines = [
  "<RCC>",
  '    <qresource prefix="/editor">',
  '        <file alias="index.html">editor/index.html</file>',
  '        <file alias="editor.bundle.js">editor/editor.bundle.js</file>',
  '        <file alias="editor.bundle.css">editor/editor.bundle.css</file>'
];
for (const fontName of copiedFonts.sort()) {
  qrcLines.push(`        <file alias="fonts/${fontName}">editor/fonts/${fontName}</file>`);
}
qrcLines.push("    </qresource>", "</RCC>", "");

fs.writeFileSync(path.resolve(__dirname, "../resources/editor.qrc"), qrcLines.join("\n"), "utf8");
console.log(`Built offline editor bundle + editor.qrc (${copiedFonts.length} KaTeX woff2 fonts).`);
