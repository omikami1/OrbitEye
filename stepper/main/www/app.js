/* Stepper curtain portal: WS client, hold-to-jog, live telemetry. */
"use strict";

const $ = (id) => document.getElementById(id);
const el = {
  pos: $("pos"), rev: $("rev"), dir: $("dir"), sps: $("sps"), speed: $("speed"),
  enable: $("enable"), driver: $("driver"), link: $("link"), linkText: $("linkText"),
  ssid: $("ssid"), log: $("log"), offline: $("offline"), clear: $("clear"),
  up: $("up"), down: $("down"), stop: $("stop"),
};

let ws = null;
let connected = false;
let retryDelay = 400;
let holdDir = null;
let pingTimer = null;
let speedTimer = null;
let speedDragging = false;

const state = {
  pos: 0, sps: 800, moving: false, en: false, dir: "up",
  driver: false, usteps: 16,
};

/* ------------------------------------------------------------------- helpers */

function logLine(msg) {
  const t = new Date().toLocaleTimeString([], { hour12: false });
  el.log.textContent = `[${t}] ${msg}\n` + el.log.textContent;
  if (el.log.textContent.length > 3000) {
    el.log.textContent = el.log.textContent.slice(0, 3000);
  }
}

function send(obj) {
  if (ws && ws.readyState === WebSocket.OPEN) {
    ws.send(JSON.stringify(obj));
    return true;
  }
  return false;
}

function setLink(kind, label) {
  el.link.className = "pill " + kind;
  el.linkText.textContent = label;
}

/* ------------------------------------------------------------- hold-to-jog */

function startPing() {
  stopPing();
  send({ cmd: "ping" });
  pingTimer = setInterval(() => send({ cmd: "ping" }), 1000);
}

function stopPing() {
  if (pingTimer) {
    clearInterval(pingTimer);
    pingTimer = null;
  }
}

function startHold(dir, ev) {
  if (!connected) return;
  if (ev && ev.pointerId !== undefined && ev.currentTarget &&
      ev.currentTarget.setPointerCapture) {
    try { ev.currentTarget.setPointerCapture(ev.pointerId); } catch (_) {}
  }
  holdDir = dir;
  send({ cmd: "jog", dir });
  startPing();
  document.body.classList.add("holding");
  (dir === "up" ? el.up : el.down).classList.add("engaged");
}

function endHold() {
  if (!holdDir) return;
  holdDir = null;
  send({ cmd: "stop" });
  stopPing();
  document.body.classList.remove("holding");
  el.up.classList.remove("engaged");
  el.down.classList.remove("engaged");
}

function bindHold(button, dir) {
  button.addEventListener("pointerdown", (e) => { e.preventDefault(); startHold(dir, e); });
  for (const evt of ["pointerup", "pointercancel", "lostpointercapture"]) {
    button.addEventListener(evt, () => endHold());
  }
  button.addEventListener("contextmenu", (e) => e.preventDefault());
}

bindHold(el.up, "up");
bindHold(el.down, "down");

el.stop.addEventListener("pointerdown", (e) => {
  e.preventDefault();
  endHold();
  send({ cmd: "stop" });
});

window.addEventListener("blur", endHold);
document.addEventListener("visibilitychange", () => { if (document.hidden) endHold(); });
window.addEventListener("keydown", (e) => {
  if (e.repeat) return;
  if (e.key === "ArrowUp" || e.key.toLowerCase() === "w") startHold("up");
  else if (e.key === "ArrowDown" || e.key.toLowerCase() === "s") startHold("down");
  else if (e.key === " ") { endHold(); send({ cmd: "stop" }); }
});
window.addEventListener("keyup", (e) => {
  if (["ArrowUp", "ArrowDown", "w", "W", "s", "S"].includes(e.key)) endHold();
});

/* --------------------------------------------------------------- controls */

el.enable.addEventListener("change", () => {
  send({ cmd: "en", on: el.enable.checked });
});

el.speed.addEventListener("pointerdown", () => { speedDragging = true; });
el.speed.addEventListener("pointerup", () => { speedDragging = false; });
el.speed.addEventListener("blur", () => { speedDragging = false; });

el.speed.addEventListener("input", () => {
  const sps = Number(el.speed.value);
  el.sps.innerHTML = `${sps} <small>steps/s</small>`;
  clearTimeout(speedTimer);
  speedTimer = setTimeout(() => send({ cmd: "speed", sps }), 90);
});

el.clear.addEventListener("click", () => { el.log.textContent = ""; });

/* --------------------------------------------------------------- rendering */

function render() {
  el.pos.textContent = (state.pos > 0 ? "+" : "") + state.pos;
  const revs = state.pos / (200 * (state.usteps || 16));
  el.rev.textContent = `${revs.toFixed(2)} rev`;
  el.dir.textContent = state.moving
    ? (state.dir === "up" ? "▲ moving up" : "▼ moving down")
    : "idle";
  el.enable.checked = state.en;
  el.driver.textContent = state.driver ? "online" : "no response";
  el.driver.className = "badge " + (state.driver ? "good" : "bad");

  if (!speedDragging) {
    el.speed.value = state.sps;
    el.sps.innerHTML = `${state.sps} <small>steps/s</small>`;
  }

  el.up.classList.toggle("engaged", state.moving && state.dir === "up");
  el.down.classList.toggle("engaged", state.moving && state.dir === "down");
}

function handleMessage(msg) {
  if (!msg || typeof msg.type !== "string") return;
  if (msg.type === "state") {
    Object.assign(state, msg);
    render();
  } else if (msg.type === "hello") {
    el.ssid.textContent = msg.ssid || "stepper";
    logLine(`connected to ${msg.ssid} · fw ${msg.fw}`);
  } else if (msg.type === "err") {
    logLine(`error: ${msg.msg}`);
  }
}

/* -------------------------------------------------------------- connection */

function connect() {
  const proto = location.protocol === "https:" ? "wss" : "ws";
  setLink("", "connecting");
  ws = new WebSocket(`${proto}://${location.host}/ws`);

  ws.addEventListener("open", () => {
    connected = true;
    retryDelay = 400;
    setLink("online", "live");
    el.offline.classList.add("hidden");
    /* Sync the slider to what the controller reports. */
    send({ cmd: "speed", sps: Number(el.speed.value) });
  });

  ws.addEventListener("message", (ev) => {
    try { handleMessage(JSON.parse(ev.data)); } catch (_) {}
  });

  ws.addEventListener("close", () => {
    connected = false;
    endHold();
    stopPing();
    setLink("offline", "offline");
    el.offline.classList.remove("hidden");
    setTimeout(connect, retryDelay);
    retryDelay = Math.min(retryDelay * 2, 5000);
  });

  ws.addEventListener("error", () => { try { ws.close(); } catch (_) {} });
}

render();
connect();
