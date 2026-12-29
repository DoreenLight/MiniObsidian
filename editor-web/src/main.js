import { EditorState, RangeSetBuilder, StateEffect, StateField } from "@codemirror/state";
import {
  Decoration,
  EditorView,
  ViewPlugin,
  WidgetType,
  drawSelection,
  highlightActiveLine,
  keymap
} from "@codemirror/view";
import { defaultKeymap, history, historyKeymap, indentWithTab } from "@codemirror/commands";
import { foldGutter, indentOnInput } from "@codemirror/language";
import { markdown } from "@codemirror/lang-markdown";
import { openSearchPanel, search, searchKeymap } from "@codemirror/search";
import hljs from "highlight.js";
import katex from "katex";
import mermaid from "mermaid";

let host = null;
let view = null;
let currentMode = "live";
let currentRelPath = "";
let currentTitle = "";
let currentContent = "";
let currentZoom = 1.0;
let knownTitles = new Set();
let completionItems = [];
let headingCache = {};
let isComposing = false;
let suppressEmit = false;
let lightboxScale = 1;

// [[ completion state
let compVisible = false;
let compActiveIdx = 0;
let compAnchorStart = 0;
let compAnchorEnd = 0;
let compEntries = []; // { label, insert }
let pendingHeadingTarget = "";

// Hover preview state
let hoverTimer = null;
let hoverTarget = "";
let hoverPos = { x: 0, y: 0 };

// Embed cache (.base tables & note transclusions)
const embedCache = new Map();
const embedRequestedKeys = new Set();

mermaid.initialize({ startOnLoad: false, securityLevel: "strict" });

const setEmbedRefreshEffect = StateEffect.define();
const setFlashLineEffect = StateEffect.define();
const flashLineField = StateField.define({
  create: () => Decoration.none,
  update(value, tr) {
    for (const e of tr.effects) {
      if (e.is(setFlashLineEffect)) {
        return e.value;
      }
    }
    return value.map(tr.changes);
  },
  provide: (f) => EditorView.decorations.from(f)
});

function escapeHtml(str) {
  return String(str)
    .replace(/&/g, "&amp;")
    .replace(/</g, "&lt;")
    .replace(/>/g, "&gt;")
    .replace(/"/g, "&quot;");
}

function normalizeTitleKey(raw) {
  return String(raw || "").trim().replace(/\.md$/i, "").toLowerCase();
}

function isImageTarget(target) {
  return /\.(png|jpe?g|gif|webp|svg|bmp)$/i.test(String(target || "").trim());
}

function parseEmbedSpec(inner) {
  const [left] = String(inner || "").split("|");
  const hashIdx = (left || "").indexOf("#");
  const target = (hashIdx >= 0 ? left.slice(0, hashIdx) : left || "").trim();
  const anchor = (hashIdx >= 0 ? left.slice(hashIdx + 1) : "").trim();
  const key = anchor ? `${target}#${anchor}` : target;
  return { target, anchor, key };
}

function requestEmbedIfNeeded(key, target, anchor) {
  if (!key || !target || embedCache.has(key) || embedRequestedKeys.has(key)) return;
  embedRequestedKeys.add(key);
  host?.onRequestEmbed?.(key, target, anchor);
}

function resolveAssetUrl(target) {
  const clean = String(target || "").trim();
  if (/^(https?:|file:|data:|vault:)/i.test(clean)) {
    return clean;
  }
  const params = new URLSearchParams({ path: clean, from: currentRelPath });
  return `vault://asset/?${params.toString()}`;
}

function fuzzyScore(needle, haystack) {
  if (!needle) return 1;
  const n = needle.toLowerCase();
  const h = String(haystack || "").toLowerCase();
  const idx = h.indexOf(n);
  if (idx >= 0) return 100 - idx + n.length * 2;
  let ni = 0;
  let score = 0;
  let streak = 0;
  for (let hi = 0; hi < h.length && ni < n.length; hi++) {
    if (h[hi] === n[ni]) {
      ni++;
      streak++;
      score += 2 + streak;
    } else {
      streak = 0;
    }
  }
  return ni === n.length ? score : 0;
}

class ImageWidget extends WidgetType {
  constructor(src, alt, width) {
    super();
    this.src = src;
    this.alt = alt;
    this.width = width;
  }
  eq(other) {
    return other.src === this.src && other.alt === this.alt && other.width === this.width;
  }
  toDOM() {
    const img = document.createElement("img");
    img.className = "cm-widget-img";
    img.src = resolveAssetUrl(this.src);
    img.alt = this.alt || "";
    if (this.width > 0) {
      img.style.width = `${this.width}px`;
    }
    img.addEventListener("click", () => openLightbox(img.src));
    return img;
  }
}

class EmbedWidget extends WidgetType {
  constructor(key, target, anchor, cachedMd) {
    super();
    this.key = key;
    this.target = target;
    this.anchor = anchor;
    this.cachedMd = cachedMd;
  }
  eq(other) {
    return other.key === this.key && other.cachedMd === this.cachedMd;
  }
  toDOM() {
    const card = document.createElement("div");
    card.className = "mo-embed-card";

    const header = document.createElement("div");
    header.className = "mo-embed-title";
    const link = document.createElement("a");
    link.href = "#";
    link.className = "wikilink";
    link.textContent = this.key;
    link.addEventListener("click", (ev) => {
      ev.preventDefault();
      host?.onWikilinkClicked?.(this.target, this.anchor);
    });
    header.appendChild(link);
    card.appendChild(header);

    const body = document.createElement("div");
    body.className = "mo-embed-body";
    if (this.cachedMd === undefined || this.cachedMd === null) {
      body.innerHTML = '<div class="mo-embed-loading">正在加载嵌入内容…</div>';
      requestEmbedIfNeeded(this.key, this.target, this.anchor);
    } else {
      body.innerHTML = renderMarkdownBodyHtml(this.cachedMd, 1);
      body.addEventListener("click", (ev) => {
        const wl = ev.target.closest("a.wikilink");
        if (wl) {
          ev.preventDefault();
          host?.onWikilinkClicked?.(wl.getAttribute("data-target") || "", wl.getAttribute("data-anchor") || "");
          return;
        }
        const ext = ev.target.closest("a.ext-link");
        if (ext) {
          ev.preventDefault();
          host?.onExternalUrlClicked?.(ext.getAttribute("href") || "");
        }
      });
    }
    card.appendChild(body);
    return card;
  }
}

class KatexWidget extends WidgetType {
  constructor(tex, displayMode) {
    super();
    this.tex = tex;
    this.displayMode = displayMode;
  }
  eq(other) {
    return other.tex === this.tex && other.displayMode === this.displayMode;
  }
  toDOM() {
    const span = document.createElement(this.displayMode ? "div" : "span");
    if (this.displayMode) span.className = "mo-katex-block";
    try {
      katex.render(this.tex, span, { displayMode: this.displayMode, throwOnError: false });
    } catch {
      span.textContent = this.tex;
    }
    return span;
  }
}

function buildLiveDecorations(editorView) {
  const builder = new RangeSetBuilder();
  if (currentMode !== "live") {
    return builder.finish();
  }
  const state = editorView.state;
  const activeLines = new Set();
  for (const range of state.selection.ranges) {
    const startLine = state.doc.lineAt(range.from).number;
    const endLine = state.doc.lineAt(range.to).number;
    for (let ln = startLine; ln <= endLine; ln++) {
      activeLines.add(ln);
    }
  }

  let inFrontmatter = false;
  let inCodeFence = false;

  for (const { from, to } of editorView.visibleRanges) {
    let pos = from;
    while (pos <= to) {
      const line = state.doc.lineAt(pos);
      const text = line.text;
      const trimmed = text.trim();

      if (line.number === 1 && trimmed === "---") {
        inFrontmatter = true;
      } else if (inFrontmatter) {
        if (trimmed === "---" || trimmed === "...") {
          inFrontmatter = false;
        }
        pos = line.to + 1;
        continue;
      }

      if (trimmed.startsWith("```") || trimmed.startsWith("~~~")) {
        inCodeFence = !inCodeFence;
        pos = line.to + 1;
        continue;
      }
      if (inCodeFence) {
        pos = line.to + 1;
        continue;
      }

      const hideSyntax = !activeLines.has(line.number);
      const hMatch = /^(#{1,6})\s+(.+)$/.exec(text);
      if (hMatch) {
        const lvl = hMatch[1].length;
        const cls = lvl <= 3 ? `mo-h${lvl}` : "mo-h4";
        if (hideSyntax) {
          builder.add(line.from, line.from + hMatch[1].length + 1, Decoration.mark({ class: "mo-syntax-hidden" }));
        }
        builder.add(line.from + hMatch[1].length + 1, line.to, Decoration.mark({ class: cls }));
      }

      if (hideSyntax) {
        const embedMatch = /^!\[\[([^\]]+)\]\]$/.exec(trimmed);
        if (embedMatch) {
          const parts = embedMatch[1].split("|");
          const target = parts[0].trim();
          if (isImageTarget(target)) {
            const width = parts[1] && /^\d+$/.test(parts[1].trim()) ? parseInt(parts[1].trim(), 10) : 0;
            builder.add(
              line.from,
              line.to,
              Decoration.replace({ widget: new ImageWidget(target, target, width) })
            );
            pos = line.to + 1;
            continue;
          }
          const spec = parseEmbedSpec(embedMatch[1]);
          if (spec.target) {
            requestEmbedIfNeeded(spec.key, spec.target, spec.anchor);
            const cachedMd = embedCache.has(spec.key) ? embedCache.get(spec.key) : null;
            builder.add(
              line.from,
              line.to,
              Decoration.replace({ widget: new EmbedWidget(spec.key, spec.target, spec.anchor, cachedMd) })
            );
            pos = line.to + 1;
            continue;
          }
        }
      }

      const decoRegex = /(`[^`\n]+`|\*\*[^*\n]+\*\*|~~[^~\n]+~~|==[^=\n]+==|\[\[[^\]\n]+\]\]|\$[^$\n]+\$)/g;
      let m;
      while ((m = decoRegex.exec(text)) !== null) {
        const start = line.from + m.index;
        const end = start + m[0].length;
        const tok = m[0];
        if (tok.startsWith("`")) {
          builder.add(start, end, Decoration.mark({ class: "mo-code" }));
        } else if (tok.startsWith("**")) {
          if (hideSyntax) builder.add(start, start + 2, Decoration.mark({ class: "mo-syntax-hidden" }));
          builder.add(start + 2, end - 2, Decoration.mark({ class: "mo-bold" }));
          if (hideSyntax) builder.add(end - 2, end, Decoration.mark({ class: "mo-syntax-hidden" }));
        } else if (tok.startsWith("~~")) {
          if (hideSyntax) builder.add(start, start + 2, Decoration.mark({ class: "mo-syntax-hidden" }));
          builder.add(start + 2, end - 2, Decoration.mark({ class: "mo-strike" }));
          if (hideSyntax) builder.add(end - 2, end, Decoration.mark({ class: "mo-syntax-hidden" }));
        } else if (tok.startsWith("==")) {
          if (hideSyntax) builder.add(start, start + 2, Decoration.mark({ class: "mo-syntax-hidden" }));
          builder.add(start + 2, end - 2, Decoration.mark({ class: "mo-mark" }));
          if (hideSyntax) builder.add(end - 2, end, Decoration.mark({ class: "mo-syntax-hidden" }));
        } else if (tok.startsWith("[[")) {
          const inner = tok.slice(2, -2);
          const targetPart = inner.split("|")[0].split("#")[0].trim();
          const exists = targetPart.length === 0 || knownTitles.has(normalizeTitleKey(targetPart));
          if (hideSyntax) builder.add(start, start + 2, Decoration.mark({ class: "mo-syntax-hidden" }));
          builder.add(start + 2, end - 2, Decoration.mark({ class: exists ? "mo-wikilink" : "mo-wikilink-dangling" }));
          if (hideSyntax) builder.add(end - 2, end, Decoration.mark({ class: "mo-syntax-hidden" }));
        } else if (tok.startsWith("$") && tok.length > 2 && hideSyntax) {
          builder.add(start, end, Decoration.replace({ widget: new KatexWidget(tok.slice(1, -1), false) }));
        }
      }

      pos = line.to + 1;
    }
  }
  return builder.finish();
}

const livePreviewPlugin = ViewPlugin.fromClass(
  class {
    constructor(v) {
      this.decorations = buildLiveDecorations(v);
    }
    update(update) {
      const hasEmbedRefresh = update.transactions.some((tr) =>
        tr.effects.some((e) => e.is(setEmbedRefreshEffect))
      );
      if (update.docChanged || update.selectionSet || update.viewportChanged || hasEmbedRefresh) {
        this.decorations = buildLiveDecorations(update.view);
      }
    }
  },
  { decorations: (v) => v.decorations }
);

function renderInlineReading(raw) {
  let out = escapeHtml(raw);
  out = out.replace(/`([^`\n]+)`/g, (_, code) => `<code class="mo-code">${code}</code>`);
  out = out.replace(/\$([^$\n]+)\$/g, (_, tex) => {
    try {
      return katex.renderToString(tex, { displayMode: false, throwOnError: false });
    } catch {
      return `$${tex}$`;
    }
  });
  out = out.replace(/!\[\[([^\]]+)\]\]/g, (_, inner) => {
    const parts = inner.split("|");
    const target = parts[0].trim();
    const meta = (parts[1] || "").trim();
    if (!isImageTarget(target)) {
      const spec = parseEmbedSpec(inner);
      return `<a href="#" class="wikilink" data-target="${escapeHtml(spec.target)}" data-anchor="${escapeHtml(spec.anchor)}">${escapeHtml(spec.key || inner)}</a>`;
    }
    const widthAttr = /^\d+$/.test(meta) ? ` style="width:${meta}px"` : "";
    return `<img src="${escapeHtml(resolveAssetUrl(target))}" alt="${escapeHtml(target)}"${widthAttr} />`;
  });
  out = out.replace(/\[\[([^\]]+)\]\]/g, (_, inner) => {
    const [left, alias] = inner.split("|");
    const [target, anchor] = (left || "").split("#");
    const cleanTarget = (target || "").trim();
    const cleanAnchor = (anchor || "").trim();
    const label = (alias || "").trim() || inner.trim();
    const exists = !cleanTarget || knownTitles.has(normalizeTitleKey(cleanTarget));
    return `<a href="#" class="${exists ? "wikilink" : "wikilink dangling"}" data-target="${escapeHtml(cleanTarget)}" data-anchor="${escapeHtml(cleanAnchor)}">${escapeHtml(label)}</a>`;
  });
  out = out.replace(/\[([^\]]+)\]\(([^)\s]+)\)/g, (_, label, url) => `<a href="${escapeHtml(url)}" class="ext-link">${label}</a>`);
  out = out.replace(/\*\*([^*]+)\*\*/g, "<strong>$1</strong>");
  out = out.replace(/(?<!\*)\*([^*]+)\*(?!\*)/g, "<em>$1</em>");
  out = out.replace(/(^|[\s(])_([^_\n]+)_/g, "$1<em>$2</em>");
  out = out.replace(/==([^=]+)==/g, '<mark class="mo-mark">$1</mark>');
  out = out.replace(/~~([^~]+)~~/g, "<del>$1</del>");
  out = out.replace(/(^|\s)#([\p{L}\p{N}_/-]+)/gu, '$1<span class="mo-tag">#$2</span>');
  return out;
}

function renderMarkdownBodyHtml(mdText, depth = 0) {
  const lines = String(mdText || "").replace(/\r\n/g, "\n").split("\n");
  let i = 0;
  if (lines[0]?.trim() === "---") {
    for (let k = 1; k < lines.length && k < 512; k++) {
      if (lines[k].trim() === "---" || lines[k].trim() === "...") {
        i = k + 1;
        break;
      }
    }
  }

  const parts = [];
  if (depth === 0 && currentTitle && !(lines[i]?.trim().startsWith("# "))) {
    parts.push(`<h1>${escapeHtml(currentTitle)}</h1>`);
  }

  while (i < lines.length) {
    const line = lines[i];
    const trimmed = line.trim();
    if (!trimmed) {
      i++;
      continue;
    }

    if (depth < 2) {
      const embedMatch = /^!\[\[([^\]]+)\]\]$/.exec(trimmed);
      if (embedMatch) {
        const spec = parseEmbedSpec(embedMatch[1]);
        if (spec.target && !isImageTarget(spec.target)) {
          const cached = embedCache.get(spec.key);
          if (cached === undefined) {
            requestEmbedIfNeeded(spec.key, spec.target, spec.anchor);
          }
          const innerHtml = cached === undefined
            ? '<div class="mo-embed-loading">正在加载嵌入内容…</div>'
            : renderMarkdownBodyHtml(cached, depth + 1);
          parts.push(
            `<div class="mo-embed-card"><div class="mo-embed-title"><a href="#" class="wikilink" data-target="${escapeHtml(spec.target)}" data-anchor="${escapeHtml(spec.anchor)}">${escapeHtml(spec.key)}</a></div><div class="mo-embed-body">${innerHtml}</div></div>`
          );
          i++;
          continue;
        }
      }
    }

    if (trimmed.startsWith("```")) {
      const lang = trimmed.slice(3).trim();
      const codeLines = [];
      i++;
      while (i < lines.length && !lines[i].trim().startsWith("```")) {
        codeLines.push(lines[i]);
        i++;
      }
      i++;
      const codeText = codeLines.join("\n");
      if (lang.toLowerCase() === "mermaid") {
        parts.push(`<div class="mo-mermaid-wrap"><div class="mermaid">${escapeHtml(codeText)}</div></div>`);
      } else {
        let highlighted = escapeHtml(codeText);
        try {
          highlighted = lang && hljs.getLanguage(lang)
            ? hljs.highlight(codeText, { language: lang }).value
            : hljs.highlightAuto(codeText).value;
        } catch {}
        parts.push(
          `<div class="mo-code-block"><div class="mo-code-header"><span>${escapeHtml(lang || "text")}</span><button class="mo-copy-btn" data-code="${escapeHtml(codeText)}">复制</button></div><pre><code>${highlighted}</code></pre></div>`
        );
      }
      continue;
    }

    if (trimmed === "$$") {
      const mathLines = [];
      i++;
      while (i < lines.length && lines[i].trim() !== "$$") {
        mathLines.push(lines[i]);
        i++;
      }
      i++;
      const tex = mathLines.join("\n");
      try {
        parts.push(`<div class="mo-katex-block">${katex.renderToString(tex, { displayMode: true, throwOnError: false })}</div>`);
      } catch {
        parts.push(`<pre>$$${escapeHtml(tex)}$$</pre>`);
      }
      continue;
    }

    const hm = /^(#{1,6})\s+(.+)$/.exec(trimmed);
    if (hm) {
      const lvl = hm[1].length;
      parts.push(`<h${lvl}>${renderInlineReading(hm[2])}</h${lvl}>`);
      i++;
      continue;
    }

    if (trimmed.startsWith(">")) {
      const qLines = [];
      while (i < lines.length && lines[i].trim().startsWith(">")) {
        qLines.push(lines[i].trim().slice(1).replace(/^\s/, ""));
        i++;
      }
      const cm = /^\[!([A-Za-z0-9_-]+)\]([+-])?\s*(.*)$/.exec(qLines[0] || "");
      if (cm) {
        const collapsed = cm[2] === "-" ? " collapsed" : "";
        const title = cm[3] || cm[1].toUpperCase();
        const bodyHtml = qLines.slice(1).map((l) => `<p>${renderInlineReading(l)}</p>`).join("");
        parts.push(`<div class="mo-callout${collapsed}"><div class="mo-callout-title">${escapeHtml(title)}</div><div class="mo-callout-body">${bodyHtml}</div></div>`);
      } else {
        parts.push(`<blockquote>${qLines.map((l) => `<p>${renderInlineReading(l)}</p>`).join("")}</blockquote>`);
      }
      continue;
    }

    if (line.includes("|") && i + 1 < lines.length && /^\s*\|?[\s:-]+\|/.test(lines[i + 1])) {
      const splitRow = (r) => r.trim().replace(/^\|/, "").replace(/\|$/, "").split("|").map((c) => c.trim());
      const headers = splitRow(line);
      i += 2;
      const rows = [];
      while (i < lines.length && lines[i].includes("|") && lines[i].trim()) {
        rows.push(splitRow(lines[i]));
        i++;
      }
      parts.push(
        `<table><thead><tr>${headers.map((h) => `<th>${renderInlineReading(h)}</th>`).join("")}</tr></thead><tbody>${rows
          .map((r) => `<tr>${r.map((c) => `<td>${renderInlineReading(c)}</td>`).join("")}</tr>`)
          .join("")}</tbody></table>`
      );
      continue;
    }

    const taskM = /^(\s*[-*+]\s+)\[([ xX])\]\s+(.*)$/.exec(line);
    if (taskM) {
      const checked = taskM[2].toLowerCase() === "x";
      parts.push(
        `<div class="mo-task-row"><input type="checkbox" class="mo-task-cb" data-line="${i}" ${checked ? "checked" : ""} /> <span>${renderInlineReading(taskM[3])}</span></div>`
      );
      i++;
      continue;
    }

    parts.push(`<p>${renderInlineReading(trimmed)}</p>`);
    i++;
  }

  return parts.join("\n");
}

async function renderReadingPane() {
  const pane = document.getElementById("reading-pane");
  if (!pane || currentMode !== "reading") return;
  pane.innerHTML = renderMarkdownBodyHtml(currentContent, 0);
  try {
    await mermaid.run({ nodes: pane.querySelectorAll(".mermaid") });
  } catch {}
}

function openLightbox(src) {
  const lb = document.getElementById("lightbox");
  const img = document.getElementById("lightbox-img");
  lightboxScale = 1;
  img.style.transform = "scale(1)";
  img.src = src;
  lb.hidden = false;
}

function applyHeadingLevel(level) {
  if (!view) return true;
  const line = view.state.doc.lineAt(view.state.selection.main.head);
  const rest = line.text.replace(/^#{1,6}\s*/, "");
  const updated = `${"#".repeat(level)} ${rest}`;
  view.dispatch({ changes: { from: line.from, to: line.to, insert: updated } });
  return true;
}

function wrapSelection(prefix, suffix, placeholder = "") {
  if (!view) return true;
  const sel = view.state.selection.main;
  const selected = view.state.sliceDoc(sel.from, sel.to);
  if (selected.length >= prefix.length + suffix.length && selected.startsWith(prefix) && selected.endsWith(suffix)) {
    const inner = selected.slice(prefix.length, selected.length - suffix.length);
    view.dispatch({
      changes: { from: sel.from, to: sel.to, insert: inner },
      selection: { anchor: sel.from, head: sel.from + inner.length }
    });
  } else {
    const content = selected || placeholder;
    const inserted = `${prefix}${content}${suffix}`;
    view.dispatch({
      changes: { from: sel.from, to: sel.to, insert: inserted },
      selection: { anchor: sel.from + prefix.length, head: sel.from + prefix.length + content.length }
    });
  }
  return true;
}

function moveSingleLine(direction) {
  if (!view) return true;
  const doc = view.state.doc;
  const cur = doc.lineAt(view.state.selection.main.head);
  const targetNum = cur.number + direction;
  if (targetNum < 1 || targetNum > doc.lines) return true;
  const target = doc.line(targetNum);
  const col = view.state.selection.main.head - cur.from;
  if (direction < 0) {
    view.dispatch({
      changes: { from: target.from, to: cur.to, insert: `${cur.text}\n${target.text}` },
      selection: { anchor: target.from + Math.min(col, cur.text.length) }
    });
  } else {
    view.dispatch({
      changes: { from: cur.from, to: target.to, insert: `${target.text}\n${cur.text}` },
      selection: { anchor: cur.from + target.text.length + 1 + Math.min(col, cur.text.length) }
    });
  }
  return true;
}

function deleteCurrentLine() {
  if (!view) return true;
  const doc = view.state.doc;
  const cur = doc.lineAt(view.state.selection.main.head);
  const from = cur.number > 1 && cur.number === doc.lines ? cur.from - 1 : cur.from;
  const to = cur.number < doc.lines ? cur.to + 1 : cur.to;
  view.dispatch({ changes: { from, to, insert: "" } });
  return true;
}

function moveOutlinerSubtree(direction) {
  if (!view) return false;
  const doc = view.state.doc;
  const curLine = doc.lineAt(view.state.selection.main.head);
  const indentOf = (txt) => {
    const m = /^([ \t]*)(?:[-*+]|\d+\.)\s/.exec(txt);
    return m ? m[1].replace(/\t/g, "  ").length : -1;
  };
  const baseIndent = indentOf(curLine.text);
  if (baseIndent < 0) return false;

  let startLn = curLine.number;
  let endLn = startLn;
  while (endLn < doc.lines) {
    const nextText = doc.line(endLn + 1).text;
    const ind = indentOf(nextText);
    if (ind > baseIndent) {
      endLn++;
    } else {
      break;
    }
  }

  const lines = currentContent.split("\n");
  const s = startLn - 1;
  const e = endLn - 1;
  const block = lines.slice(s, e + 1);
  if (direction < 0 && s > 0) {
    let target = s - 1;
    const prevIndent = indentOf(lines[target]);
    if (prevIndent >= 0) {
      while (target > 0 && indentOf(lines[target - 1]) >= prevIndent && prevIndent > baseIndent) {
        target--;
      }
    }
    lines.splice(s, block.length);
    lines.splice(target, 0, ...block);
  } else if (direction > 0 && e + 1 < lines.length) {
    let after = e + 1;
    const nextInd = indentOf(lines[after]);
    while (after + 1 < lines.length && nextInd >= 0 && indentOf(lines[after + 1]) > nextInd) {
      after++;
    }
    const insertAt = after + 1 - block.length;
    lines.splice(s, block.length);
    lines.splice(insertAt, 0, ...block);
  } else {
    return true;
  }

  const updated = lines.join("\n");
  view.dispatch({ changes: { from: 0, to: doc.length, insert: updated } });
  return true;
}

function closeCompletion() {
  compVisible = false;
  compEntries = [];
  const popup = document.getElementById("completion-popup");
  if (popup) {
    popup.hidden = true;
    popup.innerHTML = "";
  }
}

function renderCompletionPopup() {
  const popup = document.getElementById("completion-popup");
  if (!popup || !view || compEntries.length === 0) {
    closeCompletion();
    return;
  }
  popup.innerHTML = compEntries
    .map(
      (item, idx) =>
        `<div class="mo-comp-item${idx === compActiveIdx ? " active" : ""}" data-idx="${idx}">${escapeHtml(item.label)}</div>`
    )
    .join("");
  const coords = view.coordsAtPos(view.state.selection.main.head);
  if (coords) {
    popup.style.left = `${Math.min(window.innerWidth - 270, Math.max(8, coords.left))}px`;
    const topPos = coords.bottom + 4;
    if (topPos + 200 > window.innerHeight) {
      popup.style.top = `${Math.max(8, coords.top - 204)}px`;
    } else {
      popup.style.top = `${topPos}px`;
    }
  }
  popup.hidden = false;
  compVisible = true;
}

function acceptCompletion() {
  if (!compVisible || !view || compActiveIdx < 0 || compActiveIdx >= compEntries.length) return false;
  const chosen = compEntries[compActiveIdx];
  const after = view.state.sliceDoc(compAnchorEnd, compAnchorEnd + 2);
  const insertText = after === "]]" ? chosen.insert : `${chosen.insert}]]`;
  const nextCursor = after === "]]" ? compAnchorStart + chosen.insert.length + 2 : compAnchorStart + insertText.length;
  view.dispatch({
    changes: { from: compAnchorStart, to: compAnchorEnd, insert: insertText },
    selection: { anchor: nextCursor }
  });
  closeCompletion();
  return true;
}

function maybeShowCompletion() {
  if (!view || isComposing || currentMode === "reading") {
    closeCompletion();
    return;
  }
  const pos = view.state.selection.main.head;
  const line = view.state.doc.lineAt(pos);
  const before = view.state.sliceDoc(line.from, pos);
  const openInLine = before.lastIndexOf("[[");
  if (openInLine < 0) {
    closeCompletion();
    return;
  }
  const between = before.slice(openInLine + 2);
  if (between.includes("]")) {
    closeCompletion();
    return;
  }

  compAnchorStart = line.from + openInLine + 2;
  compAnchorEnd = pos;

  let query = between;
  let headingMode = false;
  let headingQuery = "";
  const hashIdx = query.indexOf("#");
  if (hashIdx >= 0) {
    headingMode = true;
    headingQuery = query.slice(hashIdx + 1).trim();
    query = query.slice(0, hashIdx);
  }
  const pipeIdx = query.indexOf("|");
  if (pipeIdx >= 0) query = query.slice(0, pipeIdx);
  query = query.trim();

  const candidates = [];
  if (headingMode) {
    if (!query) {
      for (const ln of currentContent.split("\n")) {
        const hm = /^#{1,6}\s+(.+)$/.exec(ln.trim());
        if (hm) candidates.push({ label: hm[1].trim(), insert: `#${hm[1].trim()}`, score: 1 });
      }
    } else if (headingCache[query]) {
      for (const h of headingCache[query]) {
        const sc = headingQuery ? fuzzyScore(headingQuery, h) : 1;
        if (sc > 0) candidates.push({ label: h, insert: `${query}#${h}`, score: sc });
      }
    } else {
      pendingHeadingTarget = query;
      host?.onRequestHeadings?.(query);
      closeCompletion();
      return;
    }
  } else {
    for (const item of completionItems) {
      const sc = query
        ? Math.max(fuzzyScore(query, item.label), fuzzyScore(query, item.search), fuzzyScore(query, item.insert))
        : 1;
      if (sc > 0) {
        candidates.push({ label: item.label, insert: item.insert, score: sc });
      }
    }
  }

  candidates.sort((a, b) => b.score - a.score);
  compEntries = candidates.slice(0, 8);
  if (compEntries.length === 0) {
    closeCompletion();
    return;
  }
  compActiveIdx = 0;
  renderCompletionPopup();
}

function wikilinkAtPos(pos) {
  if (!view || pos < 0) return null;
  const line = view.state.doc.lineAt(pos);
  const offset = pos - line.from;
  const text = line.text;
  let idx = text.lastIndexOf("[[", offset);
  while (idx >= 0) {
    const close = text.indexOf("]]", idx + 2);
    if (close < 0) return null;
    if (offset >= idx + 2 && offset <= close) {
      let inner = text.slice(idx + 2, close);
      const pipe = inner.indexOf("|");
      if (pipe >= 0) inner = inner.slice(0, pipe);
      const hash = inner.indexOf("#");
      const anchor = hash >= 0 ? inner.slice(hash + 1).trim() : "";
      const target = (hash >= 0 ? inner.slice(0, hash) : inner).trim();
      return { target, anchor };
    }
    idx = text.lastIndexOf("[[", idx - 1);
  }
  return null;
}

function setZoomScale(next) {
  currentZoom = Math.min(2.2, Math.max(0.6, next));
  document.documentElement.style.setProperty("--editor-zoom", String(currentZoom));
  return true;
}

function initEditor() {
  const parent = document.getElementById("editor-pane");
  const customKeys = keymap.of([
    { key: "Escape", run: () => (compVisible ? (closeCompletion(), true) : false) },
    {
      key: "ArrowUp",
      run: () => {
        if (!compVisible) return false;
        compActiveIdx = (compActiveIdx - 1 + compEntries.length) % compEntries.length;
        renderCompletionPopup();
        return true;
      }
    },
    {
      key: "ArrowDown",
      run: () => {
        if (!compVisible) return false;
        compActiveIdx = (compActiveIdx + 1) % compEntries.length;
        renderCompletionPopup();
        return true;
      }
    },
    { key: "Enter", run: () => (compVisible ? acceptCompletion() : false) },
    { key: "Tab", run: () => (compVisible ? acceptCompletion() : false) },
    { key: "Ctrl-1", run: () => applyHeadingLevel(1) },
    { key: "Ctrl-2", run: () => applyHeadingLevel(2) },
    { key: "Ctrl-3", run: () => applyHeadingLevel(3) },
    { key: "Ctrl-4", run: () => applyHeadingLevel(4) },
    { key: "Ctrl-5", run: () => applyHeadingLevel(5) },
    { key: "Ctrl-6", run: () => applyHeadingLevel(6) },
    { key: "Ctrl-ArrowUp", run: () => moveSingleLine(-1) },
    { key: "Ctrl-ArrowDown", run: () => moveSingleLine(1) },
    { key: "Ctrl-d", run: () => deleteCurrentLine() },
    { key: "Ctrl-b", run: () => wrapSelection("**", "**") },
    { key: "Ctrl-i", run: () => wrapSelection("*", "*") },
    { key: "Ctrl-k", run: () => wrapSelection("[", "](url)") },
    { key: "Ctrl-Shift-h", run: () => wrapSelection("==", "==") },
    { key: "Ctrl-=", run: () => setZoomScale(currentZoom + 0.1) },
    { key: "Ctrl--", run: () => setZoomScale(currentZoom - 0.1) },
    { key: "Ctrl-0", run: () => setZoomScale(1.0) },
    { key: "Ctrl-Shift-ArrowUp", run: () => moveOutlinerSubtree(-1) },
    { key: "Ctrl-Shift-ArrowDown", run: () => moveOutlinerSubtree(1) },
    { key: "Ctrl-h", run: () => openReplacePanel() },
    indentWithTab,
    ...searchKeymap,
    ...defaultKeymap,
    ...historyKeymap
  ]);

  view = new EditorView({
    state: EditorState.create({
      doc: "",
      extensions: [
        history(),
        drawSelection(),
        highlightActiveLine(),
        indentOnInput(),
        foldGutter(),
        markdown(),
        search(),
        flashLineField,
        livePreviewPlugin,
        customKeys,
        EditorView.updateListener.of((update) => {
          if (update.docChanged) {
            currentContent = update.state.doc.toString();
            if (!suppressEmit) {
              host?.onContentChanged?.(currentContent);
              maybeShowCompletion();
            }
          }
        })
      ]
    }),
    parent
  });

  parent.addEventListener("compositionstart", () => { isComposing = true; closeCompletion(); });
  parent.addEventListener("compositionend", () => { isComposing = false; maybeShowCompletion(); });
  parent.addEventListener("mousedown", (ev) => {
    if (ev.button === 0 && (ev.ctrlKey || ev.metaKey)) {
      const pos = view.posAtCoords({ x: ev.clientX, y: ev.clientY });
      const wl = wikilinkAtPos(pos);
      if (wl && (wl.target || wl.anchor)) {
        ev.preventDefault();
        host?.onWikilinkClicked?.(wl.target, wl.anchor);
      }
    }
  });
  parent.addEventListener("mousemove", (ev) => {
    const pos = view.posAtCoords({ x: ev.clientX, y: ev.clientY });
    const wl = wikilinkAtPos(pos);
    if (wl && wl.target) {
      if (wl.target !== hoverTarget) {
        clearTimeout(hoverTimer);
        hoverTarget = wl.target;
        hoverPos = { x: ev.screenX, y: ev.screenY };
        hoverTimer = setTimeout(() => {
          host?.onRequestHoverPreview?.(hoverTarget, currentRelPath, hoverPos.x, hoverPos.y);
        }, 300);
      } else {
        hoverPos = { x: ev.screenX, y: ev.screenY };
      }
    } else if (hoverTarget) {
      clearTimeout(hoverTimer);
      hoverTarget = "";
      host?.onHideHoverPreview?.();
    }
  });
  parent.addEventListener("mouseleave", () => {
    clearTimeout(hoverTimer);
    hoverTarget = "";
    host?.onHideHoverPreview?.();
  });
  parent.addEventListener("paste", (ev) => {
    const sel = view.state.selection.main;
    if (sel.from < sel.to) {
      const text = (ev.clipboardData?.getData("text/plain") || "").trim();
      if (/^https?:\/\//i.test(text)) {
        ev.preventDefault();
        const selected = view.state.sliceDoc(sel.from, sel.to);
        view.dispatch({ changes: { from: sel.from, to: sel.to, insert: `[${selected}](${text})` } });
        return;
      }
    }
    const items = ev.clipboardData?.items || [];
    for (const item of items) {
      if (item.type.startsWith("image/")) {
        const blob = item.getAsFile();
        if (blob && host?.onPasteImageBase64) {
          ev.preventDefault();
          const reader = new FileReader();
          reader.onload = () => host.onPasteImageBase64(String(reader.result || ""));
          reader.readAsDataURL(blob);
          return;
        }
      }
    }
  });

  document.getElementById("completion-popup")?.addEventListener("click", (ev) => {
    const row = ev.target.closest(".mo-comp-item");
    if (!row) return;
    compActiveIdx = parseInt(row.getAttribute("data-idx") || "0", 10);
    acceptCompletion();
  });
}

function syncModeUi() {
  const ed = document.getElementById("editor-pane");
  const rd = document.getElementById("reading-pane");
  if (currentMode === "reading") {
    closeCompletion();
    ed.hidden = true;
    rd.hidden = false;
    renderReadingPane();
  } else {
    ed.hidden = false;
    rd.hidden = true;
    if (view) view.dispatch({});
  }
}

function openReplacePanel() {
  if (!view) return false;
  openSearchPanel(view);
  requestAnimationFrame(() => {
    const panel = view.dom.querySelector(".cm-search");
    if (!panel) return;
    const findInput = panel.querySelector('input[name="search"]');
    const sel = view.state.selection.main;
    if (findInput && !findInput.value && sel.from < sel.to) {
      findInput.value = view.state.sliceDoc(sel.from, sel.to);
      findInput.dispatchEvent(new Event("change", { bubbles: true }));
    }
    const replaceInput = panel.querySelector('input[name="replace"]');
    if (replaceInput) {
      replaceInput.focus();
      replaceInput.select();
    }
  });
  return true;
}

window.miniObsidianBridge = {
  setDocument(relPath, title, content, mode) {
    if (relPath !== currentRelPath) {
      embedCache.clear();
      embedRequestedKeys.clear();
    }
    currentRelPath = relPath || "";
    currentTitle = title || "";
    currentContent = content || "";
    if (mode) currentMode = mode;
    if (view && view.state.doc.toString() !== currentContent) {
      suppressEmit = true;
      view.dispatch({ changes: { from: 0, to: view.state.doc.length, insert: currentContent } });
      suppressEmit = false;
    }
    syncModeUi();
  },
  setMode(mode) {
    currentMode = mode || "live";
    syncModeUi();
  },
  setTheme(theme) {
    if (!theme) return;
    document.body.className = theme.dark ? "theme-dark" : "theme-light";
    const root = document.documentElement.style;
    const map = {
      editorBg: "--bg-primary",
      panelBg: "--bg-secondary",
      surface: "--surface",
      border: "--border",
      text: "--text-normal",
      muted: "--text-muted",
      title: "--text-title",
      accent: "--accent",
      link: "--link",
      danglingLink: "--dangling",
      codeBg: "--code-bg",
      codeText: "--code-text",
      highlightBg: "--highlight-bg",
      selection: "--selection",
      proseFont: "--prose-font",
      monoFont: "--mono-font"
    };
    for (const [k, cssVar] of Object.entries(map)) {
      if (theme[k]) root.setProperty(cssVar, theme[k]);
    }
  },
  setCustomCss(cssText) {
    const el = document.getElementById("obsidian-custom-css");
    if (el) el.textContent = cssText || "";
  },
  setZoom(scale) {
    setZoomScale(scale || 1);
  },
  insertText(text) {
    if (!view || !text) return;
    const sel = view.state.selection.main;
    view.dispatch({
      changes: { from: sel.from, to: sel.to, insert: text },
      selection: { anchor: sel.from + text.length }
    });
  },
  openFind() {
    if (view) openSearchPanel(view);
  },
  openReplace() {
    openReplacePanel();
  },
  goToLine(lineNumber, highlightTerm) {
    if (!view || lineNumber < 0) return;
    const ln = Math.min(view.state.doc.lines, lineNumber + 1);
    const line = view.state.doc.line(ln);
    let anchor = line.from;
    let head = line.from;
    const term = String(highlightTerm || "").trim();
    if (term) {
      const idx = line.text.toLowerCase().indexOf(term.toLowerCase());
      if (idx >= 0) {
        anchor = line.from + idx;
        head = anchor + term.length;
      }
    }
    view.dispatch({
      selection: { anchor, head },
      scrollIntoView: true,
      effects: setFlashLineEffect.of(Decoration.set([Decoration.line({ class: "mo-flash-line" }).range(line.from)]))
    });
  },
  setEmbedContent(key, markdown) {
    if (!key) return;
    embedCache.set(key, markdown || "");
    if (currentMode === "reading") {
      renderReadingPane();
    } else if (view && currentMode === "live") {
      view.dispatch({ effects: setEmbedRefreshEffect.of(key) });
    }
  },
  setKnownTitles(titles) {
    knownTitles = new Set((titles || []).map(normalizeTitleKey));
    if (view) view.dispatch({});
    if (currentMode === "reading") renderReadingPane();
  },
  setCompletionItems(items) {
    completionItems = items || [];
  },
  setHeadings(targetTitle, headings) {
    headingCache[targetTitle] = headings || [];
    if (pendingHeadingTarget && pendingHeadingTarget === targetTitle) {
      pendingHeadingTarget = "";
      maybeShowCompletion();
    }
  }
};

document.addEventListener("DOMContentLoaded", () => {
  initEditor();
  const rd = document.getElementById("reading-pane");
  rd.addEventListener("click", (ev) => {
    const copyBtn = ev.target.closest(".mo-copy-btn");
    if (copyBtn) {
      const code = copyBtn.getAttribute("data-code") || "";
      if (host?.onCopyText) host.onCopyText(code);
      copyBtn.textContent = "已复制";
      setTimeout(() => { copyBtn.textContent = "复制"; }, 1200);
      return;
    }
    const calloutTitle = ev.target.closest(".mo-callout-title");
    if (calloutTitle) {
      calloutTitle.parentElement?.classList.toggle("collapsed");
      return;
    }
    const link = ev.target.closest("a.wikilink");
    if (link) {
      ev.preventDefault();
      host?.onWikilinkClicked?.(link.getAttribute("data-target") || "", link.getAttribute("data-anchor") || "");
      return;
    }
    const ext = ev.target.closest("a.ext-link");
    if (ext) {
      ev.preventDefault();
      host?.onExternalUrlClicked?.(ext.getAttribute("href") || "");
      return;
    }
    if (ev.target.tagName === "IMG") {
      openLightbox(ev.target.src);
      return;
    }
    const cb = ev.target.closest(".mo-task-cb");
    if (cb && view) {
      const ln = parseInt(cb.getAttribute("data-line") || "-1", 10);
      if (ln >= 0 && ln < view.state.doc.lines) {
        const line = view.state.doc.line(ln + 1);
        const nextText = line.text.replace(/\[([ xX])\]/, cb.checked ? "[x]" : "[ ]");
        view.dispatch({ changes: { from: line.from, to: line.to, insert: nextText } });
      }
    }
  });

  rd.addEventListener("mousemove", (ev) => {
    const link = ev.target.closest("a.wikilink");
    if (link) {
      const t = link.getAttribute("data-target") || "";
      if (t && t !== hoverTarget) {
        clearTimeout(hoverTimer);
        hoverTarget = t;
        hoverPos = { x: ev.screenX, y: ev.screenY };
        hoverTimer = setTimeout(() => {
          host?.onRequestHoverPreview?.(hoverTarget, currentRelPath, hoverPos.x, hoverPos.y);
        }, 300);
      }
    } else if (hoverTarget) {
      clearTimeout(hoverTimer);
      hoverTarget = "";
      host?.onHideHoverPreview?.();
    }
  });
  rd.addEventListener("mouseleave", () => {
    clearTimeout(hoverTimer);
    hoverTarget = "";
    host?.onHideHoverPreview?.();
  });

  const lb = document.getElementById("lightbox");
  lb.addEventListener("click", () => { lb.hidden = true; });
  lb.addEventListener("wheel", (ev) => {
    ev.preventDefault();
    lightboxScale = Math.min(4, Math.max(0.4, lightboxScale + (ev.deltaY < 0 ? 0.15 : -0.15)));
    document.getElementById("lightbox-img").style.transform = `scale(${lightboxScale})`;
  });

  if (typeof QWebChannel !== "undefined" && window.qt?.webChannelTransport) {
    new QWebChannel(window.qt.webChannelTransport, (channel) => {
      host = channel.objects.miniObsidianHost || null;
      host?.onEditorReady?.();
    });
  }
});
