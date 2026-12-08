"use strict";

const get = id => document.getElementById(id);
const names = Array.from({length: 9}, (_, i) => "Pad " + (i + 1));
names.push("Knob CW", "Knob CCW", "Knob press");
const positions = [[12,44],[15,28],[27,17],[44,13],[61,20],[57,37],[61,66],[72,72],[83,81]];
const buttons = [];
const modifiers = ["Ctrl", "Shift", "Alt", "Win"];
const modifierLookup = new Map(modifiers.map((name, i) => [name.toUpperCase(), 1 << i]));
const keys = new Map();
for (const [offset, letters] of [[4, "ABCDEFGHIJKLMNOPQRSTUVWXYZ"], [30, "1234567890"]]) {
  [...letters].forEach((key, i) => keys.set(key, offset + i));
}
for (let i = 1; i <= 12; i++) keys.set("F" + i, 57 + i);
for (const [key, usage] of Object.entries({
  Enter: 40, Esc: 41, Backspace: 42, Tab: 43, Space: 44,
  Minus: 45, Equals: 46, LeftBracket: 47, RightBracket: 48, Backslash: 49,
  Semicolon: 51, Quote: 52, Grave: 53, Comma: 54, Period: 55, Slash: 56,
  CapsLock: 57, PrintScreen: 70, ScrollLock: 71, Pause: 72,
  Insert: 73, Home: 74, PageUp: 75, Delete: 76, End: 77, PageDown: 78,
  Right: 79, Left: 80, Down: 81, Up: 82, NumLock: 83, Menu: 101
})) keys.set(key, usage);
const keyLookup = new Map([...keys].map(([key, usage]) => [key.toUpperCase(), usage]));
const keyNames = new Map([...keys].map(([key, usage]) => [usage, key]));

let entries = names.map(() => "");
let selected = 0;
let revision = 0;
let dirty = false;
let connection = null;
let opening = false;
let flashTimer;

function encodeShortcut(value) {
  if (!value.trim()) return "0000";
  const parts = value.toUpperCase().split("+").map(part => part.trim());
  const key = keyLookup.get(parts.pop());
  if (!key) throw new Error("Use a key such as A, F4, Enter, Space, or Left.");
  let mask = 0;
  for (const part of parts) {
    const bit = modifierLookup.get(part);
    if (!bit || mask & bit) throw new Error("Use Ctrl, Shift, Alt or Win once per shortcut.");
    mask |= bit;
  }
  return [mask, key].map(byte => byte.toString(16).padStart(2, "0")).join("").toUpperCase();
}

function decodeShortcut(item) {
  if (!/^[0-9A-F]{4}$/.test(item)) throw new Error("The device sent an invalid shortcut.");
  if (item === "0000") return "";
  const mask = parseInt(item.slice(0, 2), 16);
  const usage = parseInt(item.slice(2), 16);
  const key = keyNames.get(usage);
  if (mask > 15 || !key) throw new Error("The map contains a key this editor does not support.");
  return [...modifiers.filter((_, i) => mask & (1 << i)), key].join("+");
}

function decodeMap(hex) {
  if (!/^(?:[0-9A-F]{4}){12}$/.test(hex)) throw new Error("The device sent an invalid map.");
  return hex.match(/.{4}/g).map(decodeShortcut);
}

function render() {
  const ready = !!connection?.ready;
  get("connect").textContent = connection ? "Disconnect" : "Connect USB";
  get("connect").disabled = opening;
  get("knob").setAttribute("aria-pressed", String(selected === 11));
  get("test").disabled = !ready;
  get("read").disabled = !ready || !!connection.pending;
  const invalidControl = entries.findIndex(value => {
    try { encodeShortcut(value); return false; }
    catch { return true; }
  });
  get("save").disabled = !ready || !!connection.pending || invalidControl !== -1;
  get("save").textContent = dirty ? "Save changes" : "Save to device";
  let error = "";
  try { encodeShortcut(entries[selected]); }
  catch (problem) { error = problem.message; }
  get("shortcut").setAttribute("aria-invalid", String(!!error));
  get("invalid").textContent = error || (invalidControl === -1 ? "" : names[invalidControl] + " has an invalid shortcut.");
  buttons.forEach((button, i) => {
    button.setAttribute("aria-pressed", String(i === selected));
    button.title = names[i] + " · " + (entries[i].trim() || "Unassigned");
  });
}

function select(index) {
  selected = index;
  get("selection").textContent = names[index];
  get("screen-label").textContent = "LEFT-FIELD";
  get("screen").textContent = names[index].toUpperCase();
  get("shortcut").value = entries[index];
  render();
}

function updateShortcut(value) {
  entries[selected] = value;
  dirty = true;
  revision++;
  render();
}

function showInput(index, combo) {
  get("screen-label").textContent = names[index].toUpperCase();
  get("screen").textContent = combo || "Unassigned";
  const oled = get("oled");
  clearTimeout(flashTimer);
  for (const button of buttons) button.classList.remove("hit");
  const button = buttons[index];
  button.classList.add("hit");
  oled.classList.add("hit");
  flashTimer = setTimeout(() => {
    button.classList.remove("hit");
    oled.classList.remove("hit");
  }, 220);
}

function addControl(index, button) {
  button.addEventListener("click", () => select(index));
  buttons[index] = button;
}

positions.forEach(([left, top], index) => {
  const button = document.createElement("button");
  button.type = "button";
  button.className = "pad";
  button.textContent = index + 1;
  button.setAttribute("aria-label", names[index]);
  button.style.left = left + "%";
  button.style.top = top + "%";
  get("pads").append(button);
  addControl(index, button);
});
for (let i = 9; i < 12; i++) {
  const button = document.createElement("button");
  button.type = "button";
  button.textContent = ["Turn right", "Turn left", "Knob press"][i - 9];
  get("encoder").append(button);
  addControl(i, button);
}
get("knob").addEventListener("click", () => select(11));

const status = message => { get("status").textContent = message; };

async function disconnect(session, message = "USB disconnected.") {
  if (connection !== session) return;
  opening = true;
  connection = null;
  clearInterval(session.heartbeat);
  get("mode").textContent = "";
  get("hardware").hidden = true;
  render();
  try {
    await session.reader.cancel();
  } catch {
    // A physical disconnect can close the reader first.
  }
  await session.readTask;
  try {
    await session.writer.close();
    await session.port.setSignals({dataTerminalReady: false, requestToSend: false});
  } catch {
    // A physical disconnect can also close the writer first.
  } finally {
    session.writer.releaseLock();
  }
  try { await session.port.close(); } catch { /* Port already gone. */ }
  opening = false;
  status(message);
  render();
}

async function send(session, text) {
  if (session !== connection) return false;
  try {
    await session.writer.write(new TextEncoder().encode(text + "\n"));
    return true;
  } catch {
    void disconnect(session, "USB connection lost.");
    return false;
  }
}

function requestMap(session, command) {
  session.pending = {revision, at: Date.now()};
  status(command === "GET" ? "Reading shortcuts…" : "Saving shortcuts…");
  render();
  void send(session, command);
}

function setMode(session) {
  get("mode").textContent = "Waiting for device…";
  void send(session, get("test").checked ? "TEST" : "RUN");
}

function receive(session, line) {
  if (line === "LEFTFIELD 1" && !session.ready) {
    session.ready = true;
    setMode(session);
    if (dirty) status("Connected. Your unsaved edits are still here.");
    else requestMap(session, "GET");
  } else if (line === "MODE TEST") {
    if (get("test").checked) get("mode").textContent = "Keyboard output paused";
  } else if (line === "MODE RUN") {
    if (!get("test").checked) get("mode").textContent = "Keyboard output active";
  } else if (line.startsWith("HW ")) {
    const match = /^HW (00|3C|3D) ([01])$/.exec(line);
    if (!match) return;
    session.hardwareStatus = true;
    const [, address, touch] = match;
    const oled = address === "00" ? "OLED not detected" : "OLED responded at 0x" + address;
    get("hardware").textContent = oled + " · " + (touch === "1" ? "Touch sensor ready" : "Touch sensor not detected");
    get("hardware").hidden = false;
  } else if (line.startsWith("CHORD ") || (!session.hardwareStatus && line.startsWith("INPUT "))) {
    const [, control, hex] = line.split(" ");
    const index = Number(control) - 1;
    if (!Number.isInteger(index) || index < 0 || index >= names.length) return;
    try {
      showInput(index, hex ? decodeShortcut(hex) : session.savedEntries?.[index]);
    } catch {
      showInput(index, "Unknown key");
    }
  } else if (line.startsWith("MAP ") || line.startsWith("SAVED ")) {
    const pending = session.pending;
    if (!pending) return;
    session.pending = null;
    const saved = line.startsWith("SAVED ");
    try {
      const incoming = decodeMap(line.slice(saved ? 6 : 4));
      session.savedEntries = incoming;
      if (pending.revision === revision) {
        entries = incoming;
        dirty = false;
        select(selected);
        status(saved ? "Shortcuts saved to Left-Field." : "Shortcuts loaded from Left-Field.");
      } else {
        status(saved ? "Earlier edits saved. You have newer unsaved edits." : "Read complete. Your newer edits are still here.");
      }
    } catch (error) { status(error.message); }
  } else if (line.startsWith("ERR ")) {
    session.pending = null;
    status(line.slice(4));
  }
  render();
}

async function readSerial(session) {
  const decoder = new TextDecoder();
  let buffer = "";
  try {
    while (session === connection) {
      const {value, done} = await session.reader.read();
      if (done || session !== connection) break;
      buffer += decoder.decode(value, {stream: true});
      const lines = buffer.split("\n");
      buffer = lines.pop();
      if (buffer.length > 128) buffer = "";
      for (const line of lines) receive(session, line.trim());
    }
  } catch {
    // Reopen the port after an interrupted stream.
  } finally {
    session.reader.releaseLock();
    if (session === connection) {
      queueMicrotask(() => void disconnect(session, "USB connection lost."));
    }
  }
}

async function connect() {
  if (connection) {
    await disconnect(connection);
    return;
  }
  if (!navigator.serial) {
    status("Open this mapper in Edge or Chrome from localhost or HTTPS to connect.");
    return;
  }
  opening = true;
  render();
  let port;
  try {
    port = await navigator.serial.requestPort();
    await port.open({baudRate: 115200});
    await port.setSignals({dataTerminalReady: true, requestToSend: true});
    const session = {
      port, reader: port.readable.getReader(), writer: port.writable.getWriter(),
      ready: false, pending: null, started: Date.now()
    };
    connection = session;
    status("Looking for Left-Field…");
    session.readTask = readSerial(session);
    void send(session, "HELLO");
    session.heartbeat = setInterval(() => {
      if (!session.ready) {
        if (Date.now() - session.started > 5000) {
          void disconnect(session, "This port did not answer as Left-Field.");
        } else { void send(session, "HELLO"); }
        return;
      }
      if (session.pending && Date.now() - session.pending.at > 4000) {
        void disconnect(session, "The device did not confirm the request. Reconnect and read its saved shortcuts.");
      }
    }, 800);
  } catch (error) {
    if (port?.readable) await port.close().catch(() => {});
    status(error.name === "NotFoundError" ? "No USB device selected." : "Could not open the USB port.");
  } finally {
    opening = false;
    render();
  }
}

get("connect").addEventListener("click", connect);
get("shortcut").addEventListener("input", event => updateShortcut(event.target.value));
get("clear").addEventListener("click", () => {
  get("shortcut").value = "";
  updateShortcut("");
  get("shortcut").focus();
});
get("test").addEventListener("change", () => setMode(connection));
get("read").addEventListener("click", () => {
  if (!dirty || window.confirm("Replace your unsaved edits with the shortcuts on the device?")) {
    requestMap(connection, "GET");
  }
});
get("save").addEventListener("click", () => {
  requestMap(connection, "SET " + entries.map(encodeShortcut).join(""));
});
select(0);
