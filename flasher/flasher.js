// Trackk Charm WebSerial Flasher (zero-build static ESM).
// Safety flow and USB-JTAG reset sequence inspired by Paul O'Brien (@paulobrien / MoDaCo).
import { ESPLoader, Transport } from "https://cdn.jsdelivr.net/npm/esptool-js@0.4.5/bundle.js";

const $ = (id) => document.getElementById(id);
const BACKUP_BYTES = 0x400000; // 4 MB safety backup covering bootloader, NVS, partitions, factory app

let manifest = null;
let selectedBoard = null;
let port = null;
let transport = null;
let loader = null;

function log(line) {
  const el = $("consoleLog");
  if (el.textContent === "Ready.") el.textContent = "";
  el.textContent += line + "\n";
  el.scrollTop = el.scrollHeight;
}

const terminal = {
  clean() { $("consoleLog").textContent = ""; },
  writeLine(data) { log(String(data)); },
  write(data) {
    const el = $("consoleLog");
    el.textContent += String(data);
    el.scrollTop = el.scrollHeight;
  },
};

function showStep(num) {
  for (let i = 1; i <= 4; i++) {
    $(`step${i}`).hidden = i !== num;
  }
}

function bytesToHex(buf) {
  return Array.from(new Uint8Array(buf))
    .map((b) => b.toString(16).padStart(2, "0"))
    .join("");
}

async function sha256Hex(uint8) {
  const hash = await crypto.subtle.digest("SHA-256", uint8);
  return bytesToHex(hash);
}

function uint8ToBinaryString(bytes) {
  let out = "";
  const chunk = 0x8000;
  for (let i = 0; i < bytes.length; i += chunk) {
    out += String.fromCharCode(...bytes.subarray(i, i + chunk));
  }
  return out;
}

// Match Paul O'Brien's ESP32-S3 native USB-Serial/JTAG reset fix:
// assert RTS after DTR=false before releasing so the RAM stub exits cleanly.
async function restartEsp32S3() {
  if (!transport) return;
  try {
    await transport.setDTR(false);
    await transport.setRTS(true);
    await new Promise((r) => setTimeout(r, 120));
    await transport.setRTS(false);
  } catch (err) {
    log(`Reset hint failed: ${err.message || err}`);
  }
  try {
    await transport.disconnect();
  } catch {
    // Ignore close errors after reset
  }
  transport = null;
  loader = null;
  port = null;
}

function renderBoards() {
  const list = $("boardList");
  list.innerHTML = "";
  for (const board of manifest.boards) {
    const btn = document.createElement("button");
    btn.type = "button";
    btn.className = "board-btn" + (selectedBoard?.id === board.id ? " selected" : "");
    btn.innerHTML = `
      <span class="board-left">
        <span class="board-icon ${board.shape === "round" ? "round" : ""}"></span>
        <span>
          <span class="board-name">${board.name}</span>
          <span class="board-detail">${board.detail}</span>
        </span>
      </span>
      <span class="pill ${board.status === "verified" ? "verified" : "beta"}">${board.status_label}</span>
    `;
    btn.addEventListener("click", () => {
      selectedBoard = board;
      $("confirmBoard").checked = false;
      $("confirmBoardLabel").textContent = board.marking;
      $("btnConnect").disabled = true;
      renderBoards();
    });
    list.appendChild(btn);
  }
}

async function init() {
  if (!("serial" in navigator)) {
    $("unsupported").hidden = false;
  }
  try {
    const res = await fetch("firmware/manifest.json", { cache: "no-store" });
    if (!res.ok) throw new Error(`HTTP ${res.status}`);
    manifest = await res.json();
    selectedBoard = manifest.boards[0] || null;
    if (selectedBoard) {
      $("confirmBoardLabel").textContent = selectedBoard.marking;
    }
    renderBoards();
    log(`Loaded manifest v${manifest.fw_version} (${manifest.boards.length} boards).`);
  } catch (err) {
    $("boardList").innerHTML = `<div class="banner warn">Failed to load firmware manifest: ${err.message}</div>`;
    log(`Manifest error: ${err.message}`);
  }
}

$("confirmBoard").addEventListener("change", (e) => {
  $("btnConnect").disabled = !("serial" in navigator) || !selectedBoard || !e.target.checked;
});

$("confirmFlash").addEventListener("change", (e) => {
  $("btnFlash").disabled = !e.target.checked;
});

$("btnConnect").addEventListener("click", async () => {
  try {
    log(`Requesting USB serial port for ${selectedBoard.name}...`);
    port = await navigator.serial.requestPort({ filters: [{ usbVendorId: 0x303a }] });
    transport = new Transport(port, true);
    loader = new ESPLoader({
      transport,
      baudrate: 460800,
      terminal,
      enableTracing: false,
    });
    const chip = await loader.main();
    log(`Connected chip: ${chip}`);
    if (!String(chip).includes("ESP32-S3")) {
      throw new Error(`Expected ESP32-S3, got ${chip}. Disconnecting.`);
    }
    const flashSize = await loader.getFlashSize();
    log(`Detected flash size: ${flashSize} MB (expected ${selectedBoard.flash_mb} MB).`);
    $("chipInfo").innerHTML =
      `<strong>${chip}</strong> connected<br>` +
      `Detected flash: <code>${flashSize} MB</code> &middot; Target: <code>${selectedBoard.id}</code> (v${selectedBoard.fw_version})`;
    if (flashSize && flashSize !== selectedBoard.flash_mb) {
      $("chipInfo").innerHTML +=
        `<br><span style="color:#fbbf24">Warning: detected flash (${flashSize} MB) differs from ${selectedBoard.name} (${selectedBoard.flash_mb} MB). Stop and verify your PCB!</span>`;
    }
    showStep(2);
  } catch (err) {
    log(`Connect failed: ${err.message || err}`);
    await restartEsp32S3();
  }
});

$("btnBackup").addEventListener("click", async () => {
  $("btnBackup").disabled = true;
  $("btnSkipBackup").disabled = true;
  $("backupProgWrap").hidden = false;
  try {
    log(`Reading first 4 MB (0x0..0x${BACKUP_BYTES.toString(16)}) for backup...`);
    const data = await loader.readFlash(0x0, BACKUP_BYTES, (_packet, progress, total) => {
      const pct = Math.min(100, Math.round((progress / total) * 100));
      $("backupProgFill").style.width = `${pct}%`;
      $("backupProgTxt").textContent = `${pct}%`;
    });
    const digest = await sha256Hex(data);
    $("backupHash").textContent = `Backup verified · SHA-256: ${digest}`;
    log(`Backup SHA-256: ${digest}`);
    const blob = new Blob([data], { type: "application/octet-stream" });
    const url = URL.createObjectURL(blob);
    const a = document.createElement("a");
    a.href = url;
    a.download = `${selectedBoard.id}-factory-4mb-backup.bin`;
    a.click();
    URL.revokeObjectURL(url);
    prepareStep3();
  } catch (err) {
    log(`Backup error: ${err.message || err}`);
    $("btnBackup").disabled = false;
    $("btnSkipBackup").disabled = false;
  }
});

$("btnSkipBackup").addEventListener("click", () => {
  log("User confirmed an existing flash backup.");
  prepareStep3();
});

function prepareStep3() {
  $("flashTitle").textContent = `Install v${selectedBoard.fw_version} on ${selectedBoard.name}`;
  const totalBytes = selectedBoard.parts.reduce((acc, p) => acc + p.size, 0);
  $("flashSummary").innerHTML =
    `<strong>${selectedBoard.name}</strong> &middot; ${(totalBytes / 1024).toFixed(0)} KB total across ${selectedBoard.parts.length} regions<br>` +
    selectedBoard.parts
      .map((p) => `<code>0x${p.offset.toString(16)}</code> &rarr; <code>${p.path}</code> (${(p.size / 1024).toFixed(1)} KB)`)
      .join("<br>");
  $("confirmFlash").checked = false;
  $("btnFlash").disabled = true;
  showStep(3);
}

$("btnFlash").addEventListener("click", async () => {
  $("btnFlash").disabled = true;
  $("btnDisconnect2").disabled = true;
  $("flashProgWrap").hidden = false;
  try {
    const fileArray = [];
    for (const part of selectedBoard.parts) {
      log(`Fetching & verifying ${part.path}...`);
      const res = await fetch(part.path, { cache: "no-store" });
      if (!res.ok) throw new Error(`Failed to fetch ${part.path}: HTTP ${res.status}`);
      const bytes = new Uint8Array(await res.arrayBuffer());
      const digest = await sha256Hex(bytes);
      if (bytes.length !== part.size || digest !== part.sha256) {
        throw new Error(`Checksum mismatch on ${part.path}. Expected ${part.sha256}, got ${digest}`);
      }
      log(`Verified ${part.path} (${digest.slice(0, 12)}…)`);
      fileArray.push({ data: uint8ToBinaryString(bytes), address: part.offset });
    }

    const totalSize = selectedBoard.parts.reduce((acc, p) => acc + p.size, 0);
    let writtenByFile = {};
    await loader.writeFlash({
      fileArray,
      flashSize: "keep",
      flashMode: "keep",
      flashFreq: "keep",
      eraseAll: false,
      compress: true,
      reportProgress(fileIndex, written) {
        writtenByFile[fileIndex] = written;
        const sum = Object.values(writtenByFile).reduce((a, b) => a + b, 0);
        const pct = Math.min(100, Math.round((sum / totalSize) * 100));
        $("flashProgFill").style.width = `${pct}%`;
        $("flashProgTxt").textContent = `${pct}%`;
      },
    });
    $("flashProgFill").style.width = "100%";
    $("flashProgTxt").textContent = "100%";
    log("Flash complete. Restarting ESP32-S3...");
    await restartEsp32S3();
    showStep(4);
  } catch (err) {
    log(`Flash error: ${err.message || err}`);
    $("btnFlash").disabled = false;
    $("btnDisconnect2").disabled = false;
  }
});

async function cancelAndRestart() {
  log("Cancelling and restarting board...");
  await restartEsp32S3();
  showStep(1);
}

$("btnDisconnect1").addEventListener("click", cancelAndRestart);
$("btnDisconnect2").addEventListener("click", cancelAndRestart);
$("btnRestart").addEventListener("click", () => showStep(1));

init();
