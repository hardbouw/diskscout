const rootSelect = document.querySelector("#root-select");
const upButton = document.querySelector("#up-button");
const refreshButton = document.querySelector("#refresh-button");
const scanButton = document.querySelector("#scan-button");
const scanLabel = scanButton.querySelector(".scan-label");
const autoToggle = document.querySelector("#auto-toggle");
const depthSelect = document.querySelector("#depth-select");
const breadcrumbs = document.querySelector("#breadcrumbs");
const folderName = document.querySelector("#folder-name");
const folderTotal = document.querySelector("#folder-total");
const folderPath = document.querySelector("#folder-path");
const volumeInfo = document.querySelector("#volume-info");
const itemCount = document.querySelector("#item-count");
const entriesElement = document.querySelector("#entries");
const scanStatus = document.querySelector("#scan-status");
const sortButtons = document.querySelectorAll("[data-sort]");
const offlineBanner = document.querySelector("#offline-banner");
const sizeNote = document.querySelector("#size-note");

// The web version's version, shown on the About page; keep it equal to APP_VERSION in app.py.
const WEB_VERSION = "2.0";

const ACTIVE = new Set(["queued", "scanning"]);
const KIND_ORDER = { folder: 0, file: 1, link: 2, other: 3, unknown: 4 };

// Filled in from /api/roots: the Mac and Windows servers name things differently.
const platform = { system: "macOS", fileManager: "Finder" };

const state = {
  path: "",
  parent: null,
  crumbs: [],
  entries: [],
  total: null,
  volume: null,
  job: null,
  loading: false,
  pollTimer: null,
  autoTriedFor: null,
  browseToken: 0,
};

const settings = {
  auto: readSetting("auto", true),
  depth: readSetting("depth", 3),
  sort: readSetting("sort", "size"),
};

function readSetting(key, fallback) {
  try {
    const value = window.localStorage.getItem(`diskscout.${key}`);
    return value === null ? fallback : JSON.parse(value);
  } catch {
    return fallback;
  }
}

function saveSetting(key, value) {
  settings[key] = value;
  try {
    window.localStorage.setItem(`diskscout.${key}`, JSON.stringify(value));
  } catch {
    // Settings simply won't persist in this browser.
  }
}

function formatBytes(bytes) {
  if (bytes === null || bytes === undefined) return "—";
  if (bytes === 0) return "0 B";
  const units = ["B", "KB", "MB", "GB", "TB", "PB"];
  const index = Math.min(Math.floor(Math.log(bytes) / Math.log(1024)), units.length - 1);
  const value = bytes / 1024 ** index;
  return `${value.toFixed(index === 0 ? 0 : value >= 100 ? 0 : 1)} ${units[index]}`;
}

function formatAge(seconds) {
  const elapsed = Math.max(0, Date.now() / 1000 - seconds);
  if (elapsed < 60) return "just now";
  const minutes = Math.round(elapsed / 60);
  if (minutes < 60) return `${minutes} min ago`;
  const hours = Math.round(minutes / 60);
  if (hours < 24) return `${hours} h ago`;
  const days = Math.round(hours / 24);
  return `${days} day${days === 1 ? "" : "s"} ago`;
}

function readablePathName(path) {
  if (path === "/") return "Computer";
  return path.split(/[\\/]/).filter(Boolean).at(-1) || path;
}

// The enclosing folder of "/Users/me" or "C:\Users\me", or null at the top. The server
// sends the parent with each folder; this is for folders that failed to open.
function parentOf(path) {
  const trimmed = path.replace(/[\\/]+$/, "");
  const index = Math.max(trimmed.lastIndexOf("/"), trimmed.lastIndexOf("\\"));
  if (index < 0) return null;
  const parent = index === 0 ? "/" : trimmed.slice(0, index);
  return /^[A-Za-z]:$/.test(parent) ? `${parent}\\` : parent;
}

function plural(count, word) {
  return `${count.toLocaleString()} ${word}${count === 1 ? "" : "s"}`;
}

async function request(url, options = {}) {
  let response;
  try {
    response = await fetch(url, { cache: "no-store", ...options });
  } catch {
    offlineBanner.hidden = false;
    throw new Error("Disk Scout isn't running. Open the Disk Scout app (or run app.py) and reload this page.");
  }
  offlineBanner.hidden = true;
  let body;
  try {
    body = await response.json();
  } catch {
    throw new Error(`The local server returned an invalid response (${response.status}).`);
  }
  if (!response.ok) throw new Error(body.error || `Request failed (${response.status}).`);
  return body;
}

function postJson(url, body) {
  return request(url, {
    method: "POST",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify(body),
  });
}

/* ---------- derived state ---------- */

function folders() {
  return state.entries.filter((entry) => entry.kind === "folder");
}

function missingFolderSizes() {
  return folders().some((entry) => entry.bytes === null);
}

function jobIsActive() {
  return Boolean(state.job && ACTIVE.has(state.job.status));
}

function jobCoversHere() {
  return jobIsActive() && state.job.covers;
}

/* ---------- rendering ---------- */

// Path bar items for a folder the server didn't describe (because it failed to open).
function crumbsFor(path) {
  const chain = [];
  for (let current = path; current; current = parentOf(current)) {
    chain.unshift({ name: current === "/" ? "Computer" : readablePathName(current), path: current });
  }
  return chain;
}

function renderBreadcrumbs(items) {
  breadcrumbs.replaceChildren();
  const separatorText = items[0]?.path === "/" ? "/" : "›";
  items.forEach((item, index) => {
    if (index > 0) {
      const separator = document.createElement("span");
      separator.className = "crumb-separator";
      separator.textContent = separatorText;
      breadcrumbs.append(separator);
    }
    const button = document.createElement("button");
    button.className = `crumb${index === items.length - 1 ? " current" : ""}`;
    button.textContent = item.name;
    button.disabled = index === items.length - 1;
    button.addEventListener("click", () => browse(item.path));
    breadcrumbs.append(button);
  });
  breadcrumbs.scrollLeft = breadcrumbs.scrollWidth;
}

function renderHeading() {
  folderName.textContent = readablePathName(state.path);
  folderPath.textContent = state.path;
  folderTotal.textContent = state.total ? formatBytes(state.total.bytes) : "";
  folderTotal.hidden = !state.total;
  folderTotal.title = state.total ? `Total size, calculated ${formatAge(state.total.sizedAt)}` : "";
  if (state.volume) {
    const { total, free } = state.volume;
    volumeInfo.hidden = false;
    volumeInfo.querySelector(".volume-text").textContent = `${formatBytes(free)} free of ${formatBytes(total)}`;
    volumeInfo.querySelector(".volume-fill").style.width = `${Math.min(100, ((total - free) / total) * 100)}%`;
  } else {
    volumeInfo.hidden = true;
  }
}

function sortedEntries() {
  const byName = (a, b) => a.name.localeCompare(b.name, undefined, { numeric: true, sensitivity: "base" });
  if (settings.sort === "name") return [...state.entries].sort(byName);
  return [...state.entries].sort((a, b) => {
    const aKnown = a.bytes !== null;
    const bKnown = b.bytes !== null;
    if (aKnown !== bKnown) return aKnown ? -1 : 1;
    if (aKnown && a.bytes !== b.bytes) return b.bytes - a.bytes;
    if (KIND_ORDER[a.kind] !== KIND_ORDER[b.kind]) return KIND_ORDER[a.kind] - KIND_ORDER[b.kind];
    return byName(a, b);
  });
}

function sizeLabel(entry) {
  if (entry.kind === "folder" && entry.bytes === null) {
    if (jobCoversHere()) return state.job.current === entry.path ? "Scanning…" : "Waiting…";
    return "Not calculated";
  }
  if (entry.error && entry.bytes === null) return "Unavailable";
  return formatBytes(entry.bytes);
}

function renderEntries() {
  entriesElement.replaceChildren();
  itemCount.textContent = `${state.entries.length} ${state.entries.length === 1 ? "ITEM" : "ITEMS"}`;
  for (const button of sortButtons) {
    const active = button.dataset.sort === settings.sort;
    button.classList.toggle("active", active);
    button.setAttribute("aria-pressed", String(active));
  }
  if (state.entries.length === 0) {
    const empty = document.createElement("div");
    empty.className = "empty-state";
    empty.textContent = "This folder is empty.";
    entriesElement.append(empty);
    return;
  }

  const known = state.entries.map((entry) => entry.bytes).filter((size) => size !== null);
  const maxBytes = Math.max(0, ...known);
  const shareBase = state.total ? state.total.bytes : known.reduce((sum, size) => sum + size, 0);

  for (const entry of sortedEntries()) {
    const row = document.createElement("div");
    row.className = `entry-row ${entry.kind}`;
    if (entry.path === state.job?.current && jobCoversHere()) row.classList.add("scanning");

    const nameWrap = document.createElement("div");
    nameWrap.className = "entry-name-wrap";
    const icon = document.createElement("span");
    icon.className = `entry-icon ${entry.kind}`;
    icon.setAttribute("aria-hidden", "true");
    icon.textContent = entry.kind === "folder" ? "▰" : entry.kind === "link" ? "↗" : entry.kind === "file" ? "▤" : "·";
    nameWrap.append(icon);

    let name;
    if (entry.kind === "folder") {
      name = document.createElement("button");
      name.title = `Open ${entry.name}`;
      name.addEventListener("click", () => browse(entry.path));
    } else {
      name = document.createElement("span");
      name.title = entry.error ? `${entry.name}: ${entry.error}` : entry.name;
    }
    name.className = "entry-name";
    name.textContent = entry.name;
    nameWrap.append(name);

    const reveal = document.createElement("button");
    reveal.className = "reveal-button";
    reveal.textContent = `Show in ${platform.fileManager}`;
    reveal.title = `Reveal ${entry.name} in ${platform.fileManager}`;
    reveal.addEventListener("click", () => revealInFileManager(entry.path));
    nameWrap.append(reveal);
    row.append(nameWrap);

    const size = document.createElement("div");
    size.className = "entry-size";
    if (entry.bytes === null && entry.kind === "folder") size.classList.add("pending");
    const sizeText = document.createElement("span");
    sizeText.textContent = sizeLabel(entry);
    size.append(sizeText);
    if (entry.bytes !== null && maxBytes > 0) {
      if (shareBase > 0) {
        size.title = `${((entry.bytes / shareBase) * 100).toFixed(1)}% of this folder`;
        if (entry.sizedAt) size.title += ` · calculated ${formatAge(entry.sizedAt)}`;
      }
      const bar = document.createElement("div");
      bar.className = "size-bar";
      const fill = document.createElement("span");
      fill.style.width = `${Math.max(1, (entry.bytes / maxBytes) * 100)}%`;
      bar.append(fill);
      size.append(bar);
    }
    row.append(size);
    entriesElement.append(row);
  }
}

function renderScanControls() {
  const hasFolders = folders().length > 0;
  scanButton.classList.toggle("stop", jobCoversHere());
  if (state.loading) {
    scanButton.disabled = true;
  } else if (jobCoversHere()) {
    scanButton.disabled = false;
    scanLabel.textContent = "Stop";
  } else {
    scanButton.disabled = !hasFolders;
    scanLabel.textContent = hasFolders && !missingFolderSizes() ? "Recalculate" : "Calculate folder sizes";
  }

  scanStatus.classList.remove("error");
  const job = state.job;
  if (jobIsActive()) {
    const checked = plural(job.scanned, "item");
    if (job.covers) {
      const current = job.current ? ` · ${readablePathName(job.current)}` : "";
      scanStatus.textContent = job.status === "queued"
        ? "Starting folder size calculation…"
        : `Calculating folder sizes${current} · ${checked} checked…`;
    } else {
      scanStatus.textContent = `Calculating sizes in ${job.path} in the background · ${checked} checked…`;
    }
    return;
  }
  if (job && job.status === "error" && job.path === state.path) {
    scanStatus.textContent = job.error || "Folder scan failed.";
    scanStatus.classList.add("error");
    return;
  }
  const times = folders().map((entry) => entry.sizedAt).filter(Boolean);
  if (times.length === 0) {
    scanStatus.textContent = hasFolders && !settings.auto
      ? "Folder sizes aren't calculated yet. Turn on Auto-calculate or select Calculate folder sizes."
      : "";
    return;
  }
  let text = `Folder sizes calculated ${formatAge(Math.min(...times))}.`;
  if (missingFolderSizes()) text = `Some folder sizes are missing. Others calculated ${formatAge(Math.min(...times))}.`;
  if (job && job.path === state.path && job.status === "done" && job.errors) {
    text += ` ${plural(job.errors, "item")} ${platform.system} couldn't read.`;
  }
  scanStatus.textContent = text;
}

function render() {
  renderHeading();
  renderEntries();
  renderScanControls();
}

/* ---------- navigation ---------- */

function setLocation(path, push) {
  const url = `/?path=${encodeURIComponent(path)}`;
  if (push) window.history.pushState({ path }, "", url);
  else window.history.replaceState({ path }, "", url);
  document.title = `${readablePathName(path)} · Disk Scout`;
}

async function browse(path, { push = true } = {}) {
  const token = ++state.browseToken;
  state.loading = true;
  state.autoTriedFor = null;
  folderName.textContent = "Loading…";
  folderPath.textContent = path;
  folderTotal.hidden = true;
  itemCount.textContent = "";
  renderScanControls();
  entriesElement.replaceChildren();
  const loading = document.createElement("div");
  loading.className = "empty-state";
  loading.textContent = "Reading folder…";
  entriesElement.append(loading);

  try {
    const result = await request(`/api/browse?path=${encodeURIComponent(path)}`);
    if (token !== state.browseToken) return;
    state.path = result.path;
    state.parent = result.parent;
    state.crumbs = result.crumbs || crumbsFor(result.path);
    state.entries = result.entries;
    state.total = result.total;
    state.volume = result.volume;
    state.job = result.job;
    state.loading = false;
    setLocation(state.path, push && state.path !== window.history.state?.path);
    upButton.disabled = !result.parent;
    renderBreadcrumbs(state.crumbs);
    render();
    if (jobIsActive()) schedulePoll();
    else maybeAutoScan();
  } catch (error) {
    if (token !== state.browseToken) return;
    state.loading = false;
    state.path = path;
    state.parent = parentOf(path);
    state.crumbs = crumbsFor(path);
    state.entries = [];
    state.total = null;
    folderName.textContent = "Couldn't open folder";
    upButton.disabled = !state.parent;
    itemCount.textContent = "";
    renderBreadcrumbs(state.crumbs);
    entriesElement.replaceChildren();
    const failure = document.createElement("div");
    failure.className = "empty-state error";
    failure.textContent = error.message;
    entriesElement.append(failure);
    renderScanControls();
  }
}

function goUp() {
  if (state.parent) browse(state.parent);
}

/* ---------- scanning ---------- */

function applySizes(sizes, total) {
  state.entries = state.entries.map((entry) => {
    if (entry.kind !== "folder") return entry;
    const known = sizes[entry.name];
    return known ? { ...entry, bytes: known.bytes, sizedAt: known.sizedAt } : entry;
  });
  state.total = total;
}

function maybeAutoScan() {
  if (!settings.auto || state.loading || jobIsActive()) return;
  if (state.autoTriedFor === state.path || !missingFolderSizes()) return;
  state.autoTriedFor = state.path;
  startScan(false);
}

async function startScan(force) {
  const path = state.path;
  state.job = { status: "queued", covers: true, scanned: 0, path };
  renderScanControls();
  try {
    const result = await postJson("/api/scan", { path, depth: settings.depth, force });
    if (path !== state.path) return;
    state.job = result.job;
    render();
    schedulePoll(0);
  } catch (error) {
    if (path !== state.path) return;
    state.job = null;
    renderScanControls();
    scanStatus.textContent = error.message;
    scanStatus.classList.add("error");
  }
}

async function cancelScan() {
  if (!state.job) return;
  try {
    await postJson("/api/scan/cancel", { id: state.job.id });
  } catch (error) {
    scanStatus.textContent = error.message;
    scanStatus.classList.add("error");
  }
  schedulePoll(0);
}

function schedulePoll(delay = 700) {
  if (state.pollTimer !== null) window.clearTimeout(state.pollTimer);
  state.pollTimer = window.setTimeout(poll, delay);
}

async function poll() {
  state.pollTimer = null;
  const path = state.path;
  try {
    const result = await request(`/api/status?path=${encodeURIComponent(path)}`);
    if (path !== state.path || state.loading) return;
    const wasCovering = jobCoversHere();
    state.job = result.job;
    applySizes(result.sizes, result.total);
    render();
    if (jobIsActive()) {
      schedulePoll();
    } else if (!wasCovering) {
      // A scan of another folder just finished; now it's this folder's turn.
      maybeAutoScan();
    }
  } catch (error) {
    scanStatus.textContent = error.message;
    scanStatus.classList.add("error");
    schedulePoll(3000);
  }
}

async function revealInFileManager(path) {
  try {
    await postJson("/api/reveal", { path });
  } catch (error) {
    scanStatus.textContent = error.message;
    scanStatus.classList.add("error");
  }
}

/* ---------- events ---------- */

scanButton.addEventListener("click", () => {
  if (jobCoversHere()) cancelScan();
  else startScan(!missingFolderSizes());
});
upButton.addEventListener("click", goUp);
refreshButton.addEventListener("click", () => browse(state.path, { push: false }));
rootSelect.addEventListener("change", () => {
  const target = rootSelect.value;
  rootSelect.value = "";
  if (target) browse(target);
});
autoToggle.addEventListener("change", () => {
  saveSetting("auto", autoToggle.checked);
  if (autoToggle.checked) {
    state.autoTriedFor = null;
    maybeAutoScan();
  }
  renderScanControls();
});
depthSelect.addEventListener("change", () => saveSetting("depth", Number(depthSelect.value)));
for (const button of sortButtons) {
  button.addEventListener("click", () => {
    saveSetting("sort", button.dataset.sort);
    renderEntries();
  });
}
window.addEventListener("popstate", (event) => {
  const path = event.state?.path || new URLSearchParams(window.location.search).get("path");
  if (path) browse(path, { push: false });
});
window.addEventListener("keydown", (event) => {
  if ((event.metaKey || event.altKey) && event.key === "ArrowUp") {
    event.preventDefault();
    goUp();
  }
});

async function initialize() {
  autoToggle.checked = settings.auto;
  try {
    const result = await request("/api/roots");
    platform.system = result.system || platform.system;
    platform.fileManager = result.fileManager || platform.fileManager;
    if (platform.system === "Windows") {
      sizeNote.textContent = "Sizes are the space files take on disk, as Explorer's “Size on disk” shows them.";
    }
    for (let depth = 1; depth <= result.maxDepth; depth += 1) {
      const option = document.createElement("option");
      option.value = String(depth);
      option.textContent = `${depth} level${depth === 1 ? "" : "s"}`;
      depthSelect.append(option);
    }
    if (!(settings.depth >= 1 && settings.depth <= result.maxDepth)) settings.depth = result.defaultDepth;
    depthSelect.value = String(settings.depth);

    for (const root of result.roots) {
      const option = document.createElement("option");
      option.value = root.path;
      option.textContent = root.name;
      rootSelect.append(option);
    }
    rootSelect.value = "";
    if (result.background) {
      // Keep the launcher-started server alive while this page is open.
      window.setInterval(() => request("/api/ping").catch(() => {}), 120000);
    }
    const requested = new URLSearchParams(window.location.search).get("path");
    const home = result.roots.find((root) => root.name === "Home") || result.roots[0];
    await browse(requested || home.path, { push: false });
  } catch (error) {
    folderName.textContent = "Can't connect";
    entriesElement.replaceChildren();
    const failure = document.createElement("div");
    failure.className = "empty-state error";
    failure.textContent = error.message;
    entriesElement.append(failure);
  }
}

initialize();

// The About page shared by all of Hardus's apps (AboutKit, synced into web/aboutkit/).
document.querySelector("#about-button").addEventListener("click", () => {
  window.AboutKit.open({
    version: WEB_VERSION,
    theme: { background: "#101311", text: "#f1f3ed", accent: "#c5f36d" },
  });
});
