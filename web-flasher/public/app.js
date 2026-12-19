const els = {
  appTitle: document.getElementById("app-title"),
  repoLink: document.getElementById("repo-link"),
  refreshBtn: document.getElementById("refresh-btn"),
  compatBanner: document.getElementById("compat-banner"),
  errorBanner: document.getElementById("error-banner"),
  syncStatus: document.getElementById("sync-status"),
  screenSelect: document.getElementById("screen-select"),
  branchSelect: document.getElementById("branch-select"),
  versionSelect: document.getElementById("version-select"),
  releaseMeta: document.getElementById("release-meta"),
  metaBadge: document.getElementById("meta-badge"),
  metaDate: document.getElementById("meta-date"),
  metaSize: document.getElementById("meta-size"),
  metaGithubLink: document.getElementById("meta-github-link"),
  eraseSettingsCheckbox: document.getElementById("erase-settings-checkbox"),
  flashBtn: document.getElementById("flash-btn"),
  flashProgressWrap: document.getElementById("flash-progress-wrap"),
  flashStatus: document.getElementById("flash-status"),
  flashPercent: document.getElementById("flash-percent"),
  flashProgress: document.getElementById("flash-progress"),
  flashLog: document.getElementById("flash-log"),
  downloadLinks: document.getElementById("download-links"),
  otaDownload: document.getElementById("ota-download"),
  factoryDownload: document.getElementById("factory-download"),
  notesVersion: document.getElementById("notes-version"),
  releaseNotes: document.getElementById("release-notes"),
};

const SCREEN_STORAGE_KEY = "flightclock.selectedScreen";
// ESP32-C3 min_spiffs partition table: NVS lives at 0x9000..0xDFFF, otadata at 0xE000.
const NVS_OFFSET = 0x9000;
const OTADATA_OFFSET = 0xe000;

let state = {
  repo: "",
  defaultBranch: "main",
  screens: [
    { id: "1.28-gc9a01", label: '1.28" Round — GC9A01 (240×240)' },
    { id: "2.1-gc9b72", label: '2.1" Round — GC9B72 (360×360)' },
  ],
  branches: [],
  releasesByBranch: {},
};

let selectedRelease = null;
let isFlashing = false;
let domPurifyPromise;
let esptoolPromise;

function loadDOMPurify() {
  domPurifyPromise ??= import("https://esm.sh/dompurify@3.2.4").then(
    (mod) => mod.default ?? mod
  );
  return domPurifyPromise;
}

function loadEsptool() {
  esptoolPromise ??= import("https://cdn.jsdelivr.net/npm/esptool-js@0.7.1/+esm");
  return esptoolPromise;
}

async function safeSetHTML(el, html) {
  const elements = ["p", "h3", "h4", "ul", "ol", "li", "strong", "em", "code", "pre", "br", "a"];
  const attributes = ["href", "target", "rel"];

  if ("setHTML" in Element.prototype) {
    el.setHTML(html, { sanitizer: { elements, attributes } });
  } else {
    const DOMPurify = await loadDOMPurify();
    el.innerHTML = DOMPurify.sanitize(html, {
      ALLOWED_TAGS: [...elements, "#text"],
      ALLOWED_ATTR: attributes,
      ALLOW_ARIA_ATTR: false,
      ALLOW_DATA_ATTR: false,
      KEEP_CONTENT: false,
    });
  }
}

function escapeHtml(str) {
  return str
    .replaceAll("&", "&amp;")
    .replaceAll("<", "&lt;")
    .replaceAll(">", "&gt;")
    .replaceAll('"', "&quot;");
}

function formatInlineMarkdown(text) {
  let out = escapeHtml(text);
  out = out.replace(/`([^`]+)`/g, "<code>$1</code>");
  out = out.replace(/\*\*([^*]+)\*\*/g, "<strong>$1</strong>");
  out = out.replace(/\*([^*]+)\*/g, "<em>$1</em>");
  out = out.replace(
    /\[([^\]]+)\]\((https?:\/\/[^\s)]+)\)/g,
    '<a href="$2" target="_blank" rel="noopener noreferrer">$1</a>'
  );
  out = out.replace(
    /(^|[\s(])(https?:\/\/[^\s<)]+)/g,
    '$1<a href="$2" target="_blank" rel="noopener noreferrer">$2</a>'
  );
  return out;
}

function markdownToHtml(markdown) {
  if (!markdown || !markdown.trim()) {
    return "<p>No release notes were provided for this version.</p>";
  }

  const lines = markdown.replace(/\r\n/g, "\n").split("\n");
  const html = [];
  let inList = false;

  const closeList = () => {
    if (inList) {
      html.push("</ul>");
      inList = false;
    }
  };

  for (const rawLine of lines) {
    const line = rawLine.trim();
    if (!line) {
      closeList();
      continue;
    }
    if (line.startsWith("### ")) {
      closeList();
      html.push(`<h4>${formatInlineMarkdown(line.slice(4))}</h4>`);
    } else if (line.startsWith("## ") || line.startsWith("# ")) {
      closeList();
      const title = line.replace(/^#{1,2}\s+/, "");
      html.push(`<h3>${formatInlineMarkdown(title)}</h3>`);
    } else if (/^[-*]\s+/.test(line)) {
      if (!inList) {
        html.push("<ul>");
        inList = true;
      }
      html.push(`<li>${formatInlineMarkdown(line.replace(/^[-*]\s+/, ""))}</li>`);
    } else {
      closeList();
      html.push(`<p>${formatInlineMarkdown(line)}</p>`);
    }
  }

  closeList();
  return html.join("\n");
}

function formatBytes(bytes) {
  if (!bytes) return "";
  if (bytes < 1024) return `${bytes} B`;
  if (bytes < 1024 * 1024) return `${(bytes / 1024).toFixed(1)} KB`;
  return `${(bytes / (1024 * 1024)).toFixed(2)} MB`;
}

function formatDate(iso) {
  if (!iso) return "";
  const d = new Date(iso);
  if (Number.isNaN(d.getTime())) return iso;
  return new Intl.DateTimeFormat(undefined, {
    dateStyle: "medium",
    timeStyle: "short",
  }).format(d);
}

function isWebSerialSupported() {
  return window.isSecureContext && "serial" in navigator;
}

function checkBrowserCompatibility() {
  if (!window.isSecureContext) {
    els.compatBanner.textContent =
      "Web Serial requires HTTPS (or localhost). Please access this flasher over HTTPS to flash via USB.";
    els.compatBanner.hidden = false;
  } else if (!("serial" in navigator)) {
    els.compatBanner.textContent =
      "Your browser does not support Web Serial. Please open this page in Google Chrome, Microsoft Edge, or Opera to flash over USB.";
    els.compatBanner.hidden = false;
  } else {
    els.compatBanner.hidden = true;
  }
}

function showError(message) {
  if (!message) {
    els.errorBanner.hidden = true;
    els.errorBanner.textContent = "";
    return;
  }
  els.errorBanner.textContent = message;
  els.errorBanner.hidden = false;
}

function appendLog(text) {
  els.flashLog.textContent += text;
  els.flashLog.scrollTop = els.flashLog.scrollHeight;
}

function setProgress(statusText, percent) {
  els.flashStatus.textContent = statusText;
  if (typeof percent === "number") {
    const clamped = Math.max(0, Math.min(100, Math.round(percent)));
    els.flashProgress.value = clamped;
    els.flashPercent.textContent = `${clamped}%`;
  } else {
    els.flashProgress.removeAttribute("value");
    els.flashPercent.textContent = "";
  }
}

function getSelectedScreenId() {
  return els.screenSelect.value || "1.28-gc9a01";
}

function getSelectedVariant() {
  if (!selectedRelease) return null;
  const screenId = getSelectedScreenId();
  if (selectedRelease.variants && selectedRelease.variants[screenId]) {
    return selectedRelease.variants[screenId];
  }
  if (screenId === "1.28-gc9a01") {
    return {
      id: screenId,
      factoryAsset: selectedRelease.factoryAsset,
      otaAsset: selectedRelease.otaAsset,
      flashable: Boolean(selectedRelease.factoryAsset),
    };
  }
  return null;
}

function updateFlashButtonState() {
  if (isFlashing) {
    els.flashBtn.disabled = true;
    els.flashBtn.textContent = "Flashing…";
    return;
  }

  const variant = getSelectedVariant();
  els.flashBtn.textContent = "Flash via USB";
  els.flashBtn.disabled = !variant?.flashable || !isWebSerialSupported();
}

function populateScreens() {
  const screens = state.screens?.length
    ? state.screens
    : [
        { id: "1.28-gc9a01", label: '1.28" Round — GC9A01 (240×240)' },
        { id: "2.1-gc9b72", label: '2.1" Round — GC9B72 (360×360)' },
      ];
  const saved = (() => {
    try {
      return localStorage.getItem(SCREEN_STORAGE_KEY);
    } catch {
      return null;
    }
  })();
  const current = els.screenSelect.value || saved || screens[0].id;

  els.screenSelect.replaceChildren();
  for (const screen of screens) {
    const opt = document.createElement("option");
    opt.value = screen.id;
    opt.textContent = screen.label;
    els.screenSelect.append(opt);
  }
  els.screenSelect.value = screens.some((s) => s.id === current) ? current : screens[0].id;
}

function populateBranches() {
  els.branchSelect.replaceChildren();
  if (!state.branches.length) {
    const opt = document.createElement("option");
    opt.value = "";
    opt.textContent = "No releases found";
    els.branchSelect.append(opt);
    els.branchSelect.disabled = true;
    els.versionSelect.disabled = true;
    renderSelectedRelease(null);
    return;
  }

  for (const branch of state.branches) {
    const count = state.releasesByBranch[branch]?.length ?? 0;
    const opt = document.createElement("option");
    opt.value = branch;
    opt.textContent = `${branch} (${count})`;
    els.branchSelect.append(opt);
  }

  els.branchSelect.disabled = false;
  const preferred = state.branches.includes(state.defaultBranch)
    ? state.defaultBranch
    : state.branches[0];
  els.branchSelect.value = preferred;
  populateVersions(preferred);
}

function populateVersions(branch) {
  els.versionSelect.replaceChildren();
  const list = state.releasesByBranch[branch] ?? [];

  if (!list.length) {
    const opt = document.createElement("option");
    opt.value = "";
    opt.textContent = "No versions on this branch";
    els.versionSelect.append(opt);
    els.versionSelect.disabled = true;
    renderSelectedRelease(null);
    return;
  }

  list.forEach((rel, index) => {
    const opt = document.createElement("option");
    opt.value = rel.tag;
    const suffix = index === 0 ? " (Latest)" : rel.prerelease ? " (Pre-release)" : "";
    opt.textContent = `${rel.tag}${suffix}`;
    els.versionSelect.append(opt);
  });

  els.versionSelect.disabled = false;
  els.versionSelect.value = list[0].tag;
  renderSelectedRelease(list[0]);
}

async function renderSelectedRelease(release) {
  selectedRelease = release;

  if (!release) {
    els.releaseMeta.hidden = true;
    els.downloadLinks.hidden = true;
    els.notesVersion.textContent = "";
    updateFlashButtonState();
    await safeSetHTML(els.releaseNotes, "<p>No firmware release selected.</p>");
    return;
  }

  const variant = getSelectedVariant();
  const screenObj = state.screens?.find((s) => s.id === getSelectedScreenId());
  const screenLabel = screenObj ? screenObj.label : getSelectedScreenId();

  els.releaseMeta.hidden = false;
  els.metaBadge.textContent = release.prerelease ? "Pre-release" : "Stable";
  els.metaDate.textContent = release.publishedAt ? `Published ${formatDate(release.publishedAt)}` : "";
  els.metaSize.textContent = variant?.factoryAsset
    ? `Factory image: ${formatBytes(variant.factoryAsset.size)}`
    : `No ${screenLabel} binary in this release`;
  els.metaGithubLink.href = release.htmlUrl || `https://github.com/${state.repo}/releases`;

  const encodedTag = encodeURIComponent(release.tag);
  updateFlashButtonState();

  const hasDownloads = Boolean(variant?.otaAsset || variant?.factoryAsset);
  els.downloadLinks.hidden = !hasDownloads;

  if (variant?.otaAsset) {
    els.otaDownload.href = `/api/firmware/${encodedTag}/${encodeURIComponent(variant.otaAsset.name)}`;
    els.otaDownload.hidden = false;
  } else {
    els.otaDownload.hidden = true;
  }

  if (variant?.factoryAsset) {
    els.factoryDownload.href = `/api/firmware/${encodedTag}/${encodeURIComponent(variant.factoryAsset.name)}`;
    els.factoryDownload.hidden = false;
  } else {
    els.factoryDownload.hidden = true;
  }

  els.notesVersion.textContent = `${release.branch} · ${release.tag}`;
  await safeSetHTML(els.releaseNotes, markdownToHtml(release.notes));
}

async function flashSelectedRelease() {
  const variant = getSelectedVariant();
  if (isFlashing || !selectedRelease || !variant?.factoryAsset || !isWebSerialSupported()) {
    return;
  }

  showError("");

  let port;
  try {
    port = await navigator.serial.requestPort({});
  } catch (err) {
    if (err?.name === "NotFoundError") {
      return;
    }
    showError(`Could not open serial port: ${err.message}`);
    return;
  }

  const eraseAll = Boolean(els.eraseSettingsCheckbox?.checked);

  isFlashing = true;
  els.screenSelect.disabled = true;
  els.branchSelect.disabled = true;
  els.versionSelect.disabled = true;
  els.refreshBtn.disabled = true;
  if (els.eraseSettingsCheckbox) {
    els.eraseSettingsCheckbox.disabled = true;
  }
  updateFlashButtonState();

  els.flashProgressWrap.hidden = false;
  els.flashLog.textContent = "";
  setProgress(`Downloading ${variant.factoryAsset.name}…`, null);

  let transport = null;
  try {
    const encodedTag = encodeURIComponent(selectedRelease.tag);
    const encodedFile = encodeURIComponent(variant.factoryAsset.name);
    const fwUrl = `/api/firmware/${encodedTag}/${encodedFile}`;

    const [fwRes, { Transport, ESPLoader }] = await Promise.all([
      fetch(fwUrl),
      loadEsptool(),
    ]);
    if (!fwRes.ok) {
      throw new Error(`Firmware download failed (HTTP ${fwRes.status})`);
    }
    const firmwareBytes = new Uint8Array(await fwRes.arrayBuffer());
    appendLog(`Downloaded ${variant.factoryAsset.name} (${formatBytes(firmwareBytes.length)})\n`);

    setProgress("Connecting to ESP32-C3…", null);
    transport = new Transport(port, true);

    const terminal = {
      clean: () => {
        els.flashLog.textContent = "";
      },
      writeLine: (line) => appendLog(`${line}\n`),
      write: (chunk) => appendLog(chunk),
    };

    const esploader = new ESPLoader({
      transport,
      baudrate: 460800,
      terminal,
    });

    const chip = await esploader.main();
    appendLog(`Connected: ${chip}\n`);

    const fileArray =
      eraseAll || firmwareBytes.length <= OTADATA_OFFSET
        ? [{ data: firmwareBytes, address: 0x0 }]
        : [
            { data: firmwareBytes.slice(0, NVS_OFFSET), address: 0x0 },
            { data: firmwareBytes.slice(OTADATA_OFFSET), address: OTADATA_OFFSET },
          ];
    const totalBytes = fileArray.reduce((sum, part) => sum + part.data.length, 0);

    appendLog(
      eraseAll
        ? "Mode: Full flash erase (all settings will be wiped)\n"
        : "Mode: Preserving saved settings (skipping NVS partition 0x9000–0xDFFF)\n"
    );
    setProgress(
      eraseAll
        ? `Erasing & flashing ${selectedRelease.tag}…`
        : `Flashing ${selectedRelease.tag}…`,
      null
    );
    await esploader.writeFlash({
      fileArray,
      flashSize: "keep",
      flashMode: "keep",
      flashFreq: "keep",
      eraseAll,
      compress: true,
      reportProgress: (fileIndex, written, _total) => {
        let completedBefore = 0;
        for (let i = 0; i < fileIndex; i++) {
          completedBefore += fileArray[i].data.length;
        }
        const pct = totalBytes > 0 ? ((completedBefore + written) / totalBytes) * 100 : 0;
        setProgress(`Flashing ${selectedRelease.tag}…`, pct);
      },
    });

    setProgress("Resetting device…", 100);
    await esploader.after("hard_reset");

    appendLog("\nDone! Tap RST if the screen does not reboot automatically.\n");
    setProgress(`Successfully flashed ${selectedRelease.tag}!`, 100);
  } catch (err) {
    appendLog(`\nError: ${err.message}\n`);
    setProgress("Flashing failed", 0);
    showError(
      `Flashing failed: ${err.message}. If the board didn't connect, hold BOOT, tap RST, release BOOT, and try again.`
    );
  } finally {
    if (transport) {
      try {
        await transport.disconnect();
      } catch {
        // Ignore disconnect errors if the device already reset
      }
    }
    isFlashing = false;
    els.screenSelect.disabled = false;
    els.branchSelect.disabled = !state.branches.length;
    els.versionSelect.disabled = !(state.releasesByBranch[els.branchSelect.value]?.length);
    els.refreshBtn.disabled = false;
    if (els.eraseSettingsCheckbox) {
      els.eraseSettingsCheckbox.disabled = false;
    }
    updateFlashButtonState();
  }
}

async function loadReleases(forceRefresh = false) {
  showError("");
  els.refreshBtn.disabled = true;
  els.syncStatus.textContent = forceRefresh ? "Refreshing from GitHub…" : "Loading releases…";

  try {
    const res = await fetch(forceRefresh ? "/api/releases?refresh=1" : "/api/releases");
    const data = await res.json();
    if (!res.ok) {
      throw new Error(data.error || `Request failed (${res.status})`);
    }

    state = data;
    if (data.appTitle) {
      els.appTitle.textContent = data.appTitle;
      document.title = `${data.appTitle} — Web Flasher`;
    }
    if (data.repo) {
      els.repoLink.href = `https://github.com/${data.repo}`;
    }

    populateScreens();

    const total = Object.values(data.releasesByBranch || {}).reduce((sum, l) => sum + l.length, 0);
    els.syncStatus.textContent =
      total > 0
        ? `${total} release${total === 1 ? "" : "s"} synced · ${formatDate(data.fetchedAt)}`
        : "No GitHub releases published yet";

    populateBranches();
  } catch (err) {
    showError(`Could not load releases from GitHub: ${err.message}`);
    els.syncStatus.textContent = "Sync failed";
  } finally {
    els.refreshBtn.disabled = false;
  }
}

els.screenSelect.addEventListener("change", () => {
  try {
    localStorage.setItem(SCREEN_STORAGE_KEY, els.screenSelect.value);
  } catch {
    // Ignore storage quota / privacy mode errors
  }
  renderSelectedRelease(selectedRelease);
});

els.branchSelect.addEventListener("change", () => {
  populateVersions(els.branchSelect.value);
});

els.versionSelect.addEventListener("change", () => {
  const list = state.releasesByBranch[els.branchSelect.value] ?? [];
  const selected = list.find((r) => r.tag === els.versionSelect.value) || null;
  renderSelectedRelease(selected);
});

els.refreshBtn.addEventListener("click", () => loadReleases(true));
els.flashBtn.addEventListener("click", () => flashSelectedRelease());

checkBrowserCompatibility();
populateScreens();
loadReleases(false);
