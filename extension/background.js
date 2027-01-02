"use strict";

const NATIVE_HOST = "com.skyblood.bridge";
const BADGE_ON_COLOR = "#10b981";
const BADGE_LOCK_COLOR = "#ef4444";
const DEFAULT_TITLE = "Click to Attach/Detach SkyBlood on THIS tab";

const BLOCKED_SCHEMES = [
  "chrome://",
  "edge://",
  "about:",
  "chrome-extension://",
  "devtools://"
];

const BLOCKED_PATTERNS = [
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

let attachedTabId = null;
let port = null;
const lockTimers = new Map();

function isSensitiveUrl(url) {
  if (!url || typeof url !== "string") return true;
  const lower = url.toLowerCase();
  for (const scheme of BLOCKED_SCHEMES) {
    if (lower.startsWith(scheme)) return true;
  }
  for (const pattern of BLOCKED_PATTERNS) {
    if (lower.includes(pattern)) return true;
  }
  return false;
}

function isAllowedNavigationUrl(url) {
  if (!url || typeof url !== "string") return false;
  const lower = url.trim().toLowerCase();
  if (
    !lower.startsWith("http://") &&
    !lower.startsWith("https://") &&
    !lower.startsWith("file://")
  ) {
    return false;
  }
  return !isSensitiveUrl(lower);
}

function clearLockTimer(tabId) {
  const t = lockTimers.get(tabId);
  if (t) {
    clearTimeout(t);
    lockTimers.delete(tabId);
  }
}

function setBadgeOn(tabId) {
  clearLockTimer(tabId);
  chrome.action.setBadgeText({ tabId, text: "ON" }).catch(() => {});
  chrome.action.setBadgeBackgroundColor({ tabId, color: BADGE_ON_COLOR }).catch(() => {});
  chrome.action.setTitle({
    tabId,
    title: "SkyBlood attached to THIS tab (click to detach)"
  }).catch(() => {});
}

function clearBadge(tabId) {
  clearLockTimer(tabId);
  chrome.action.setBadgeText({ tabId, text: "" }).catch(() => {});
  chrome.action.setTitle({ tabId, title: DEFAULT_TITLE }).catch(() => {});
}

function setBadgeLock(tabId) {
  clearLockTimer(tabId);
  chrome.action.setBadgeText({ tabId, text: "LOCK" }).catch(() => {});
  chrome.action.setBadgeBackgroundColor({ tabId, color: BADGE_LOCK_COLOR }).catch(() => {});
  chrome.action.setTitle({
    tabId,
    title: "Blocked: sensitive or incognito tab"
  }).catch(() => {});
  const timer = setTimeout(() => {
    lockTimers.delete(tabId);
    if (attachedTabId === tabId) {
      setBadgeOn(tabId);
    } else {
      clearBadge(tabId);
    }
  }, 2500);
  lockTimers.set(tabId, timer);
}

function sendNative(msg) {
  if (!port) return;
  try {
    port.postMessage(msg);
  } catch (_) {
    port = null;
  }
}

function connectNative() {
  if (port) return port;
  port = chrome.runtime.connectNative(NATIVE_HOST);
  port.onMessage.addListener((msg) => {
    handleNativeMessage(msg);
  });
  port.onDisconnect.addListener(() => {
    port = null;
    if (attachedTabId !== null) {
      const oldId = attachedTabId;
      attachedTabId = null;
      clearBadge(oldId);
    }
  });
  return port;
}

function disconnectNative() {
  if (!port) return;
  const p = port;
  port = null;
  try {
    p.disconnect();
  } catch (_) {
    // ignore
  }
}

function sendHello(attached, tab) {
  if (attached && tab) {
    sendNative({
      type: "hello",
      attached: true,
      tabId: tab.id,
      title: tab.title || "",
      url: tab.url || ""
    });
  } else {
    sendNative({
      type: "hello",
      attached: false,
      tabId: 0,
      title: "",
      url: ""
    });
  }
}

function attachTab(tab) {
  if (attachedTabId !== null && attachedTabId !== tab.id) {
    clearBadge(attachedTabId);
  }
  attachedTabId = tab.id;
  setBadgeOn(tab.id);
  connectNative();
  sendHello(true, tab);
}

function detachTab(notify = true) {
  const prevId = attachedTabId;
  attachedTabId = null;
  if (prevId !== null) {
    clearBadge(prevId);
  }
  if (notify) {
    sendHello(false, null);
  }
  disconnectNative();
}

function sleep(ms) {
  return new Promise((resolve) => setTimeout(resolve, ms));
}

function waitForTabLoad(tabId, timeoutMs = 4500) {
  return new Promise((resolve) => {
    let settled = false;
    const done = async () => {
      if (settled) return;
      settled = true;
      chrome.tabs.onUpdated.removeListener(onUpdated);
      clearTimeout(timer);
      await sleep(150);
      resolve();
    };
    const onUpdated = (id, changeInfo) => {
      if (id === tabId && changeInfo.status === "complete") {
        done();
      }
    };
    const timer = setTimeout(done, timeoutMs);
    chrome.tabs.onUpdated.addListener(onUpdated);
  });
}

async function runInAttached(method, ref, arg) {
  const tabId = attachedTabId;
  await chrome.scripting.executeScript({
    target: { tabId },
    files: ["content.js"]
  });
  const results = await chrome.scripting.executeScript({
    target: { tabId },
    func: (m, r, a) => {
      if (typeof window.__sbExtHandle !== "function") {
        return "ERR: content bridge unavailable";
      }
      return window.__sbExtHandle(m, r, a);
    },
    args: [method, ref, arg]
  });
  if (!results || !results.length) {
    return "";
  }
  return results[0].result == null ? "" : String(results[0].result);
}

async function getSafeAttachedTab() {
  if (attachedTabId === null) return null;
  let tab;
  try {
    tab = await chrome.tabs.get(attachedTabId);
  } catch (_) {
    detachTab(true);
    return null;
  }
  if (!tab || tab.incognito === true || isSensitiveUrl(tab.url)) {
    const id = tab ? tab.id : attachedTabId;
    detachTab(true);
    if (typeof id === "number") {
      setBadgeLock(id);
    }
    return null;
  }
  return tab;
}

async function handleNativeMessage(msg) {
  if (!msg || msg.type !== "req") return;
  const id = typeof msg.id === "number" ? msg.id : 0;
  const method = typeof msg.method === "string" ? msg.method : "";
  const ref = typeof msg.ref === "number" ? msg.ref : Number(msg.ref) || 0;
  const arg = typeof msg.arg === "string" ? msg.arg : "";

  try {
    const tab = await getSafeAttachedTab();
    if (!tab) {
      sendNative({ type: "resp", id, ok: false, error: "No safe attached tab" });
      return;
    }

    if (method === "tabs") {
      if (arg.trim().toLowerCase() === "close") {
        sendNative({ type: "resp", id, ok: true, text: "Detached attached tab." });
        detachTab(true);
        return;
      }
      const line = `1. [${tab.title || ""}] ${tab.url || ""} (attached)`;
      sendNative({ type: "resp", id, ok: true, text: line });
      return;
    }

    if (method === "goto") {
      const targetUrl = arg.trim();
      if (!isAllowedNavigationUrl(targetUrl)) {
        sendNative({
          type: "resp",
          id,
          ok: false,
          error: "Blocked or unsupported URL"
        });
        return;
      }
      await chrome.tabs.update(tab.id, { url: targetUrl });
      await waitForTabLoad(tab.id, 4500);
      const afterTab = await getSafeAttachedTab();
      if (!afterTab) {
        sendNative({
          type: "resp",
          id,
          ok: false,
          error: "Navigated to a blocked or unavailable tab"
        });
        return;
      }
      const text = await runInAttached("snapshot", 0, "");
      sendNative({ type: "resp", id, ok: true, text });
      return;
    }

    if (
      method === "snapshot" ||
      method === "click" ||
      method === "fill" ||
      method === "find" ||
      method === "read"
    ) {
      const text = await runInAttached(method, ref, arg);
      sendNative({ type: "resp", id, ok: true, text });
      return;
    }

    sendNative({ type: "resp", id, ok: false, error: `Unknown method: ${method}` });
  } catch (err) {
    sendNative({
      type: "resp",
      id,
      ok: false,
      error: err && err.message ? err.message : String(err)
    });
  }
}

chrome.action.onClicked.addListener((tab) => {
  if (!tab || typeof tab.id !== "number") return;
  if (tab.id === attachedTabId) {
    detachTab(true);
    return;
  }
  if (tab.incognito === true || isSensitiveUrl(tab.url)) {
    setBadgeLock(tab.id);
    return;
  }
  attachTab(tab);
});

chrome.tabs.onRemoved.addListener((tabId) => {
  clearLockTimer(tabId);
  if (tabId === attachedTabId) {
    detachTab(true);
  }
});

chrome.tabs.onUpdated.addListener((tabId, changeInfo, tab) => {
  if (tabId !== attachedTabId) return;
  const candidateUrl = changeInfo.url || (tab && tab.url) || "";
  if ((tab && tab.incognito === true) || (candidateUrl && isSensitiveUrl(candidateUrl))) {
    detachTab(true);
    setBadgeLock(tabId);
    return;
  }
  if (changeInfo.status === "complete" || changeInfo.title || changeInfo.url) {
    sendHello(true, tab);
  }
});
