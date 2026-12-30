import { Compartment, EditorState, RangeSetBuilder, StateEffect, StateField } from "@codemirror/state";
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
import { foldGutter, foldService, indentOnInput } from "@codemirror/language";
import { markdown } from "@codemirror/lang-markdown";
import { openSearchPanel, search, searchKeymap } from "@codemirror/search";
import hljs from "highlight.js";
import katex from "katex";
import mermaid from "mermaid";
import { renderDocHeader, splitFrontmatter } from "./docHeader.js";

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
let propertyTypes = {};
let headerSyncTimer = null;
let scrollOutlineTimer = null;
let isComposing = false;
let suppressEmit = false;
let readableLineLength = true;
let lastEmittedActiveLine = -1;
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

function emitActiveLine(lineNum) {
  const clamped = Math.max(0, Math.floor(Number(lineNum) || 0));
  if (clamped === lastEmittedActiveLine) return;
  lastEmittedActiveLine = clamped;
  host?.onActiveLineChanged?.(clamped);
}

const markdownHeadingFoldService = foldService.of((state, lineStart) => {
  const line = state.doc.lineAt(lineStart);
  const hm = /^(#{1,6})\s+\S/.exec(line.text);
  if (!hm) return null;
  const level = hm[1].length;

  let inFm = false;
  let inFence = false;
  let fenceChar = "";
  let fenceLen = 0;
  for (let ln = 1; ln <= line.number; ln++) {
    const t = state.doc.line(ln).text.trim();
    if (ln === 1 && t === "---") {
      inFm = true;
      continue;
    }
    if (inFm) {
      if (t === "---" || t === "...") inFm = false;
      continue;
    }
    const fm = /^(`{3,}|~{3,})/.exec(t);
    if (fm) {
      if (!inFence) {
        inFence = true;
        fenceChar = fm[1][0];
        fenceLen = fm[1].length;
      } else if (t.length >= fenceLen && t === fenceChar.repeat(t.length)) {
        inFence = false;
      }
    }
  }
  if (inFm || inFence) return null;

  let endLn = line.number;
  for (let ln = line.number + 1; ln <= state.doc.lines; ln++) {
    const txt = state.doc.line(ln).text;
    const t = txt.trim();
    const fm = /^(`{3,}|~{3,})/.exec(t);
    if (fm) {
      if (!inFence) {
        inFence = true;
        fenceChar = fm[1][0];
        fenceLen = fm[1].length;
      } else if (t.length >= fenceLen && t === fenceChar.repeat(t.length)) {
        inFence = false;
      }
      endLn = ln;
      continue;
    }
    if (!inFence) {
      const nextH = /^(#{1,6})\s+\S/.exec(txt);
      if (nextH && nextH[1].length <= level) {
        break;
      }
    }
    endLn = ln;
  }

  while (endLn > line.number && state.doc.line(endLn).text.trim() === "") {
    endLn--;
  }
  if (endLn <= line.number) return null;
  return { from: line.to, to: state.doc.line(endLn).to };
});

function buildFoldMarkerDom(open) {
  const span = document.createElement("span");
  span.className = "mo-fold-marker";
  span.setAttribute("data-folded", open ? "false" : "true");
  span.title = open ? "折叠" : "展开";
  span.innerHTML = open
    ? '<svg viewBox="0 0 16 16" width="12" height="12" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round"><polyline points="4 6 8 10 12 6"/></svg>'
    : '<svg viewBox="0 0 16 16" width="12" height="12" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round"><polyline points="6 4 10 8 6 12"/></svg>';
  return span;
}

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
  return /\.(png|jpe?g|gif|webp|svg|bmp|ico)$/i.test(String(target || "").trim().split("#")[0].trim());
}

function parseDimensionMeta(rawMeta) {
  const m = /^(\d{1,4})(?:x(\d{1,4}))?$/i.exec(String(rawMeta || "").trim());
  if (!m) return null;
  return {
    width: parseInt(m[1], 10),
    height: m[2] ? parseInt(m[2], 10) : 0
  };
}

function parseMarkdownImageTarget(rawInsideParens) {
  const trimmed = String(rawInsideParens || "").trim();
  if (!trimmed) return "";
  let src = "";
  if (trimmed.startsWith("<")) {
    const endAngle = trimmed.indexOf(">");
    if (endAngle <= 1) return "";
    src = trimmed.slice(1, endAngle).trim();
  } else if (/^data:/i.test(trimmed)) {
    const titleMatch = /\s+["'(]/.exec(trimmed);
    src = titleMatch ? trimmed.slice(0, titleMatch.index).trim() : trimmed;
  } else {
    const wsMatch = /\s/.exec(trimmed);
    src = wsMatch ? trimmed.slice(0, wsMatch.index).trim() : trimmed;
  }
  const lower = src.toLowerCase();
  if (!src || lower.startsWith("javascript:") || lower.startsWith("vbscript:") || lower.startsWith("data:text/")) {
    return "";
  }
  if (lower.startsWith("data:") && !/^data:image\/(svg\+xml|png|jpe?g|gif|webp|bmp|x-icon|vnd\.microsoft\.icon)[;,]/i.test(lower)) {
    return "";
  }
  return src;
}

function buildMarkdownImageHtml(rawAlt, rawParens) {
  let alt = String(rawAlt || "");
  let dims = null;
  const pipeIdx = alt.lastIndexOf("|");
  if (pipeIdx >= 0) {
    const parsed = parseDimensionMeta(alt.slice(pipeIdx + 1));
    if (parsed) {
      dims = parsed;
      alt = alt.slice(0, pipeIdx).trim();
    }
  }
  const src = parseMarkdownImageTarget(rawParens);
  if (!src) return "";
  const styleParts = [];
  if (dims && dims.width > 0) styleParts.push(`width:${dims.width}px`);
  if (dims && dims.height > 0) styleParts.push(`height:${dims.height}px`);
  const styleAttr = styleParts.length > 0 ? ` style="${styleParts.join(";")}"` : "";
  return `<img class="mo-md-img" src="${escapeHtml(resolveAssetUrl(src))}" alt="${escapeHtml(alt)}"${styleAttr} />`;
}

function parseStandaloneMarkdownImage(trimmedLine) {
  if (!trimmedLine.startsWith("![")) return null;
  const closeBracket = trimmedLine.indexOf("]", 2);
  if (closeBracket < 2 || trimmedLine[closeBracket + 1] !== "(") return null;
  let depth = 1;
  let p = closeBracket + 2;
  while (p < trimmedLine.length && depth > 0) {
    if (trimmedLine[p] === "\\" && p + 1 < trimmedLine.length) {
      p += 2;
      continue;
    }
    if (trimmedLine[p] === "(") depth++;
    else if (trimmedLine[p] === ")") depth--;
    if (depth === 0) break;
    p++;
  }
  if (depth !== 0 || p !== trimmedLine.length - 1) return null;
  let alt = trimmedLine.slice(2, closeBracket);
  let width = 0;
  let height = 0;
  const pipeIdx = alt.lastIndexOf("|");
  if (pipeIdx >= 0) {
    const parsed = parseDimensionMeta(alt.slice(pipeIdx + 1));
    if (parsed) {
      width = parsed.width;
      height = parsed.height;
      alt = alt.slice(0, pipeIdx).trim();
    }
  }
  const src = parseMarkdownImageTarget(trimmedLine.slice(closeBracket + 2, p));
  if (!src) return null;
  return { alt, src, width, height };
}

function sanitizeSvgStyleText(cssText) {
  return String(cssText || "")
    .replace(/javascript\s*:/gi, "")
    .replace(/vbscript\s*:/gi, "")
    .replace(/expression\s*\(/gi, "")
    .replace(/@import\b[^;]*(;|$)/gi, "")
    .replace(/behavior\s*:/gi, "")
    .replace(/-moz-binding\s*:/gi, "")
    .replace(/url\(\s*['"]?\s*(?:javascript|vbscript|file):[^)]*\)/gi, "none");
}

function isSafeSvgHref(rawVal) {
  const normalized = String(rawVal || "").replace(/[\u0000-\u0020]+/g, "").toLowerCase();
  if (!normalized) return false;
  if (/^(javascript|vbscript|file):/i.test(normalized)) return false;
  if (normalized.startsWith("data:")) {
    return /^data:image\/(png|jpe?g|gif|webp|bmp);/i.test(normalized);
  }
  return true;
}

function sanitizeSvgElementTree(svgEl) {
  const forbiddenTags = new Set([
    "script", "iframe", "object", "embed", "applet", "meta", "link", "base",
    "form", "input", "button", "textarea", "select", "audio", "video"
  ]);
  const walk = (node) => {
    const children = Array.from(node.children || []);
    for (const child of children) {
      const tag = (child.localName || child.tagName || "").toLowerCase();
      if (forbiddenTags.has(tag)) {
        child.remove();
        continue;
      }
      if (tag === "style") {
        child.textContent = sanitizeSvgStyleText(child.textContent);
      }
      for (const attr of Array.from(child.attributes || [])) {
        const name = attr.name.toLowerCase();
        if (name.startsWith("on") || name === "srcdoc" || name === "formaction" || name === "xlink:actuate" || name === "xlink:show") {
          child.removeAttribute(attr.name);
          continue;
        }
        if (name === "href" || name === "xlink:href" || name === "src" || name === "action") {
          if (!isSafeSvgHref(attr.value)) {
            child.removeAttribute(attr.name);
          }
          continue;
        }
        if (name === "style") {
          child.setAttribute(attr.name, sanitizeSvgStyleText(attr.value));
        }
      }
      walk(child);
    }
  };
  for (const attr of Array.from(svgEl.attributes || [])) {
    const name = attr.name.toLowerCase();
    if (name.startsWith("on") || name === "srcdoc" || name === "formaction") {
      svgEl.removeAttribute(attr.name);
    } else if (name === "style") {
      svgEl.setAttribute(attr.name, sanitizeSvgStyleText(attr.value));
    }
  }
  walk(svgEl);
}

function sanitizeSvgMarkup(rawSvg) {
  let text = String(rawSvg || "").trim();
  if (!text) return "";
  text = text.replace(/^(?:\s*<\?xml[\s\S]*?\?>\s*)+/i, "");
  text = text.replace(/^(?:\s*<!DOCTYPE[\s\S]*?>\s*)+/i, "").trim();
  if (!/^<svg(?=\s|>|\/)/i.test(text) || !/<\/svg>\s*$/i.test(text)) {
    return "";
  }
  let prepared = text.replace(/^<svg\b([^>]*)>/i, (full, attrs) => {
    let nextAttrs = attrs;
    if (!/\bxmlns\s*=/i.test(nextAttrs)) {
      nextAttrs += ' xmlns="http://www.w3.org/2000/svg"';
    }
    if (/\bxlink:/i.test(text) && !/\bxmlns:xlink\s*=/i.test(nextAttrs)) {
      nextAttrs += ' xmlns:xlink="http://www.w3.org/1999/xlink"';
    }
    return `<svg${nextAttrs}>`;
  });

  let svgEl = null;
  try {
    const doc = new DOMParser().parseFromString(prepared, "image/svg+xml");
    if (!doc.querySelector("parsererror") && doc.documentElement && doc.documentElement.tagName.toLowerCase() === "svg") {
      svgEl = doc.documentElement;
    }
  } catch {}

  if (!svgEl) {
    try {
      const tpl = document.createElement("template");
      tpl.innerHTML = prepared;
      const found = tpl.content.querySelector("svg");
      if (found) {
        if (!found.getAttribute("xmlns")) {
          found.setAttribute("xmlns", "http://www.w3.org/2000/svg");
        }
        svgEl = found;
      }
    } catch {}
  }
  if (!svgEl) return "";

  sanitizeSvgElementTree(svgEl);
  if (!svgEl.hasAttribute("width") && !svgEl.hasAttribute("height")) {
    const vb = (svgEl.getAttribute("viewBox") || "").trim().split(/[\s,]+/);
    if (vb.length === 4) {
      const vbW = parseFloat(vb[2]);
      const vbH = parseFloat(vb[3]);
      if (Number.isFinite(vbW) && vbW > 0 && Number.isFinite(vbH) && vbH > 0) {
        svgEl.setAttribute("width", String(vbW));
      }
    }
  }
  return new XMLSerializer().serializeToString(svgEl);
}

function svgElementToDataUrl(svgEl) {
  if (!svgEl) return "";
  const clone = svgEl.cloneNode(true);
  if (!clone.getAttribute("xmlns")) {
    clone.setAttribute("xmlns", "http://www.w3.org/2000/svg");
  }
  const xml = new XMLSerializer().serializeToString(clone);
  return `data:image/svg+xml;charset=utf-8,${encodeURIComponent(xml)}`;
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
  constructor(src, alt, width = 0, height = 0) {
    super();
    this.src = src;
    this.alt = alt;
    this.width = width;
    this.height = height;
  }
  eq(other) {
    return (
      other.src === this.src &&
      other.alt === this.alt &&
      other.width === this.width &&
      other.height === this.height
    );
  }
  toDOM() {
    const img = document.createElement("img");
    img.className = "cm-widget-img";
    img.src = resolveAssetUrl(this.src);
    img.alt = this.alt || "";
    if (this.width > 0) {
      img.style.width = `${this.width}px`;
    }
    if (this.height > 0) {
      img.style.height = `${this.height}px`;
    }
    img.addEventListener("click", () => openLightbox(img.src));
    return img;
  }
}

class SvgWidget extends WidgetType {
  constructor(rawSvg, sanitizedSvg) {
    super();
    this.rawSvg = rawSvg;
    this.sanitizedSvg = sanitizedSvg;
  }
  eq(other) {
    return other.sanitizedSvg === this.sanitizedSvg;
  }
  toDOM() {
    const wrap = document.createElement("div");
    wrap.className = "cm-widget-svg mo-svg-block";
    wrap.innerHTML = this.sanitizedSvg;
    const zoomBtn = document.createElement("button");
    zoomBtn.type = "button";
    zoomBtn.className = "mo-svg-zoom-btn";
    zoomBtn.title = "放大查看 SVG";
    zoomBtn.textContent = "⤢";
    zoomBtn.addEventListener("mousedown", (ev) => {
      ev.preventDefault();
      ev.stopPropagation();
    });
    zoomBtn.addEventListener("click", (ev) => {
      ev.preventDefault();
      ev.stopPropagation();
      const svgEl = wrap.querySelector("svg");
      if (svgEl) openLightbox(svgElementToDataUrl(svgEl));
    });
    wrap.appendChild(zoomBtn);
    return wrap;
  }
}

const setModeRefreshEffect = StateEffect.define();

function buildFrontmatterHideDecorations(state) {
  if (currentMode !== "live" || state.doc.lines < 1) {
    return Decoration.none;
  }
  const ranges = [];
  let scanFromLine = 1;

  if (state.doc.lines >= 2 && state.doc.line(1).text.trim() === "---") {
    let closeLine = null;
    const maxCheck = Math.min(state.doc.lines, 256);
    for (let ln = 2; ln <= maxCheck; ln++) {
      const line = state.doc.line(ln);
      const t = line.text.trim();
      if (t === "---" || t === "...") {
        closeLine = line;
        break;
      }
    }
    if (closeLine) {
      let hideTo = closeLine.to;
      scanFromLine = closeLine.number + 1;
      if (closeLine.number < state.doc.lines) {
        hideTo = closeLine.to + 1;
        const nextLine = state.doc.line(closeLine.number + 1);
        if (nextLine.text.trim() === "" && nextLine.number < state.doc.lines) {
          hideTo = nextLine.to + 1;
          scanFromLine = nextLine.number + 1;
        }
      }
      if (hideTo > 0) {
        ranges.push(Decoration.replace({}).range(0, hideTo));
      }
    }
  }

  for (let ln = scanFromLine; ln <= state.doc.lines; ln++) {
    const line = state.doc.line(ln);
    const trimmed = line.text.trim();
    if (/^(`{3,}|~{3,})\s*calendar-nav\s*$/i.test(trimmed)) {
      const fenceChar = trimmed[0];
      const fenceLen = trimmed.match(/^`+|^~+/)[0].length;
      let endLine = null;
      for (let k = ln + 1; k <= state.doc.lines; k++) {
        const cur = state.doc.line(k);
        const ct = cur.text.trim();
        if (ct.length >= fenceLen && ct === fenceChar.repeat(ct.length)) {
          endLine = cur;
          break;
        }
      }
      if (endLine) {
        let endTo = endLine.to;
        if (endLine.number < state.doc.lines) {
          endTo = endLine.to + 1;
          const after = state.doc.line(endLine.number + 1);
          if (after.text.trim() === "" && after.number < state.doc.lines) {
            endTo = after.to + 1;
            ln = after.number;
          } else {
            ln = endLine.number;
          }
        } else {
          ln = endLine.number;
        }
        if (line.from < endTo) {
          ranges.push(Decoration.replace({}).range(line.from, endTo));
        }
      }
    }
  }

  return ranges.length ? Decoration.set(ranges) : Decoration.none;
}

const frontmatterHideField = StateField.define({
  create: (state) => buildFrontmatterHideDecorations(state),
  update(value, tr) {
    const refresh = tr.effects.some((e) => e.is(setModeRefreshEffect));
    if (tr.docChanged || refresh) {
      return buildFrontmatterHideDecorations(tr.state);
    }
    return value;
  },
  provide: (f) => EditorView.decorations.from(f)
});

function countSvgTagDelta(lineText) {
  const opens = (lineText.match(/<svg(?=\s|>|\/)/gi) || []).length;
  const closes = (lineText.match(/<\/svg>/gi) || []).length;
  return opens - closes;
}

function buildSvgBlockDecorations(state) {
  if (currentMode !== "live") {
    return Decoration.none;
  }
  const activeRanges = state.selection.ranges.map((r) => ({
    fromLine: state.doc.lineAt(r.from).number,
    toLine: state.doc.lineAt(r.to).number
  }));
  const overlapsSelection = (startLn, endLn) =>
    activeRanges.some((r) => r.fromLine <= endLn && r.toLine >= startLn);

  const builder = new RangeSetBuilder();
  const totalLines = state.doc.lines;
  let ln = 1;

  if (totalLines >= 1 && state.doc.line(1).text.trim() === "---") {
    ln = 2;
    while (ln <= totalLines) {
      const t = state.doc.line(ln).text.trim();
      if (t === "---" || t === "...") {
        ln++;
        break;
      }
      ln++;
    }
  }

  while (ln <= totalLines) {
    const lineObj = state.doc.line(ln);
    const trimmed = lineObj.text.trim();

    const fenceMatch = /^(`{3,}|~{3,})(.*)$/.exec(trimmed);
    if (fenceMatch) {
      const fenceChar = fenceMatch[1][0];
      const fenceLen = fenceMatch[1].length;
      const lang = fenceMatch[2].trim().toLowerCase();
      const startLn = ln;
      const codeLines = [];
      ln++;
      while (ln <= totalLines) {
        const curTrim = state.doc.line(ln).text.trim();
        if (curTrim.length >= fenceLen && curTrim === fenceChar.repeat(curTrim.length)) {
          break;
        }
        codeLines.push(state.doc.line(ln).text);
        ln++;
      }
      const endLn = Math.min(ln, totalLines);
      if (lang === "svg") {
        const sanitized = sanitizeSvgMarkup(codeLines.join("\n"));
        if (sanitized && !overlapsSelection(startLn, endLn)) {
          builder.add(
            state.doc.line(startLn).from,
            state.doc.line(endLn).to,
            Decoration.replace({ widget: new SvgWidget(codeLines.join("\n"), sanitized), block: true })
          );
        }
      }
      ln = endLn + 1;
      continue;
    }

    const startsRawSvg =
      /^<svg(?=\s|>|\/)/i.test(trimmed) ||
      (/^<\?xml\b/i.test(trimmed) &&
        ((/<svg(?=\s|>|\/)/i.test(trimmed)) ||
          (ln + 1 <= totalLines && /^<svg(?=\s|>|\/)/i.test(state.doc.line(ln + 1).text.trim()))));

    if (startsRawSvg) {
      const startLn = ln;
      const svgLines = [];
      let depth = 0;
      let sawOpen = false;
      while (ln <= totalLines && svgLines.length < 2000) {
        const curText = state.doc.line(ln).text;
        svgLines.push(curText);
        if (/<svg(?=\s|>|\/)/i.test(curText)) sawOpen = true;
        depth += countSvgTagDelta(curText);
        if (sawOpen && depth <= 0 && /<\/svg>/i.test(curText)) {
          break;
        }
        ln++;
      }
      const endLn = Math.min(ln, totalLines);
      const rawSvg = svgLines.join("\n");
      const sanitized = sanitizeSvgMarkup(rawSvg);
      if (sanitized && !overlapsSelection(startLn, endLn)) {
        builder.add(
          state.doc.line(startLn).from,
          state.doc.line(endLn).to,
          Decoration.replace({ widget: new SvgWidget(rawSvg, sanitized), block: true })
        );
      }
      ln = endLn + 1;
      continue;
    }

    ln++;
  }
  return builder.finish();
}

const svgBlockField = StateField.define({
  create(state) {
    return buildSvgBlockDecorations(state);
  },
  update(value, tr) {
    const refresh = tr.effects.some((e) => e.is(setModeRefreshEffect));
    if (tr.docChanged || tr.selection || refresh) {
      return buildSvgBlockDecorations(tr.state);
    }
    return value;
  },
  provide: (f) => EditorView.decorations.from(f)
});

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
          return;
        }
        const card = ev.target.closest(".mo-base-card");
        if (card) {
          const target = card.getAttribute("data-target") || "";
          if (target) host?.onWikilinkClicked?.(target, "");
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
            const dims = parts[1] ? parseDimensionMeta(parts[1]) : null;
            builder.add(
              line.from,
              line.to,
              Decoration.replace({
                widget: new ImageWidget(target, target, dims ? dims.width : 0, dims ? dims.height : 0)
              })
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

        const mdImg = parseStandaloneMarkdownImage(trimmed);
        if (mdImg) {
          builder.add(
            line.from,
            line.to,
            Decoration.replace({
              widget: new ImageWidget(mdImg.src, mdImg.alt, mdImg.width, mdImg.height)
            })
          );
          pos = line.to + 1;
          continue;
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
  const placeholders = [];
  const stash = (html) => {
    const token = `\uE000MO_PH_${placeholders.length}\uE001`;
    placeholders.push(html);
    return token;
  };

  let text = String(raw || "");

  // 1. Stash inline code spans first so `<svg>` inside backticks remains literal code
  text = text.replace(/`([^`\n]+)`/g, (_, code) => stash(`<code class="mo-code">${escapeHtml(code)}</code>`));

  // 2. Stash inline <svg>...</svg> elements before HTML escaping
  text = text.replace(/<svg(?=\s|>|\/)[\s\S]*?<\/svg>/gi, (match) => {
    const sanitized = sanitizeSvgMarkup(match);
    if (!sanitized) return match;
    return stash(`<span class="mo-svg-inline" title="点击放大查看">${sanitized}</span>`);
  });

  // 3. Stash standard Markdown images ![alt](url) with balanced parentheses
  let imgOut = "";
  for (let i = 0; i < text.length; ) {
    if (text[i] === "!" && text[i + 1] === "[") {
      const closeBracket = text.indexOf("]", i + 2);
      if (closeBracket >= i + 2 && text[closeBracket + 1] === "(") {
        let depth = 1;
        let p = closeBracket + 2;
        while (p < text.length && depth > 0) {
          if (text[p] === "\\" && p + 1 < text.length) {
            p += 2;
            continue;
          }
          if (text[p] === "(") depth++;
          else if (text[p] === ")") depth--;
          if (depth === 0) break;
          p++;
        }
        if (depth === 0 && p < text.length) {
          const renderedImg = buildMarkdownImageHtml(
            text.slice(i + 2, closeBracket),
            text.slice(closeBracket + 2, p)
          );
          if (renderedImg) {
            imgOut += stash(renderedImg);
            i = p + 1;
            continue;
          }
        }
      }
    }
    imgOut += text[i];
    i++;
  }
  text = imgOut;

  // 4. Stash Obsidian image & note embeds ![[...]]
  text = text.replace(/!\[\[([^\]]+)\]\]/g, (_, inner) => {
    const parts = inner.split("|");
    const target = parts[0].trim();
    const meta = (parts[1] || "").trim();
    if (!isImageTarget(target)) {
      const spec = parseEmbedSpec(inner);
      return stash(
        `<a href="#" class="wikilink" data-target="${escapeHtml(spec.target)}" data-anchor="${escapeHtml(spec.anchor)}">${escapeHtml(spec.key || inner)}</a>`
      );
    }
    const dims = parseDimensionMeta(meta);
    const styleParts = [];
    if (dims && dims.width > 0) styleParts.push(`width:${dims.width}px`);
    if (dims && dims.height > 0) styleParts.push(`height:${dims.height}px`);
    const styleAttr = styleParts.length > 0 ? ` style="${styleParts.join(";")}"` : "";
    return stash(`<img src="${escapeHtml(resolveAssetUrl(target))}" alt="${escapeHtml(target)}"${styleAttr} />`);
  });

  // 5. Escape remaining plain text
  let out = escapeHtml(text);

  // 6. Stash inline KaTeX and links so underscores/hashes in attributes aren't re-formatted
  out = out.replace(/\$([^$\n]+)\$/g, (_, tex) => {
    try {
      return stash(katex.renderToString(tex, { displayMode: false, throwOnError: false }));
    } catch {
      return `$${tex}$`;
    }
  });
  out = out.replace(/\[\[([^\]]+)\]\]/g, (_, inner) => {
    const [left, alias] = inner.split("|");
    const [target, anchor] = (left || "").split("#");
    const cleanTarget = (target || "").trim();
    const cleanAnchor = (anchor || "").trim();
    const label = (alias || "").trim() || inner.trim();
    const exists = !cleanTarget || knownTitles.has(normalizeTitleKey(cleanTarget));
    return stash(
      `<a href="#" class="${exists ? "wikilink" : "wikilink dangling"}" data-target="${escapeHtml(cleanTarget)}" data-anchor="${escapeHtml(cleanAnchor)}">${escapeHtml(label)}</a>`
    );
  });
  out = out.replace(/\[([^\]]+)\]\(([^)\s]+)\)/g, (_, label, url) =>
    stash(`<a href="${escapeHtml(url)}" class="ext-link">${label}</a>`)
  );

  // 7. Inline formatting & tags
  out = out.replace(/\*\*([^*]+)\*\*/g, "<strong>$1</strong>");
  out = out.replace(/(?<!\*)\*([^*]+)\*(?!\*)/g, "<em>$1</em>");
  out = out.replace(/(^|[\s(])_([^_\n]+)_/g, "$1<em>$2</em>");
  out = out.replace(/==([^=]+)==/g, '<mark class="mo-mark">$1</mark>');
  out = out.replace(/~~([^~]+)~~/g, "<del>$1</del>");
  out = out.replace(/(^|\s)#([\p{L}\p{N}_/-]+)/gu, '$1<span class="mo-tag">#$2</span>');

  // 8. Restore stashed HTML tokens
  return out.replace(/\uE000MO_PH_(\d+)\uE001/g, (_, idxStr) => placeholders[Number(idxStr)] ?? "");
}

function renderBaseCardsHtml(jsonText) {
  let data = null;
  try {
    data = JSON.parse(jsonText);
  } catch {
    return `<pre>${escapeHtml(jsonText)}</pre>`;
  }
  const cols = Array.isArray(data?.columns) ? data.columns : [];
  const rows = Array.isArray(data?.rows) ? data.rows : [];
  const rowPaths = Array.isArray(data?.rowPaths) ? data.rowPaths : [];
  const rowImages = Array.isArray(data?.rowImages) ? data.rowImages : [];
  const cardSize = Math.max(130, Math.min(320, Number(data?.cardSize) || 190));
  const aspect = Math.max(0.25, Math.min(2.5, Number(data?.imageAspectRatio) || 0.75));
  const fit = data?.imageFit === "contain" ? "contain" : "cover";
  const hasImgCol = Boolean(data?.imageProperty);
  const coverHeight = Math.max(52, Math.min(240, Math.round(cardSize * aspect)));

  const cleanText = (s) => String(s || "").replace(/\[\[([^\]|]+)\|([^\]]+)\]\]/g, "$2").replace(/\[\[([^\]]+)\]\]/g, "$1").trim();
  const extractImgToken = (raw) => {
    let t = String(raw || "").trim();
    if (!t || (t.startsWith("{{") && t.endsWith("}}"))) return "";
    if (t.startsWith("![[") && t.endsWith("]]")) t = t.slice(3, -2).trim();
    else if (t.startsWith("[[") && t.endsWith("]]")) t = t.slice(2, -2).trim();
    const pipe = t.indexOf("|");
    if (pipe >= 0) t = t.slice(0, pipe).trim();
    return t;
  };

  if (rows.length === 0) {
    return '<div class="mo-embed-loading">（暂无匹配卡片）</div>';
  }

  const cardsHtml = rows.map((row, idx) => {
    const title = cleanText(row[0]) || rowPaths[idx] || "未命名";
    const relPath = String(rowPaths[idx] || "");
    const linkTarget = relPath.replace(/\.md$/i, "");
    const coverToken = extractImgToken(rowImages[idx]);

    let coverHtml = "";
    if (hasImgCol || coverToken) {
      if (/^#[0-9a-fA-F]{3,8}$/.test(coverToken) || /^rgb\(/i.test(coverToken)) {
        coverHtml = `<div class="mo-base-card-cover" style="height:${coverHeight}px;background:${escapeHtml(coverToken)};"><span>${escapeHtml(title.slice(0, 1))}</span></div>`;
      } else if (coverToken) {
        const src = /^https?:\/\//i.test(coverToken) ? coverToken : resolveAssetUrl(coverToken);
        coverHtml = `<div class="mo-base-card-cover" style="height:${coverHeight}px;"><img src="${escapeHtml(src)}" alt="${escapeHtml(title)}" style="object-fit:${fit};" /></div>`;
      } else {
        coverHtml = `<div class="mo-base-card-cover mo-base-card-cover-empty" style="height:${coverHeight}px;"><span>${escapeHtml(title.slice(0, 1))}</span></div>`;
      }
    }

    const propsHtml = [];
    for (let c = 1; c < cols.length && c < row.length && propsHtml.length < 4; c++) {
      const val = cleanText(row[c]);
      if (!val) continue;
      propsHtml.push(`<div class="mo-base-card-prop"><span>${escapeHtml(cols[c])}:</span> ${escapeHtml(val)}</div>`);
    }

    return `<div class="mo-base-card" data-target="${escapeHtml(linkTarget)}">${coverHtml}<div class="mo-base-card-body"><div class="mo-base-card-title"><a href="#" class="wikilink" data-target="${escapeHtml(linkTarget)}" data-anchor="">${escapeHtml(title)}</a></div>${propsHtml.join("")}</div></div>`;
  }).join("");

  return `<div class="mo-base-cards-grid" style="--mo-card-size:${cardSize}px;">${cardsHtml}</div>`;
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

    const fenceMatch = /^(`{3,}|~{3,})(.*)$/.exec(trimmed);
    if (fenceMatch) {
      const fenceChar = fenceMatch[1][0];
      const fenceLen = fenceMatch[1].length;
      const lang = fenceMatch[2].trim();
      const codeLines = [];
      i++;
      while (i < lines.length) {
        const curTrim = lines[i].trim();
        if (curTrim.length >= fenceLen && curTrim === fenceChar.repeat(curTrim.length)) {
          break;
        }
        codeLines.push(lines[i]);
        i++;
      }
      i++;
      const codeText = codeLines.join("\n");
      if (lang.toLowerCase() === "calendar-nav") {
        continue;
      } else if (lang.toLowerCase() === "miniobsidian-base-cards") {
        parts.push(renderBaseCardsHtml(codeText));
      } else if (lang.toLowerCase() === "mermaid") {
        parts.push(`<div class="mo-mermaid-wrap"><div class="mermaid">${escapeHtml(codeText)}</div></div>`);
      } else if (lang.toLowerCase() === "svg") {
        const sanitizedSvg = sanitizeSvgMarkup(codeText);
        let highlighted = escapeHtml(codeText);
        try {
          highlighted = hljs.getLanguage("xml")
            ? hljs.highlight(codeText, { language: "xml" }).value
            : hljs.highlightAuto(codeText).value;
        } catch {}
        if (sanitizedSvg) {
          parts.push(
            `<div class="mo-svg-card"><div class="mo-code-header"><span>svg</span><div class="mo-code-header-actions"><button type="button" class="mo-svg-toggle-btn">源码</button><button type="button" class="mo-copy-btn" data-code="${escapeHtml(codeText)}">复制</button></div></div><div class="mo-svg-block">${sanitizedSvg}</div><pre class="mo-svg-source" hidden><code>${highlighted}</code></pre></div>`
          );
        } else {
          parts.push(
            `<div class="mo-code-block"><div class="mo-code-header"><span>svg</span><button type="button" class="mo-copy-btn" data-code="${escapeHtml(codeText)}">复制</button></div><pre><code>${highlighted}</code></pre></div>`
          );
        }
      } else {
        let highlighted = escapeHtml(codeText);
        try {
          highlighted = lang && hljs.getLanguage(lang)
            ? hljs.highlight(codeText, { language: lang }).value
            : hljs.highlightAuto(codeText).value;
        } catch {}
        parts.push(
          `<div class="mo-code-block"><div class="mo-code-header"><span>${escapeHtml(lang || "text")}</span><button type="button" class="mo-copy-btn" data-code="${escapeHtml(codeText)}">复制</button></div><pre><code>${highlighted}</code></pre></div>`
        );
      }
      continue;
    }

    const startsBlockSvg =
      /^<svg(?=\s|>|\/)/i.test(trimmed) ||
      (/^<\?xml\b/i.test(trimmed) &&
        ((/<svg(?=\s|>|\/)/i.test(trimmed)) ||
          (i + 1 < lines.length && /^<svg(?=\s|>|\/)/i.test(lines[i + 1].trim()))));
    if (startsBlockSvg) {
      let j = i;
      const svgLines = [];
      let depth = 0;
      let sawOpen = false;
      while (j < lines.length && svgLines.length < 2000) {
        const curLine = lines[j];
        svgLines.push(curLine);
        if (/<svg(?=\s|>|\/)/i.test(curLine)) sawOpen = true;
        depth += countSvgTagDelta(curLine);
        if (sawOpen && depth <= 0 && /<\/svg>/i.test(curLine)) {
          j++;
          break;
        }
        j++;
      }
      const sanitizedSvg = sanitizeSvgMarkup(svgLines.join("\n"));
      if (sanitizedSvg) {
        parts.push(`<div class="mo-svg-block">${sanitizedSvg}</div>`);
        i = j;
        continue;
      }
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
      if (depth === 0) {
        parts.push(
          `<h${lvl} class="mo-heading" data-level="${lvl}" data-line="${i}"><button type="button" class="mo-heading-fold" title="折叠/展开标题" aria-label="折叠/展开标题"><svg viewBox="0 0 16 16" width="12" height="12" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round"><polyline points="4 6 8 10 12 6"/></svg></button><span class="mo-heading-text">${renderInlineReading(hm[2])}</span></h${lvl}>`
        );
      } else {
        parts.push(`<h${lvl}>${renderInlineReading(hm[2])}</h${lvl}>`);
      }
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
        const innerMd = qLines.slice(1).join("\n");
        const bodyHtml = depth < 2
          ? renderMarkdownBodyHtml(innerMd, depth + 1)
          : qLines.slice(1).map((l) => `<p>${renderInlineReading(l)}</p>`).join("");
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

function syncReadingHeadingVisibility() {
  const pane = document.getElementById("reading-pane");
  if (!pane) return;
  let collapsedLevel = Infinity;
  for (const el of Array.from(pane.children)) {
    if (el.classList.contains("mo-heading")) {
      const lvl = Number(el.getAttribute("data-level")) || 6;
      if (lvl <= collapsedLevel) {
        collapsedLevel = Infinity;
      }
      el.hidden = collapsedLevel !== Infinity;
      if (!el.hidden && el.classList.contains("is-collapsed")) {
        collapsedLevel = lvl;
      }
    } else {
      el.hidden = collapsedLevel !== Infinity;
    }
  }
}

async function renderReadingPane() {
  const pane = document.getElementById("reading-pane");
  if (!pane || currentMode !== "reading") return;
  pane.innerHTML = renderMarkdownBodyHtml(currentContent, 0);
  syncReadingHeadingVisibility();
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

let appliedNoteCssClasses = [];

function extractYamlCssClasses(mdText) {
  const normalized = String(mdText || "").replace(/\r\n/g, "\n");
  const lines = normalized.split("\n");
  if ((lines[0] || "").trim() !== "---") return [];

  let fmEnd = -1;
  for (let i = 1; i < lines.length && i < 256; i++) {
    const t = lines[i].trim();
    if (t === "---" || t === "...") {
      fmEnd = i;
      break;
    }
  }
  if (fmEnd < 0) return [];

  const rawClasses = [];
  for (let i = 1; i < fmEnd; i++) {
    const line = lines[i];
    const m = /^cssclass(?:es)?:\s*(.*)$/i.exec(line.trim());
    if (!m) continue;
    const val = m[1].trim();
    if (val) {
      const cleaned = val.replace(/^\[/, "").replace(/\]$/, "");
      for (const tok of cleaned.split(/[\s,]+/)) {
        const c = tok.replace(/^["']|["']$/g, "").trim();
        if (c) rawClasses.push(c);
      }
    } else {
      for (let j = i + 1; j < fmEnd; j++) {
        const sub = lines[j];
        if (!/^\s+/.test(sub)) break;
        const item = /^\s*-\s+(.+)$/.exec(sub);
        if (item) {
          const c = item[1].replace(/^["']|["']$/g, "").trim();
          if (c) rawClasses.push(c);
        }
      }
    }
  }
  return rawClasses.filter((c) => /^[A-Za-z_][A-Za-z0-9_-]*$/.test(c));
}

function applyNoteCssClasses(mdText) {
  const nextClasses = extractYamlCssClasses(mdText);
  const appEl = document.getElementById("app");
  const rdEl = document.getElementById("reading-pane");
  for (const prev of appliedNoteCssClasses) {
    appEl?.classList.remove(prev);
    rdEl?.classList.remove(prev);
  }
  for (const cls of nextClasses) {
    appEl?.classList.add(cls);
    rdEl?.classList.add(cls);
  }
  appliedNoteCssClasses = nextClasses;
}

function setZoomScale(next, notifyHost = false) {
  currentZoom = Math.min(2.2, Math.max(0.6, Math.round(next * 100) / 100));
  document.documentElement.style.setProperty("--editor-zoom", String(currentZoom));
  if (notifyHost) {
    host?.onZoomChanged?.(currentZoom);
  }
  return true;
}

const hotkeyCompartment = new Compartment();

const DEFAULT_EDITOR_KEYMAP = {
  "editor:set-heading-1": ["Ctrl-1"],
  "editor:set-heading-2": ["Ctrl-2"],
  "editor:set-heading-3": ["Ctrl-3"],
  "editor:set-heading-4": ["Ctrl-4"],
  "editor:set-heading-5": ["Ctrl-5"],
  "editor:set-heading-6": ["Ctrl-6"],
  "editor:swap-line-up": ["Ctrl-ArrowUp"],
  "editor:swap-line-down": ["Ctrl-ArrowDown"],
  "editor:delete-paragraph": ["Ctrl-d"],
  "editor:toggle-bold": ["Ctrl-b"],
  "editor:toggle-italics": ["Ctrl-i"],
  "editor:toggle-highlight": ["Ctrl-Shift-h"],
  "editor:insert-link": ["Ctrl-k"],
  "editor:open-search": ["Ctrl-f"],
  "editor:open-search-replace": ["Ctrl-h"]
};

function buildDynamicEditorKeymap(keymapObj) {
  const map = { ...DEFAULT_EDITOR_KEYMAP, ...(keymapObj || {}) };
  const handlers = {
    "editor:set-heading-1": () => applyHeadingLevel(1),
    "editor:set-heading-2": () => applyHeadingLevel(2),
    "editor:set-heading-3": () => applyHeadingLevel(3),
    "editor:set-heading-4": () => applyHeadingLevel(4),
    "editor:set-heading-5": () => applyHeadingLevel(5),
    "editor:set-heading-6": () => applyHeadingLevel(6),
    "editor:swap-line-up": () => moveSingleLine(-1),
    "editor:swap-line-down": () => moveSingleLine(1),
    "editor:delete-paragraph": () => deleteCurrentLine(),
    "editor:toggle-bold": () => wrapSelection("**", "**"),
    "editor:toggle-italics": () => wrapSelection("*", "*"),
    "editor:toggle-highlight": () => wrapSelection("==", "=="),
    "editor:insert-link": () => wrapSelection("[", "](url)"),
    "editor:open-search": () => (view ? openSearchPanel(view) : false),
    "editor:open-search-replace": () => openReplacePanel()
  };

  const bindings = [];
  for (const [cmdId, runner] of Object.entries(handlers)) {
    const keys = Array.isArray(map[cmdId]) ? map[cmdId] : [];
    for (const keySpec of keys) {
      if (keySpec && typeof keySpec === "string") {
        bindings.push({ key: keySpec, run: runner });
      }
    }
  }
  return keymap.of(bindings);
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
    { key: "Ctrl-=", run: () => setZoomScale(currentZoom + 0.1, true) },
    { key: "Ctrl--", run: () => setZoomScale(currentZoom - 0.1, true) },
    { key: "Ctrl-0", run: () => setZoomScale(1.0, true) },
    { key: "Ctrl-Shift-ArrowUp", run: () => moveOutlinerSubtree(-1) },
    { key: "Ctrl-Shift-ArrowDown", run: () => moveOutlinerSubtree(1) },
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
        markdownHeadingFoldService,
        foldGutter({ markerDOM: buildFoldMarkerDom }),
        markdown(),
        search(),
        flashLineField,
        frontmatterHideField,
        svgBlockField,
        livePreviewPlugin,
        hotkeyCompartment.of(buildDynamicEditorKeymap(null)),
        customKeys,
        EditorView.updateListener.of((update) => {
          if (update.docChanged) {
            currentContent = update.state.doc.toString();
            if (currentContent.startsWith("---")) {
              applyNoteCssClasses(currentContent);
            }
            clearTimeout(headerSyncTimer);
            headerSyncTimer = setTimeout(() => refreshDocHeader(), 180);
            if (!suppressEmit) {
              host?.onContentChanged?.(currentContent);
              maybeShowCompletion();
            }
          }
          if (update.selectionSet && !suppressEmit && currentMode !== "reading") {
            const ln = update.state.doc.lineAt(update.state.selection.main.head).number - 1;
            emitActiveLine(ln);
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

function refreshDocHeader() {
  const container = document.getElementById("doc-header");
  if (!container) return;
  renderDocHeader({
    container,
    relPath: currentRelPath,
    title: currentTitle,
    content: currentContent,
    mode: currentMode,
    propertyTypes,
    onRename: (nextTitle) => {
      if (nextTitle && nextTitle !== currentTitle) {
        host?.onRenameRequested?.(nextTitle);
      }
    },
    onFrontmatterChange: (nextMd) => {
      if (!view) return;
      if (view.state.doc.toString() !== nextMd) {
        view.dispatch({ changes: { from: 0, to: view.state.doc.length, insert: nextMd } });
      }
      currentContent = nextMd;
      if (currentMode === "reading") {
        renderReadingPane();
      }
      requestAnimationFrame(() => refreshDocHeader());
    },
    onJournalDateClick: (isoDate) => {
      if (isoDate) {
        host?.onJournalDateClicked?.(isoDate);
      }
    },
    onPropertyTypeChange: (key, nextType) => {
      if (key && nextType) {
        propertyTypes = { ...propertyTypes, [key]: nextType };
        host?.onPropertyTypeChanged?.(key, nextType);
      }
    }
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
    if (view) view.dispatch({ effects: setModeRefreshEffect.of(currentMode) });
  }
  refreshDocHeader();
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
      lastEmittedActiveLine = -1;
      document.getElementById("doc-scroll")?.scrollTo(0, 0);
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
    applyNoteCssClasses(currentContent);
    syncModeUi();
  },
  setPropertyTypes(typesObj) {
    propertyTypes = typesObj && typeof typesObj === "object" ? typesObj : {};
    refreshDocHeader();
  },
  setMode(mode) {
    currentMode = mode || "live";
    syncModeUi();
  },
  setTheme(theme) {
    if (!theme) return;
    document.body.classList.toggle("theme-dark", Boolean(theme.dark));
    document.body.classList.toggle("theme-light", !theme.dark);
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
    setZoomScale(scale || 1, false);
  },
  setReadableLineLength(enabled) {
    readableLineLength = enabled !== false;
    document.body.classList.toggle("mo-full-width", !readableLineLength);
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
    if (lineNumber < 0) return;
    if (currentMode === "reading") {
      const headings = Array.from(document.querySelectorAll("#reading-pane > .mo-heading[data-line]"));
      let targetEl = null;
      for (const h of headings) {
        const hl = parseInt(h.getAttribute("data-line") || "-1", 10);
        if (hl === lineNumber) {
          targetEl = h;
          break;
        }
        if (hl >= 0 && hl <= lineNumber) {
          targetEl = h;
        }
      }
      if (targetEl) {
        if (targetEl.hidden) {
          const targetIdx = headings.indexOf(targetEl);
          let curLevel = Number(targetEl.getAttribute("data-level")) || 6;
          for (let idx = targetIdx - 1; idx >= 0; idx--) {
            const anc = headings[idx];
            const ancLvl = Number(anc.getAttribute("data-level")) || 6;
            if (ancLvl < curLevel) {
              anc.classList.remove("is-collapsed");
              curLevel = ancLvl;
            }
          }
          syncReadingHeadingVisibility();
        }
        targetEl.scrollIntoView({ behavior: "smooth", block: "start" });
        targetEl.classList.add("mo-flash-line");
        setTimeout(() => targetEl.classList.remove("mo-flash-line"), 900);
        emitActiveLine(lineNumber);
      }
      return;
    }
    if (!view) return;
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
    emitActiveLine(ln - 1);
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
  invalidateEmbeds(suffixFilter) {
    const suffix = String(suffixFilter || "").trim().toLowerCase();
    const shouldDrop = (key) => {
      if (!suffix) return true;
      const target = String(key || "").split("#")[0].trim().toLowerCase();
      return target.endsWith(suffix);
    };
    let removed = false;
    for (const k of Array.from(embedCache.keys())) {
      if (shouldDrop(k)) {
        embedCache.delete(k);
        removed = true;
      }
    }
    for (const k of Array.from(embedRequestedKeys.values())) {
      if (shouldDrop(k)) {
        embedRequestedKeys.delete(k);
        removed = true;
      }
    }
    if (!removed) return;
    if (currentMode === "reading") {
      renderReadingPane();
    } else if (view && currentMode === "live") {
      view.dispatch({ effects: setEmbedRefreshEffect.of("__invalidate__") });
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
  setHotkeys(keymapObj) {
    if (view) {
      view.dispatch({ effects: hotkeyCompartment.reconfigure(buildDynamicEditorKeymap(keymapObj)) });
    }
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
  document.getElementById("app")?.addEventListener("contextmenu", (ev) => {
    ev.preventDefault();
    let selectedText = "";
    let selStart = -1;
    let selLength = 0;
    let canRefactor = false;
    if (currentMode !== "reading" && view) {
      const sel = view.state.selection.main;
      selStart = sel.from;
      selLength = Math.max(0, sel.to - sel.from);
      selectedText = view.state.sliceDoc(sel.from, sel.to);
      canRefactor = selLength > 0;
    } else {
      selectedText = String(window.getSelection?.() || "");
    }
    host?.onContextMenuRequested?.(
      selectedText,
      selStart,
      selLength,
      canRefactor,
      Math.round(ev.screenX),
      Math.round(ev.screenY)
    );
  });
  const rd = document.getElementById("reading-pane");
  document.getElementById("doc-scroll")?.addEventListener("scroll", () => {
    clearTimeout(scrollOutlineTimer);
    scrollOutlineTimer = setTimeout(() => {
      const scroller = document.getElementById("doc-scroll");
      if (!scroller) return;
      const scrollRect = scroller.getBoundingClientRect();
      if (currentMode === "reading") {
        const headings = Array.from(document.querySelectorAll("#reading-pane > .mo-heading[data-line]"))
          .filter((el) => !el.hidden);
        if (headings.length === 0) return;
        let bestLine = parseInt(headings[0].getAttribute("data-line") || "0", 10);
        for (const h of headings) {
          if (h.getBoundingClientRect().top <= scrollRect.top + 88) {
            bestLine = parseInt(h.getAttribute("data-line") || "0", 10);
          } else {
            break;
          }
        }
        emitActiveLine(bestLine);
      } else if (view) {
        const offset = Math.max(0, scrollRect.top - view.contentDOM.getBoundingClientRect().top + 32);
        const blk = view.lineBlockAtHeight(offset);
        emitActiveLine(view.state.doc.lineAt(blk.from).number - 1);
      }
    }, 90);
  }, { passive: true });

  rd.addEventListener("click", (ev) => {
    const foldBtn = ev.target.closest(".mo-heading-fold");
    if (foldBtn) {
      ev.preventDefault();
      ev.stopPropagation();
      const h = foldBtn.closest(".mo-heading");
      if (h) {
        h.classList.toggle("is-collapsed");
        syncReadingHeadingVisibility();
      }
      return;
    }
    const svgToggleBtn = ev.target.closest(".mo-svg-toggle-btn");
    if (svgToggleBtn) {
      const card = svgToggleBtn.closest(".mo-svg-card");
      const previewEl = card?.querySelector(".mo-svg-block");
      const sourceEl = card?.querySelector(".mo-svg-source");
      if (previewEl && sourceEl) {
        const showingSource = !sourceEl.hidden;
        sourceEl.hidden = showingSource;
        previewEl.hidden = !showingSource;
        svgToggleBtn.textContent = showingSource ? "源码" : "预览";
      }
      return;
    }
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
    const card = ev.target.closest(".mo-base-card");
    if (card) {
      const target = card.getAttribute("data-target") || "";
      if (target) host?.onWikilinkClicked?.(target, "");
      return;
    }
    if (ev.target.tagName === "IMG") {
      openLightbox(ev.target.src);
      return;
    }
    const inlineSvg = ev.target.closest(".mo-svg-block svg, .mo-svg-inline svg");
    if (inlineSvg) {
      openLightbox(svgElementToDataUrl(inlineSvg));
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
