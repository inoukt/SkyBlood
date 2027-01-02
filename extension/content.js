"use strict";

if (window.__sbExtVer !== 2) {
  window.__sbExtVer = 2;
  if (!Array.isArray(window.__sbErrs)) {
    window.__sbErrs = [];
  }

  const pushErr = (msg) => {
    const text = String(msg || "").replace(/\s+/g, " ").trim().slice(0, 200);
    if (!text) return;
    window.__sbErrs.push(text);
    if (window.__sbErrs.length > 5) {
      window.__sbErrs.shift();
    }
  };

  if (!window.__sbExtListeners) {
    window.__sbExtListeners = true;
    window.addEventListener("error", (ev) => {
      pushErr(ev && ev.message ? ev.message : "Script error");
    });

    window.addEventListener("unhandledrejection", (ev) => {
      const r = ev && ev.reason;
      pushErr(r && r.message ? r.message : String(r || "Unhandled rejection"));
    });
  }

  const BLOCKED_URL_PATTERNS = [
    "paypal.",
    "stripe.",
    "desjardins",
    "wealthsimple",
    "coinbase",
    "kraken",
    "binance",
    "robinhood",
    "questrade",
    "turbotax",
    "mychart",
    "1password",
    "bitwarden",
    "keepass",
    "lastpass",
    "dashlane",
    "accounts.google.com",
    "login.",
    "signin.",
    "/login",
    "/signin",
    "/checkout",
    "/billing",
    "bank",
    "banque",
    "clicsequr",
    "cra-arc",
    "irs.gov",
    "servicecanada"
  ];

  const INTERACTIVE_SELECTOR = [
    "a[href]",
    "button",
    "input",
    "textarea",
    "select",
    "[role='button']",
    "[role='link']",
    "[role='textbox']",
    "[contenteditable='true']"
  ].join(",");

  const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));

  function isSensitiveUrl(url) {
    const lower = String(url || "").toLowerCase();
    for (const p of BLOCKED_URL_PATTERNS) {
      if (lower.includes(p)) return true;
    }
    return false;
  }

  function norm(s) {
    return String(s || "").replace(/\s+/g, " ").trim();
  }

  function isVisible(el) {
    if (!el || el.nodeType !== 1) return false;
    const style = window.getComputedStyle(el);
    if (!style) return false;
    if (style.display === "none") return false;
    if (style.visibility === "hidden" || style.visibility === "collapse") return false;
    if (parseFloat(style.opacity) === 0) return false;
    if (parseFloat(style.fontSize) === 0) return false;
    const rect = el.getBoundingClientRect();
    if (rect.width <= 0 || rect.height <= 0) return false;
    if (rect.right <= 2 || rect.bottom <= 2 || rect.left >= window.innerWidth - 2) return false;
    return true;
  }

  function getRegion(el) {
    if (el.closest("[role='dialog'], dialog, [aria-modal='true']")) return "modal";
    if (el.closest("header, nav, [role='navigation']")) return "top-nav";
    if (el.closest("aside, [role='complementary']")) return "sidebar";
    if (el.closest("footer, [role='contentinfo']")) return "footer";
    if (el.closest("main, [role='main']")) return "main";
    return "";
  }

  function getLabel(el) {
    const tag = el.tagName.toLowerCase();
    const aria = el.getAttribute("aria-label");
    if (aria) return norm(aria).slice(0, 80);

    if (tag === "input") {
      const type = (el.getAttribute("type") || "text").toLowerCase();
      if (type === "password") {
        return `${norm(el.getAttribute("placeholder") || el.getAttribute("name") || "password")} [value=***SENSITIVE***]`.slice(0, 80);
      }
      const placeholder = el.getAttribute("placeholder") || "";
      const name = el.getAttribute("name") || "";
      const val = type === "hidden" ? "" : (el.value || "");
      const base = norm(placeholder || name || type);
      return val ? `${base} [value=${norm(val).slice(0, 32)}]` : base;
    }

    if (tag === "textarea") {
      const base = norm(el.getAttribute("placeholder") || el.getAttribute("name") || "textarea");
      const val = norm(el.value || "").slice(0, 32);
      return val ? `${base} [value=${val}]` : base;
    }

    if (tag === "select") {
      const opt = el.options && el.selectedIndex >= 0 ? el.options[el.selectedIndex] : null;
      const base = norm(el.getAttribute("name") || el.id || "select");
      return opt ? `${base} [selected=${norm(opt.textContent).slice(0, 32)}]` : base;
    }

    const txt = norm(el.innerText || el.textContent || el.getAttribute("title") || el.getAttribute("value") || "");
    return txt.slice(0, 80);
  }

  function getRoleTag(el) {
    const role = el.getAttribute("role");
    const tag = el.tagName.toLowerCase();
    if (role) return role.toLowerCase();
    if (tag === "a") return "link";
    if (tag === "input") return `input:${(el.getAttribute("type") || "text").toLowerCase()}`;
    return tag;
  }

  function extractVisibleText(maxLen, skipNavFooter) {
    if (!document.body) return "";
    const skipTags = new Set(["SCRIPT", "STYLE", "NOSCRIPT", "TEMPLATE", "SVG"]);
    if (skipNavFooter) {
      skipTags.add("NAV");
      skipTags.add("FOOTER");
    }
    const parts = [];
    let total = 0;

    const walker = document.createTreeWalker(document.body, NodeFilter.SHOW_TEXT, {
      acceptNode(node) {
        if (!node.nodeValue || !node.nodeValue.trim()) return NodeFilter.FILTER_REJECT;
        const parent = node.parentElement;
        if (!parent) return NodeFilter.FILTER_REJECT;
        let cur = parent;
        while (cur && cur !== document.body) {
          if (skipTags.has(cur.tagName)) return NodeFilter.FILTER_REJECT;
          cur = cur.parentElement;
        }
        if (!isVisible(parent)) return NodeFilter.FILTER_REJECT;
        return NodeFilter.FILTER_ACCEPT;
      }
    });

    let node;
    while ((node = walker.nextNode())) {
      const t = norm(node.nodeValue);
      if (!t) continue;
      parts.push(t);
      total += t.length + 1;
      if (total >= maxLen) break;
    }
    return parts.join(" ").slice(0, maxLen);
  }

  function findByRef(ref) {
    const n = Number(ref);
    if (!Number.isFinite(n) || n <= 0) return null;
    return document.querySelector(`[data-sb-ref="${n}"]`);
  }

  function captureState() {
    const statusEl = document.querySelector("[role='alert'], [role='status']");
    const modalEl = document.querySelector("[role='dialog'], dialog[open], [aria-modal='true']");
    return {
      url: location.href,
      status: statusEl && isVisible(statusEl) ? norm(statusEl.textContent).slice(0, 120) : "",
      modal: modalEl && isVisible(modalEl) ? norm(modalEl.textContent).slice(0, 120) : "",
      bodyLen: document.body && document.body.innerText ? document.body.innerText.length : 0
    };
  }

  function formatReceipt(action, before, after, elDiff) {
    const lines = [`Action: ${action}`];
    if (before.url !== after.url) {
      lines.push(`URL: ${before.url} -> ${after.url}`);
    }
    if (before.status !== after.status) {
      lines.push(`Status: "${before.status}" -> "${after.status}"`);
    }
    if (before.modal !== after.modal) {
      lines.push(`Modal: "${before.modal}" -> "${after.modal}"`);
    }
    const delta = after.bodyLen - before.bodyLen;
    if (delta !== 0) {
      lines.push(`BodyDelta: ${delta > 0 ? "+" : ""}${delta} chars`);
    }
    if (elDiff) {
      lines.push(`Changed: ${elDiff}`);
    }
    return `Receipt: ${lines.join(" | ")}`;
  }

  function formatErrors() {
    if (!window.__sbErrs || window.__sbErrs.length === 0) return "";
    return `JsErrors: ${window.__sbErrs.join(" ; ")}`;
  }

  function flashElement(el) {
    try {
      const prevOutline = el.style.outline;
      const prevOffset = el.style.outlineOffset;
      el.style.outline = "2px solid #10b981";
      el.style.outlineOffset = "2px";
      setTimeout(() => {
        el.style.outline = prevOutline;
        el.style.outlineOffset = prevOffset;
      }, 350);
    } catch (_) {
      // ignore styling errors
    }
  }

  function buildSnapshot() {
    if (isSensitiveUrl(location.href)) {
      return "BLOCKED: sensitive URL";
    }

    const lines = [];
    lines.push(`URL: ${location.href}`);
    lines.push(`Title: ${norm(document.title)}`);

    const hasVisiblePassword = Array.from(
      document.querySelectorAll("input[type='password']")
    ).some(isVisible);
    if (hasVisiblePassword) {
      lines.push("Warning: password field detected (manual entry required; values masked)");
    }

    const seenCanvasRects = new Set();
    const canvases = Array.from(document.querySelectorAll("canvas")).filter(isVisible);
    let canvasCount = 0;
    for (const c of canvases) {
      if (canvasCount >= 3) break;
      const r = c.getBoundingClientRect();
      if (r.left < -100 || r.right <= 0 || r.bottom <= 0) continue;
      const rectKey = `(${Math.round(r.left)},${Math.round(r.top)})-(${Math.round(r.right)},${Math.round(r.bottom)})`;
      if (seenCanvasRects.has(rectKey)) continue;
      seenCanvasRects.add(rectKey);
      lines.push(`Canvas: rect=${rectKey} dpr=${window.devicePixelRatio || 1}`);
      canvasCount += 1;
    }

    const pageHas = [];
    if (Array.from(document.querySelectorAll("table")).some(isVisible)) {
      pageHas.push("table");
    }
    if (Array.from(document.querySelectorAll("input[type='file']")).length > 0) {
      pageHas.push("file-upload");
    }
    if (pageHas.length > 0) {
      lines.push(`PageHas: ${pageHas.join(", ")}`);
    }

    const prevRefs = document.querySelectorAll("[data-sb-ref]");
    for (const el of prevRefs) {
      el.removeAttribute("data-sb-ref");
    }

    const candidates = Array.from(document.querySelectorAll(INTERACTIVE_SELECTOR));
    let refNum = 0;
    for (const el of candidates) {
      if (refNum >= 70) break;
      if (!isVisible(el)) continue;
      const tag = el.tagName.toLowerCase();
      if (tag === "input" && (el.getAttribute("type") || "").toLowerCase() === "hidden") {
        continue;
      }
      const label = getLabel(el);
      if (!label && tag !== "input" && tag !== "select" && tag !== "textarea") {
        continue;
      }
      refNum += 1;
      el.setAttribute("data-sb-ref", String(refNum));
      const region = getRegion(el);
      const roleTag = getRoleTag(el);
      const regionPart = region ? ` [${region}]` : "";
      const stateParts = [];
      const pressed = el.getAttribute("aria-pressed");
      if (pressed === "true" || pressed === "false") stateParts.push(`pressed=${pressed}`);
      const expanded = el.getAttribute("aria-expanded");
      if (expanded === "true" || expanded === "false") stateParts.push(`expanded=${expanded}`);
      const checked = el.getAttribute("aria-checked");
      if (checked === "true" || checked === "false" || checked === "mixed") stateParts.push(`checked=${checked}`);
      const statePart = stateParts.length ? ` ${stateParts.join(" ")}` : "";
      lines.push(`@e${refNum}${regionPart} <${roleTag}> "${label}"${statePart}`);
    }

    const pageText = extractVisibleText(1200, false);
    if (pageText) {
      lines.push(`PageText: ${pageText}`);
    }

    const errs = formatErrors();
    if (errs) lines.push(errs);

    return lines.join("\n");
  }

  async function handleClick(ref) {
    const el = findByRef(ref);
    if (!el) return `ERR: @e${ref} not found`;
    if (!isVisible(el)) return `ERR: @e${ref} is not visible`;

    const captureEl = (target) => {
      if (!target) return null;
      const r = target.getBoundingClientRect();
      return {
        label: getLabel(target),
        pressed: target.getAttribute("aria-pressed"),
        expanded: target.getAttribute("aria-expanded"),
        checked: target.getAttribute("aria-checked"),
        cls: String(target.className || "").slice(0, 60),
        rect: `${Math.round(r.left)},${Math.round(r.top)},${Math.round(r.width)}x${Math.round(r.height)}`
      };
    };

    const before = captureState();
    const preEl = captureEl(el);
    const preTheater = document.querySelector("[theater],[fullscreen]") ? 1 : 0;
    try {
      el.scrollIntoView({ block: "center", inline: "center" });
    } catch (_) {
      // ignore
    }
    flashElement(el);

    const opts = { bubbles: true, cancelable: true, view: window };
    el.dispatchEvent(new MouseEvent("mousedown", opts));
    el.dispatchEvent(new MouseEvent("mouseup", opts));
    el.dispatchEvent(new MouseEvent("click", opts));
    if (typeof el.focus === "function") {
      try {
        el.focus();
      } catch (_) {
        // ignore
      }
    }

    await sleep(180);
    const after = captureState();
    const postTarget = findByRef(ref) || (el.isConnected ? el : null);
    const postEl = captureEl(postTarget);
    const postTheater = document.querySelector("[theater],[fullscreen]") ? 1 : 0;
    let elDiff = "";
    if (preEl && postEl) {
      if (postEl.label !== preEl.label) {
        elDiff = `button now "${postEl.label}"`;
      } else if (postEl.pressed !== preEl.pressed) {
        elDiff = `pressed=${postEl.pressed}`;
      } else if (postEl.expanded !== preEl.expanded) {
        elDiff = `expanded=${postEl.expanded}`;
      } else if (postEl.rect !== preEl.rect || postEl.cls !== preEl.cls || postTheater !== preTheater) {
        elDiff = "layout/state updated";
      }
    } else if (preTheater !== postTheater) {
      elDiff = "layout/state updated";
    }
    const out = [formatReceipt(`click @e${ref}`, before, after, elDiff)];
    const errs = formatErrors();
    if (errs) out.push(errs);
    out.push(buildSnapshot());
    return out.join("\n");
  }

  function setNativeValue(el, value) {
    const proto =
      el.tagName.toLowerCase() === "textarea"
        ? HTMLTextAreaElement.prototype
        : HTMLInputElement.prototype;
    const desc = Object.getOwnPropertyDescriptor(proto, "value");
    if (desc && typeof desc.set === "function") {
      desc.set.call(el, value);
    } else {
      el.value = value;
    }
  }

  async function handleFill(ref, arg) {
    const el = findByRef(ref);
    if (!el) return `ERR: @e${ref} not found`;
    if (!isVisible(el)) return `ERR: @e${ref} is not visible`;

    const tag = el.tagName.toLowerCase();
    const type = tag === "input" ? (el.getAttribute("type") || "text").toLowerCase() : "";
    if (type === "password") {
      return "ERR: password fields require manual entry";
    }

    const before = captureState();
    try {
      el.scrollIntoView({ block: "center", inline: "center" });
    } catch (_) {
      // ignore
    }
    flashElement(el);

    if (typeof el.focus === "function") {
      try {
        el.focus();
      } catch (_) {
        // ignore
      }
    }

    const value = String(arg == null ? "" : arg);
    if (tag === "select") {
      const targetLower = value.trim().toLowerCase();
      let matched = false;
      for (const opt of Array.from(el.options || [])) {
        if (
          String(opt.value).toLowerCase() === targetLower ||
          norm(opt.textContent).toLowerCase() === targetLower
        ) {
          el.value = opt.value;
          matched = true;
          break;
        }
      }
      if (!matched) {
        return `ERR: option "${value}" not found in @e${ref}`;
      }
    } else if (tag === "input" || tag === "textarea") {
      setNativeValue(el, value);
    } else if (el.isContentEditable) {
      el.textContent = value;
    } else {
      return `ERR: @e${ref} is not fillable`;
    }

    el.dispatchEvent(new Event("input", { bubbles: true }));
    el.dispatchEvent(new Event("change", { bubbles: true }));

    await sleep(120);
    const after = captureState();
    const out = [formatReceipt(`fill @e${ref}`, before, after)];
    const errs = formatErrors();
    if (errs) out.push(errs);
    out.push(buildSnapshot());
    return out.join("\n");
  }

  function handleFind(arg) {
    const query = norm(arg).toLowerCase();
    if (!query) return "ERR: empty find query";

    const matches = [];
    const controls = Array.from(document.querySelectorAll(INTERACTIVE_SELECTOR));
    for (const el of controls) {
      if (!isVisible(el)) continue;
      const label = getLabel(el);
      if (label.toLowerCase().includes(query)) {
        let ref = el.getAttribute("data-sb-ref");
        if (!ref) {
          const allVisible = controls.filter(isVisible);
          const idx = allVisible.indexOf(el);
          if (idx >= 0) {
            ref = String(idx + 1);
            el.setAttribute("data-sb-ref", ref);
          }
        }
        matches.push({ el, text: `@e${ref || "?"} <${getRoleTag(el)}> "${label}"` });
        if (matches.length >= 10) break;
      }
    }

    if (matches.length > 0) {
      try {
        matches[0].el.scrollIntoView({ block: "center", inline: "center" });
      } catch (_) {
        // ignore
      }
      flashElement(matches[0].el);
      return matches.map((m) => m.text).join("\n");
    }

    if (document.body) {
      const walker = document.createTreeWalker(document.body, NodeFilter.SHOW_TEXT, {
        acceptNode(node) {
          const t = node.nodeValue || "";
          if (!t.toLowerCase().includes(query)) return NodeFilter.FILTER_REJECT;
          const p = node.parentElement;
          if (!p || !isVisible(p)) return NodeFilter.FILTER_REJECT;
          if (p.tagName === "SCRIPT" || p.tagName === "STYLE") return NodeFilter.FILTER_REJECT;
          return NodeFilter.FILTER_ACCEPT;
        }
      });
      const node = walker.nextNode();
      if (node && node.parentElement) {
        try {
          node.parentElement.scrollIntoView({ block: "center", inline: "center" });
        } catch (_) {
          // ignore
        }
        flashElement(node.parentElement);
        return `Found text: "${norm(node.nodeValue).slice(0, 160)}"`;
      }
    }

    return `Not found: "${arg}"`;
  }

  function handleRead(arg) {
    const mode = String(arg || "").trim().toLowerCase();
    if (mode === "table") {
      const tables = Array.from(document.querySelectorAll("table")).filter(isVisible);
      if (tables.length === 0) return "No visible tables found.";
      const blocks = [];
      for (const table of tables.slice(0, 5)) {
        const rows = Array.from(table.querySelectorAll("tr")).filter(isVisible);
        const tsv = rows
          .slice(0, 100)
          .map((row) =>
            Array.from(row.querySelectorAll("th, td"))
              .map((cell) => norm(cell.textContent).replace(/\t/g, " "))
              .join("\t")
          )
          .filter(Boolean)
          .join("\n");
        if (tsv) blocks.push(tsv);
      }
      return blocks.join("\n---\n") || "No table rows found.";
    }

    return extractVisibleText(4000, true) || "No readable text found.";
  }

  window.__sbExtHandle = async function (method, ref, arg) {
    switch (method) {
      case "snapshot":
        return buildSnapshot();
      case "click":
        return await handleClick(ref);
      case "fill":
        return await handleFill(ref, arg);
      case "find":
        return handleFind(arg);
      case "read":
        return handleRead(arg);
      default:
        return `ERR: unknown method "${method}"`;
    }
  };
}
