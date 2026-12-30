// Unified scrolling document header for MiniObsidian WebEditor:
// 1) Editable Inline Title
// 2) Visual YAML Properties editor (aligned with .obsidian/types.json)
// 3) 3-Day Journal Carousel for daily notes

function escapeHtml(str) {
  return String(str)
    .replace(/&/g, "&amp;")
    .replace(/</g, "&lt;")
    .replace(/>/g, "&gt;")
    .replace(/"/g, "&quot;");
}

function unquoteScalar(v) {
  const s = String(v ?? "").trim();
  if (
    s.length >= 2 &&
    ((s.startsWith('"') && s.endsWith('"')) || (s.startsWith("'") && s.endsWith("'")))
  ) {
    return s.slice(1, -1);
  }
  return s;
}

function formatScalarYaml(v) {
  const s = String(v ?? "");
  if (!s.trim()) return "";
  if (/[:#\[\]{}&*!|>'"%@`]|^\s|\s$/.test(s)) {
    return `"${s.replace(/\\/g, "\\\\").replace(/"/g, '\\"')}"`;
  }
  return s;
}

export function splitFrontmatter(rawText) {
  const text = String(rawText || "").replace(/\r\n/g, "\n").replace(/\r/g, "\n");
  if (!text.startsWith("---\n") && text !== "---") {
    return { hasFrontmatter: false, fmEndOffset: 0, props: [], body: text };
  }
  const lines = text.split("\n");
  let closeIdx = -1;
  for (let i = 1; i < lines.length; i++) {
    const t = lines[i].trim();
    if (t === "---" || t === "...") {
      closeIdx = i;
      break;
    }
  }
  if (closeIdx < 0) {
    return { hasFrontmatter: false, fmEndOffset: 0, props: [], body: text };
  }

  const props = [];
  let active = null;
  for (let i = 1; i < closeIdx; i++) {
    const line = lines[i];
    const itemMatch = /^\s+-\s*(.*)$/.exec(line);
    if (itemMatch && active) {
      active.isList = true;
      const val = unquoteScalar(itemMatch[1]);
      if (val) active.items.push(val);
      continue;
    }
    const kvMatch = /^([A-Za-z0-9_\-\u4e00-\u9fa5. ]+?):\s*(.*)$/.exec(line);
    if (kvMatch) {
      if (active) props.push(active);
      const key = kvMatch[1].trim();
      const rawVal = kvMatch[2].trim();
      if (rawVal.startsWith("[") && rawVal.endsWith("]")) {
        const inner = rawVal.slice(1, -1).trim();
        const items = inner
          ? inner.split(",").map((x) => unquoteScalar(x)).filter(Boolean)
          : [];
        active = { key, value: items.join(", "), isList: true, items };
      } else {
        const val = unquoteScalar(rawVal);
        active = { key, value: val, isList: false, items: val ? [val] : [] };
      }
    }
  }
  if (active) props.push(active);

  let offset = 0;
  for (let i = 0; i <= closeIdx; i++) {
    offset += lines[i].length + (i < lines.length - 1 ? 1 : 0);
  }
  // Consume optional single blank line right after frontmatter when hiding/splitting
  const body = lines.slice(closeIdx + 1).join("\n");
  return { hasFrontmatter: true, fmEndOffset: offset, props, body };
}

export function serializeFrontmatter(props, body, propertyTypes = {}) {
  const cleanProps = (props || []).filter((p) => p && String(p.key || "").trim());
  const cleanBody = String(body || "").replace(/^\n+/, "");
  if (cleanProps.length === 0) {
    return cleanBody;
  }
  const out = ["---"];
  for (const prop of cleanProps) {
    const key = String(prop.key).trim();
    const type = inferPropertyType(key, prop, propertyTypes);
    if (type === "multitext" || prop.isList) {
      const items = (Array.isArray(prop.items) ? prop.items : String(prop.value || "").split(","))
        .map((x) => String(x || "").trim())
        .filter(Boolean);
      if (items.length === 0) {
        out.push(`${key}:`);
      } else {
        out.push(`${key}:`);
        for (const it of items) {
          out.push(`  - ${formatScalarYaml(it)}`);
        }
      }
    } else if (type === "checkbox") {
      const truthy = String(prop.value || "").trim().toLowerCase() === "true";
      out.push(`${key}: ${truthy ? "true" : "false"}`);
    } else {
      const val = String(prop.value || "").trim();
      out.push(val ? `${key}: ${formatScalarYaml(val)}` : `${key}:`);
    }
  }
  out.push("---");
  return cleanBody ? `${out.join("\n")}\n\n${cleanBody}` : `${out.join("\n")}\n`;
}

export function inferPropertyType(key, prop, propertyTypes = {}) {
  const explicit = propertyTypes[key];
  if (explicit === "tags" || explicit === "aliases") return "multitext";
  if (explicit) return explicit;
  const lk = String(key || "").toLowerCase();
  if (lk === "tags" || lk === "tag" || lk === "aliases" || lk === "cssclasses" || prop?.isList) {
    return "multitext";
  }
  if (lk.includes("date") || /^\d{4}[-/]\d{1,2}[-/]\d{1,2}$/.test(String(prop?.value || "").trim())) {
    return "date";
  }
  const lv = String(prop?.value || "").trim().toLowerCase();
  if (lv === "true" || lv === "false") {
    return "checkbox";
  }
  if (lv !== "" && /^-?\d+(?:\.\d+)?$/.test(lv)) {
    return "number";
  }
  return "text";
}

function parseDateIso(raw) {
  const m = /^(\d{4})[-/](\d{1,2})[-/](\d{1,2})$/.exec(String(raw || "").trim());
  if (!m) return null;
  const y = Number(m[1]);
  const mo = Number(m[2]);
  const d = Number(m[3]);
  const dt = new Date(y, mo - 1, d);
  if (dt.getFullYear() !== y || dt.getMonth() !== mo - 1 || dt.getDate() !== d) {
    return null;
  }
  const pad = (n) => String(n).padStart(2, "0");
  return {
    year: y,
    month: mo,
    day: d,
    date: dt,
    iso: `${y}-${pad(mo)}-${pad(d)}`
  };
}

export function detectJournalDate(title, props) {
  for (const p of props || []) {
    if (String(p.key || "").trim().toLowerCase() === "journal-date") {
      const parsed = parseDateIso(p.value);
      if (parsed) return parsed;
    }
  }
  return parseDateIso(title);
}

function isoWeekNumber(date) {
  const d = new Date(Date.UTC(date.getFullYear(), date.getMonth(), date.getDate()));
  const dayNum = d.getUTCDay() || 7;
  d.setUTCDate(d.getUTCDate() + 4 - dayNum);
  const yearStart = new Date(Date.UTC(d.getUTCFullYear(), 0, 1));
  return Math.ceil(((d - yearStart) / 86400000 + 1) / 7);
}

function formatJournalMeta(dt) {
  const weekdays = ["周日", "周一", "周二", "周三", "周四", "周五", "周六"];
  const months = [
    "一月", "二月", "三月", "四月", "五月", "六月",
    "七月", "八月", "九月", "十月", "十一月", "十二月"
  ];
  const now = new Date();
  const todayUtc = Date.UTC(now.getFullYear(), now.getMonth(), now.getDate());
  const targetUtc = Date.UTC(dt.getFullYear(), dt.getMonth(), dt.getDate());
  const diffDays = Math.round((targetUtc - todayUtc) / 86400000);
  let relLabel = "今天";
  if (diffDays === -1) relLabel = "昨天";
  else if (diffDays === 1) relLabel = "明天";
  else if (diffDays < 0) relLabel = `${Math.abs(diffDays)} 天前`;
  else if (diffDays > 0) relLabel = `${diffDays} 天后`;

  const pad = (n) => String(n).padStart(2, "0");
  return {
    weekday: weekdays[dt.getDay()],
    day: dt.getDate(),
    relLabel,
    week: `W${String(isoWeekNumber(dt)).padStart(2, "0")}`,
    monthName: months[dt.getMonth()],
    year: dt.getFullYear(),
    iso: `${dt.getFullYear()}-${pad(dt.getMonth() + 1)}-${pad(dt.getDate())}`
  };
}

function propIconSvg(type) {
  switch (type) {
    case "multitext":
      return '<svg viewBox="0 0 16 16" width="13" height="13" fill="none" stroke="currentColor" stroke-width="1.4"><circle cx="3" cy="4.5" r="1"/><line x1="6" y1="4.5" x2="14" y2="4.5"/><circle cx="3" cy="8.5" r="1"/><line x1="6" y1="8.5" x2="14" y2="8.5"/><circle cx="3" cy="12.5" r="1"/><line x1="6" y1="12.5" x2="14" y2="12.5"/></svg>';
    case "date":
      return '<svg viewBox="0 0 16 16" width="13" height="13" fill="none" stroke="currentColor" stroke-width="1.4"><rect x="2.5" y="3.5" width="11" height="10" rx="1.5"/><line x1="2.5" y1="6.5" x2="13.5" y2="6.5"/><line x1="5.5" y1="2" x2="5.5" y2="4.5"/><line x1="10.5" y1="2" x2="10.5" y2="4.5"/></svg>';
    case "number":
      return '<svg viewBox="0 0 16 16" width="13" height="13" fill="none" stroke="currentColor" stroke-width="1.4"><line x1="5.5" y1="2.5" x2="4.5" y2="13.5"/><line x1="11.5" y1="2.5" x2="10.5" y2="13.5"/><line x1="2.5" y1="6" x2="13.5" y2="6"/><line x1="2.5" y1="10" x2="13.5" y2="10"/></svg>';
    case "checkbox":
      return '<svg viewBox="0 0 16 16" width="13" height="13" fill="none" stroke="currentColor" stroke-width="1.4"><rect x="2.5" y="2.5" width="11" height="11" rx="2"/><polyline points="5,8.2 7.2,10.5 11.2,5.8"/></svg>';
    default:
      return '<svg viewBox="0 0 16 16" width="13" height="13" fill="none" stroke="currentColor" stroke-width="1.4"><line x1="2.5" y1="4.5" x2="13.5" y2="4.5"/><line x1="2.5" y1="8.2" x2="13.5" y2="8.2"/><line x1="2.5" y1="12" x2="9.5" y2="12"/></svg>';
  }
}

const PROP_TYPE_OPTIONS = [
  { id: "text", label: "文本" },
  { id: "multitext", label: "列表" },
  { id: "number", label: "数字" },
  { id: "checkbox", label: "复选框" },
  { id: "date", label: "日期" }
];

function propTypeLabel(type) {
  return PROP_TYPE_OPTIONS.find((o) => o.id === type)?.label || "文本";
}

let activeTypeMenu = null;
let cleanupTypeMenuListeners = null;

function closePropertyTypeMenu() {
  if (cleanupTypeMenuListeners) {
    cleanupTypeMenuListeners();
    cleanupTypeMenuListeners = null;
  }
  if (activeTypeMenu) {
    activeTypeMenu.remove();
    activeTypeMenu = null;
  }
}

function openPropertyTypeMenu(anchorEl, currentType, onSelect) {
  closePropertyTypeMenu();
  const menu = document.createElement("div");
  menu.className = "mo-prop-type-menu";
  for (const opt of PROP_TYPE_OPTIONS) {
    const btn = document.createElement("button");
    btn.type = "button";
    btn.className = opt.id === currentType ? "mo-prop-type-option is-active" : "mo-prop-type-option";
    btn.innerHTML = `<span class="mo-prop-type-opt-icon">${propIconSvg(opt.id)}</span><span class="mo-prop-type-opt-label">${opt.label}</span>`;
    btn.addEventListener("click", (ev) => {
      ev.preventDefault();
      ev.stopPropagation();
      closePropertyTypeMenu();
      onSelect?.(opt.id);
    });
    menu.appendChild(btn);
  }
  document.body.appendChild(menu);
  activeTypeMenu = menu;

  const rect = anchorEl.getBoundingClientRect();
  const menuRect = menu.getBoundingClientRect();
  const left = Math.min(window.innerWidth - menuRect.width - 8, Math.max(8, rect.left));
  const top = rect.bottom + menuRect.height + 6 <= window.innerHeight
    ? rect.bottom + 4
    : Math.max(8, rect.top - menuRect.height - 4);
  menu.style.left = `${left}px`;
  menu.style.top = `${top}px`;

  const onDown = (ev) => {
    if (!menu.contains(ev.target) && !anchorEl.contains(ev.target)) {
      closePropertyTypeMenu();
    }
  };
  const onKey = (ev) => {
    if (ev.key === "Escape") {
      closePropertyTypeMenu();
    }
  };
  const scroller = document.getElementById("doc-scroll");
  document.addEventListener("mousedown", onDown, true);
  document.addEventListener("keydown", onKey, true);
  scroller?.addEventListener("scroll", closePropertyTypeMenu, { passive: true });
  cleanupTypeMenuListeners = () => {
    document.removeEventListener("mousedown", onDown, true);
    document.removeEventListener("keydown", onKey, true);
    scroller?.removeEventListener("scroll", closePropertyTypeMenu);
  };
}

let propsExpanded = true;
let addingPropOpen = false;

export function renderDocHeader({
  container,
  relPath,
  title,
  content,
  mode,
  propertyTypes,
  onRename,
  onFrontmatterChange,
  onJournalDateClick,
  onPropertyTypeChange
}) {
  if (!container) return;
  if (!relPath || mode === "source") {
    closePropertyTypeMenu();
    container.hidden = true;
    container.innerHTML = "";
    return;
  }

  // Avoid tearing down DOM while user is typing inside inline title or a property input.
  if (container.contains(document.activeElement) && document.activeElement !== document.body) {
    return;
  }

  closePropertyTypeMenu();
  container.hidden = false;
  const parsed = splitFrontmatter(content);
  const props = parsed.props;
  const journalDate = detectJournalDate(title, props);

  container.innerHTML = "";

  // 1. Inline Title
  const titleWrap = document.createElement("div");
  titleWrap.className = "mo-inline-title-wrap";
  const titleInput = document.createElement("input");
  titleInput.id = "inline-title-input";
  titleInput.type = "text";
  titleInput.value = title || "";
  titleInput.placeholder = "未命名笔记";
  titleInput.readOnly = mode === "reading";
  const commitRename = () => {
    const next = titleInput.value.trim();
    if (next && next !== title) {
      onRename?.(next);
    } else {
      titleInput.value = title || "";
    }
  };
  titleInput.addEventListener("keydown", (ev) => {
    if (ev.key === "Enter") {
      ev.preventDefault();
      titleInput.blur();
    } else if (ev.key === "Escape") {
      titleInput.value = title || "";
      titleInput.blur();
    }
  });
  titleInput.addEventListener("blur", commitRename);
  titleWrap.appendChild(titleInput);
  container.appendChild(titleWrap);

  // 2. Visual Properties Section
  const propsSection = document.createElement("section");
  propsSection.id = "props-panel";

  const headerBtn = document.createElement("button");
  headerBtn.type = "button";
  headerBtn.className = "mo-props-heading";
  headerBtn.innerHTML = `<span class="mo-props-caret">${propsExpanded ? "▾" : "▸"}</span> 笔记属性`;
  headerBtn.addEventListener("click", () => {
    propsExpanded = !propsExpanded;
    bodyEl.hidden = !propsExpanded;
    headerBtn.querySelector(".mo-props-caret").textContent = propsExpanded ? "▾" : "▸";
  });
  propsSection.appendChild(headerBtn);

  const bodyEl = document.createElement("div");
  bodyEl.className = "mo-props-body";
  bodyEl.hidden = !propsExpanded;

  const commitProps = (nextProps) => {
    const nextMd = serializeFrontmatter(nextProps, parsed.body, propertyTypes);
    onFrontmatterChange?.(nextMd);
  };

  for (let idx = 0; idx < props.length; idx++) {
    const prop = props[idx];
    const type = inferPropertyType(prop.key, prop, propertyTypes);

    const row = document.createElement("div");
    row.className = "mo-prop-row";

    const keyCol = document.createElement("div");
    keyCol.className = "mo-prop-key";
    const typeBtn = document.createElement("button");
    typeBtn.type = "button";
    typeBtn.className = "mo-prop-icon-btn";
    typeBtn.innerHTML = propIconSvg(type);
    typeBtn.title = mode === "reading"
      ? `属性类型：${propTypeLabel(type)}`
      : `属性类型：${propTypeLabel(type)}（点击切换）`;
    typeBtn.disabled = mode === "reading";
    if (mode !== "reading") {
      typeBtn.addEventListener("click", (ev) => {
        ev.preventDefault();
        ev.stopPropagation();
        openPropertyTypeMenu(typeBtn, type, (nextType) => {
          if (nextType === type) return;
          propertyTypes[prop.key] = nextType;
          onPropertyTypeChange?.(prop.key, nextType);
          const nextProps = props.map((p, i) => {
            if (i !== idx) return p;
            if (nextType === "multitext") {
              const items = Array.isArray(p.items) && p.items.length
                ? p.items
                : String(p.value || "").split(",").map((x) => x.trim()).filter(Boolean);
              return { ...p, isList: true, items, value: items.join(", ") };
            }
            if (nextType === "checkbox") {
              const raw = String(p.value || "").trim().toLowerCase();
              const val = (raw === "true" || raw === "1" || raw === "yes") ? "true" : "false";
              return { ...p, isList: false, value: val, items: [val] };
            }
            const val = p.isList && Array.isArray(p.items) ? p.items.join(", ") : String(p.value || "");
            return { ...p, isList: false, value: val, items: val ? [val] : [] };
          });
          commitProps(nextProps);
        });
      });
    }
    const keyTextEl = document.createElement("span");
    keyTextEl.className = "mo-prop-key-text";
    keyTextEl.textContent = prop.key;
    keyCol.appendChild(typeBtn);
    keyCol.appendChild(keyTextEl);

    const valCol = document.createElement("div");
    valCol.className = "mo-prop-val";

    if (type === "checkbox") {
      const cb = document.createElement("input");
      cb.type = "checkbox";
      cb.className = "mo-prop-checkbox";
      cb.checked = String(prop.value || "").trim().toLowerCase() === "true";
      cb.disabled = mode === "reading";
      cb.addEventListener("change", () => {
        const next = props.map((p, i) => (i === idx ? { ...p, value: cb.checked ? "true" : "false" } : p));
        commitProps(next);
      });
      valCol.appendChild(cb);
    } else if (type === "multitext") {
      const chipsWrap = document.createElement("div");
      chipsWrap.className = "mo-prop-chips";
      const items = prop.items && prop.items.length
        ? prop.items
        : String(prop.value || "").split(",").map((x) => x.trim()).filter(Boolean);
      for (let ci = 0; ci < items.length; ci++) {
        const chip = document.createElement("span");
        chip.className = "mo-prop-chip";
        chip.textContent = items[ci];
        if (mode !== "reading") {
          const del = document.createElement("button");
          del.type = "button";
          del.className = "mo-prop-chip-del";
          del.textContent = "×";
          del.addEventListener("click", () => {
            const nextItems = items.filter((_, j) => j !== ci);
            const next = props.map((p, i) =>
              i === idx ? { ...p, isList: true, items: nextItems, value: nextItems.join(", ") } : p
            );
            commitProps(next);
          });
          chip.appendChild(del);
        }
        chipsWrap.appendChild(chip);
      }
      if (mode !== "reading") {
        const addInput = document.createElement("input");
        addInput.type = "text";
        addInput.className = "mo-prop-input mo-prop-chip-input";
        addInput.placeholder = items.length ? "" : "没有值";
        addInput.addEventListener("keydown", (ev) => {
          if (ev.key === "Enter" && addInput.value.trim()) {
            ev.preventDefault();
            const nextItems = [...items, addInput.value.trim()];
            const next = props.map((p, i) =>
              i === idx ? { ...p, isList: true, items: nextItems, value: nextItems.join(", ") } : p
            );
            addInput.value = "";
            commitProps(next);
          }
        });
        chipsWrap.appendChild(addInput);
      } else if (items.length === 0) {
        const empty = document.createElement("span");
        empty.className = "mo-prop-empty";
        empty.textContent = "没有值";
        chipsWrap.appendChild(empty);
      }
      valCol.appendChild(chipsWrap);
    } else {
      const input = document.createElement("input");
      input.type = type === "number" ? "number" : "text";
      input.className = "mo-prop-input";
      input.value = prop.value || "";
      input.placeholder = "没有值";
      input.readOnly = mode === "reading";
      const commitVal = () => {
        const nextVal = input.value.trim();
        if (nextVal !== (prop.value || "")) {
          const next = props.map((p, i) => (i === idx ? { ...p, value: nextVal } : p));
          commitProps(next);
        }
      };
      input.addEventListener("keydown", (ev) => {
        if (ev.key === "Enter") {
          ev.preventDefault();
          input.blur();
        }
      });
      input.addEventListener("blur", commitVal);
      valCol.appendChild(input);

      if (type === "date") {
        const parsedDate = parseDateIso(prop.value);
        if (parsedDate) {
          const linkBtn = document.createElement("button");
          linkBtn.type = "button";
          linkBtn.className = "mo-prop-date-jump";
          linkBtn.title = `跳转到 ${parsedDate.iso}`;
          linkBtn.textContent = "🔗";
          linkBtn.addEventListener("click", () => onJournalDateClick?.(parsedDate.iso));
          valCol.appendChild(linkBtn);
        }
      }
    }

    row.appendChild(keyCol);
    row.appendChild(valCol);

    if (mode !== "reading") {
      const removeBtn = document.createElement("button");
      removeBtn.type = "button";
      removeBtn.className = "mo-prop-remove";
      removeBtn.title = "删除属性";
      removeBtn.textContent = "×";
      removeBtn.addEventListener("click", () => {
        const next = props.filter((_, i) => i !== idx);
        commitProps(next);
      });
      row.appendChild(removeBtn);
    }

    bodyEl.appendChild(row);
  }

  if (mode !== "reading") {
    if (addingPropOpen) {
      const addRow = document.createElement("div");
      addRow.className = "mo-prop-add-row";
      const keyInput = document.createElement("input");
      keyInput.type = "text";
      keyInput.className = "mo-prop-input";
      keyInput.placeholder = "输入属性名后按 Enter…";
      const finishAdd = () => {
        const k = keyInput.value.trim();
        addingPropOpen = false;
        if (k && !props.some((p) => p.key === k)) {
          commitProps([...props, { key: k, value: "", isList: false, items: [] }]);
        } else {
          renderDocHeader({
            container,
            relPath,
            title,
            content,
            mode,
            propertyTypes,
            onRename,
            onFrontmatterChange,
            onJournalDateClick
          });
        }
      };
      keyInput.addEventListener("keydown", (ev) => {
        if (ev.key === "Enter") {
          ev.preventDefault();
          finishAdd();
        } else if (ev.key === "Escape") {
          addingPropOpen = false;
          keyInput.blur();
        }
      });
      keyInput.addEventListener("blur", () => {
        if (addingPropOpen) finishAdd();
      });
      addRow.appendChild(keyInput);
      bodyEl.appendChild(addRow);
      requestAnimationFrame(() => keyInput.focus());
    } else {
      const addBtn = document.createElement("button");
      addBtn.type = "button";
      addBtn.className = "mo-prop-add-btn";
      addBtn.textContent = "+ 添加笔记属性";
      addBtn.addEventListener("click", () => {
        addingPropOpen = true;
        renderDocHeader({
          container,
          relPath,
          title,
          content,
          mode,
          propertyTypes,
          onRename,
          onFrontmatterChange,
          onJournalDateClick
        });
      });
      bodyEl.appendChild(addBtn);
    }
  }

  propsSection.appendChild(bodyEl);
  container.appendChild(propsSection);

  // 3. 3-Day Journal Carousel (if this note corresponds to a journal date)
  if (journalDate) {
    const prevDate = new Date(journalDate.year, journalDate.month - 1, journalDate.day - 1);
    const nextDate = new Date(journalDate.year, journalDate.month - 1, journalDate.day + 1);
    const prevMeta = formatJournalMeta(prevDate);
    const curMeta = formatJournalMeta(journalDate.date);
    const nextMeta = formatJournalMeta(nextDate);

    const nav = document.createElement("section");
    nav.id = "journal-nav";

    const buildCard = (meta, isCurrent) => {
      const card = document.createElement("button");
      card.type = "button";
      card.className = isCurrent ? "mo-jcard is-current" : "mo-jcard";
      card.title = `打开 ${meta.iso} 日记`;
      card.innerHTML = `
        <div class="mo-jcard-weekday">${escapeHtml(meta.weekday)}</div>
        <div class="mo-jcard-day">${meta.day}</div>
        ${isCurrent ? '<div class="mo-jcard-dot"></div>' : ""}
        <div class="mo-jcard-rel">${escapeHtml(meta.relLabel)}</div>
        <div class="mo-jcard-meta">${escapeHtml(meta.week)}</div>
        <div class="mo-jcard-meta">${escapeHtml(meta.monthName)}</div>
        <div class="mo-jcard-meta">${meta.year}</div>
      `;
      card.addEventListener("click", () => onJournalDateClick?.(meta.iso));
      return card;
    };

    const prevArrow = document.createElement("button");
    prevArrow.type = "button";
    prevArrow.className = "mo-jnav-arrow";
    prevArrow.title = `前一天 (${prevMeta.iso})`;
    prevArrow.textContent = "←";
    prevArrow.addEventListener("click", () => onJournalDateClick?.(prevMeta.iso));

    const nextArrow = document.createElement("button");
    nextArrow.type = "button";
    nextArrow.className = "mo-jnav-arrow";
    nextArrow.title = `后一天 (${nextMeta.iso})`;
    nextArrow.textContent = "→";
    nextArrow.addEventListener("click", () => onJournalDateClick?.(nextMeta.iso));

    nav.appendChild(buildCard(prevMeta, false));
    nav.appendChild(prevArrow);
    nav.appendChild(buildCard(curMeta, true));
    nav.appendChild(nextArrow);
    nav.appendChild(buildCard(nextMeta, false));
    container.appendChild(nav);
  }
}
