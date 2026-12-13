// Page served by the node itself. Plain JS, no libraries: it has to fit in
// flash and work with no internet access.

"use strict";

const SVG_NS = "http://www.w3.org/2000/svg";
let status = null;
let history = [];
let settingsLoaded = false;

// ---------- small helpers ----------

const $ = (id) => document.getElementById(id);
const isNum = (v) => typeof v === "number" && isFinite(v);

function clockTime(ms) {
  return new Date(ms).toLocaleTimeString([], { hour: "2-digit", minute: "2-digit", hour12: false });
}

function sampleTime(s) {
  return clockTime(s.t);
}

function el(tag, attrs = {}, parent) {
  const node = document.createElementNS(SVG_NS, tag);
  for (const [k, v] of Object.entries(attrs)) node.setAttribute(k, v);
  if (parent) parent.appendChild(node);
  return node;
}

function esc(text) {
  return String(text ?? "").replace(/[&<>"]/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;" }[c]));
}

// "nice" axis steps: 1, 2, 2.5, 5 x 10^n
function niceTicks(lo, hi, count = 5) {
  if (lo === hi) { lo -= 1; hi += 1; }
  const raw = (hi - lo) / count;
  const mag = Math.pow(10, Math.floor(Math.log10(raw)));
  const step = [1, 2, 2.5, 5, 10].map((m) => m * mag).find((s) => s >= raw);
  const start = Math.floor(lo / step) * step;
  const ticks = [];
  for (let v = start; v <= hi + step * 0.001; v += step) ticks.push(+v.toFixed(10));
  if (ticks[ticks.length - 1] < hi) ticks.push(+(ticks[ticks.length - 1] + step).toFixed(10));
  return ticks;
}

// ---------- line chart ----------
// One y-axis per chart, always. Gaps (null) break the line instead of being drawn as zero.

function lineChart(box, opts) {
  const { data, series, format, limits = [], endLabels = false, minSpan = 0, unit = "" } = opts;
  box.innerHTML = "";
  const W = box.clientWidth, H = box.clientHeight;
  const m = { l: 46, r: endLabels ? 92 : 16, t: 10, b: 24 };
  const svg = el("svg", { viewBox: `0 0 ${W} ${H}`, role: "img", "aria-label": opts.title || "" }, box);

  if (data.length < 2) {
    el("text", { x: W / 2, y: H / 2, "text-anchor": "middle", class: "empty" }, svg).textContent = "Waiting for data…";
    return;
  }

  let lo = Infinity, hi = -Infinity;
  for (const d of data) for (const s of series) {
    const v = d[s.key];
    if (isNum(v)) { lo = Math.min(lo, v); hi = Math.max(hi, v); }
  }
  for (const l of limits) { lo = Math.min(lo, l.value); hi = Math.max(hi, l.value); }
  if (opts.includeZero) { lo = Math.min(lo, 0); hi = Math.max(hi, 0); }
  if (hi - lo < minSpan) { const mid = (hi + lo) / 2; lo = mid - minSpan / 2; hi = mid + minSpan / 2; }
  const ticks = niceTicks(lo, hi, 4);
  lo = ticks[0]; hi = ticks[ticks.length - 1];

  const t0 = data[0].t, t1 = data[data.length - 1].t;
  const x = (t) => m.l + ((t - t0) / Math.max(1, t1 - t0)) * (W - m.l - m.r);
  const y = (v) => m.t + (1 - (v - lo) / (hi - lo)) * (H - m.t - m.b);

  for (const v of ticks) {
    el("line", { x1: m.l, x2: W - m.r, y1: y(v), y2: y(v), class: v === 0 ? "zero" : "gridline" }, svg);
    el("text", { x: m.l - 8, y: y(v) + 3.5, "text-anchor": "end", class: "tick" }, svg).textContent = format(v);
  }

  // x labels: about one every 110 px
  const nx = Math.max(2, Math.floor((W - m.l - m.r) / 110));
  for (let i = 0; i <= nx; i++) {
    const d = data[Math.round((i / nx) * (data.length - 1))];
    const anchor = i === 0 ? "start" : i === nx ? "end" : "middle";
    el("text", { x: x(d.t), y: H - 6, "text-anchor": anchor, class: "tick" }, svg).textContent = sampleTime(d);
  }

  for (const l of limits) {
    el("line", { x1: m.l, x2: W - m.r, y1: y(l.value), y2: y(l.value), class: "limit" }, svg);
    el("text", { x: W - m.r - 4, y: y(l.value) - 4, "text-anchor": "end", class: "limit-label" }, svg).textContent = l.label;
  }

  for (const s of series) {
    let d = "", pen = false;
    for (const p of data) {
      const v = p[s.key];
      if (!isNum(v)) { pen = false; continue; }
      d += (pen ? "L" : "M") + x(p.t).toFixed(1) + "," + y(v).toFixed(1);
      pen = true;
    }
    el("path", { d, class: "series", style: `stroke:${s.color}` }, svg);
  }

  // direct labels at the right end, pushed apart so they never overlap
  if (endLabels) {
    const last = data[data.length - 1];
    const labels = series
      .filter((s) => isNum(last[s.key]))
      .map((s) => ({ s, y: y(last[s.key]) }))
      .sort((a, b) => a.y - b.y);
    for (let i = 1; i < labels.length; i++) labels[i].y = Math.max(labels[i].y, labels[i - 1].y + 15);
    for (const lb of labels) {
      el("text", { x: W - m.r + 8, y: lb.y + 4, class: "end-label" }, svg).textContent =
        `${lb.s.label} ${format(last[lb.s.key], true)}`;
    }
  }

  // hover layer: crosshair, dots and a tooltip
  const cross = el("line", { y1: m.t, y2: H - m.b, class: "cross", visibility: "hidden" }, svg);
  const dots = series.map((s) => el("circle", { r: 4.5, class: "dot", style: `fill:${s.color}`, visibility: "hidden" }, svg));
  const hit = el("rect", { x: m.l, y: 0, width: W - m.l - m.r, height: H, fill: "transparent" }, svg);
  const tip = $("tooltip");

  hit.addEventListener("mousemove", (ev) => {
    const r = svg.getBoundingClientRect();
    const px = ((ev.clientX - r.left) / r.width) * W;
    const t = t0 + ((px - m.l) / (W - m.l - m.r)) * (t1 - t0);
    let best = 0;
    for (let i = 1; i < data.length; i++) if (Math.abs(data[i].t - t) < Math.abs(data[best].t - t)) best = i;
    const d = data[best];
    cross.setAttribute("x1", x(d.t)); cross.setAttribute("x2", x(d.t));
    cross.setAttribute("visibility", "visible");
    let rows = "";
    series.forEach((s, i) => {
      const v = d[s.key];
      if (isNum(v)) {
        dots[i].setAttribute("cx", x(d.t)); dots[i].setAttribute("cy", y(v));
        dots[i].setAttribute("visibility", "visible");
      } else dots[i].setAttribute("visibility", "hidden");
      rows += `<div class="row"><i style="background:${s.color}"></i>${esc(s.label)}<b>${isNum(v) ? format(v, true) : "no data"}</b></div>`;
    });
    tip.innerHTML = `<div class="t">${sampleTime(d)}</div>${rows}`;
    tip.hidden = false;
    const tx = ev.clientX + 16 + tip.offsetWidth > window.innerWidth ? ev.clientX - tip.offsetWidth - 16 : ev.clientX + 16;
    tip.style.left = tx + "px";
    tip.style.top = ev.clientY - 20 + "px";
  });
  hit.addEventListener("mouseleave", () => {
    tip.hidden = true;
    cross.setAttribute("visibility", "hidden");
    dots.forEach((d) => d.setAttribute("visibility", "hidden"));
  });
}

// ---------- overview ----------

function duration(s) {
  if (!isNum(s)) return "–";
  const d = Math.floor(s / 86400), h = Math.floor(s / 3600) % 24, m = Math.floor(s / 60) % 60;
  return d ? `${d}d ${h}h` : `${h}h ${String(m).padStart(2, "0")}m`;
}

function signal(rssi) {
  if (!isNum(rssi) || rssi === 0) return "–";
  return rssi >= -60 ? "strong" : rssi >= -72 ? "good" : rssi >= -82 ? "weak" : "poor";
}

function tile(label, value, unit, note) {
  return `<div class="tile"><span class="label">${label}</span>` +
    `<span class="value">${value}${unit ? `<small>${unit}</small>` : ""}</span><span class="note">${note || ""}</span></div>`;
}

function renderOverview() {
  const s = status, r = s.reading || {};
  $("tiles").innerHTML = [
    tile("Temperature", isNum(r.temp) ? r.temp.toFixed(1) : "–", "°C", s.sensor_ok ? "SHT3x" : "sensor not responding"),
    tile("Humidity", isNum(r.rh) ? r.rh.toFixed(0) : "–", "%", "relative"),
    tile("Analog input", isNum(r.analog_mv) ? (r.analog_mv / 1000).toFixed(3) : "–", "V", "GPIO34"),
    tile("Wi-Fi signal", isNum(r.rssi) && r.rssi ? r.rssi : "–", "dBm", signal(r.rssi)),
    tile("Published", s.published ?? "–", "", s.outbox ? `${s.outbox} waiting in outbox` : "outbox empty"),
    tile("Uptime", duration(s.uptime), "", `every ${s.interval_s} s`),
  ].join("");

  const yes = (v, a, b) => `<dd class="${v ? "good" : "bad"}">${v ? a : b}</dd>`;
  $("conn").innerHTML =
    `<dt>Wi-Fi</dt>${yes(s.wifi, esc(s.ssid), s.ap_mode ? "setup mode" : "not connected")}` +
    `<dt>IP address</dt><dd>${esc(s.ip || "–")}</dd>` +
    `<dt>MQTT broker</dt>${yes(s.mqtt, "connected", "not connected")}` +
    `<dt>Broker URI</dt><dd>${esc(s.broker)}</dd>` +
    `<dt>Connects</dt><dd>${s.mqtt_connects}</dd>` +
    `<dt>Dropped</dt><dd>${s.dropped}</dd>` +
    `<dt>Sensor errors</dt><dd>${s.sensor_errors}</dd>` +
    `<dt>Last error</dt><dd>${esc(s.last_error || "none")}</dd>`;

  $("sys").innerHTML =
    `<dt>Firmware</dt><dd>${esc(s.fw)}</dd>` +
    `<dt>Free heap</dt><dd>${(s.heap / 1024).toFixed(0)} kB</dd>` +
    `<dt>Lowest free heap</dt><dd>${(s.heap_min / 1024).toFixed(0)} kB</dd>` +
    `<dt>Node ID</dt><dd>${esc(s.node_id)}</dd>`;

  lineChart($("chart-temp"), { title: "Temperature", data: history, minSpan: 1,
    series: [{ key: "temp", label: "Temperature", color: "var(--s1)" }],
    format: (v, long) => (long ? v.toFixed(2) + " °C" : v.toFixed(1)) });
  lineChart($("chart-rh"), { title: "Relative humidity", data: history, minSpan: 4,
    series: [{ key: "rh", label: "Humidity", color: "var(--s3)" }],
    format: (v, long) => (long ? v.toFixed(1) + " %" : v.toFixed(0)) });
}

function renderHeader() {
  const s = status;
  $("node-id").textContent = s.node_id;
  $("subtitle").textContent = `ESP32 · firmware ${s.fw} · ${s.ip || "no IP"}`;
  const pill = $("mqtt-pill");
  pill.className = "pill " + (s.mqtt ? "ok" : "bad");
  pill.querySelector("span").textContent = s.mqtt ? "MQTT connected" : s.ap_mode ? "Setup mode" : "MQTT offline";
  const b = $("banner");
  b.hidden = !s.ap_mode;
  b.textContent = "Setup mode: no Wi-Fi configured yet. Enter your network under Settings.";
  $("fw-info").innerHTML = `<dt>Running</dt><dd>${esc(s.fw)}</dd><dt>Node</dt><dd>${esc(s.node_id)}</dd>`;
}

async function refresh() {
  try {
    status = await (await fetch("/api/status")).json();
    // history comes as [uptime, temp, rh, mV]; turn uptime into wall-clock time
    const rows = await (await fetch("/api/history")).json();
    const now = Date.now();
    history = rows.map(([up, temp, rh, mv]) => ({ t: now - (status.uptime - up) * 1000, temp, rh, mv }));
    renderHeader();
    renderOverview();
    if (!settingsLoaded) loadSettings();
  } catch (e) {
    $("mqtt-pill").className = "pill bad";
    $("mqtt-pill").querySelector("span").textContent = "Node not reachable";
  }
}

// ---------- settings ----------

async function loadSettings() {
  const c = await (await fetch("/api/config")).json();
  const f = $("settings");
  for (const k of ["wifi_ssid", "mqtt_uri", "mqtt_user", "base_topic", "interval_s", "sleep_s"]) f[k].value = c[k];
  f.ha_discovery.checked = c.ha_discovery;
  f.wifi_pass.placeholder = c.wifi_pass_set ? "unchanged" : "not set";
  f.mqtt_pass.placeholder = c.mqtt_pass_set ? "unchanged" : "not set";
  settingsLoaded = true;
}

function message(id, ok, text) {
  const el = $(id);
  el.className = "form-msg " + (ok ? "ok" : "err");
  el.textContent = text;
}

$("settings").addEventListener("submit", async (e) => {
  e.preventDefault();
  const f = e.currentTarget;
  const body = {
    wifi_ssid: f.wifi_ssid.value, wifi_pass: f.wifi_pass.value,
    mqtt_uri: f.mqtt_uri.value, mqtt_user: f.mqtt_user.value, mqtt_pass: f.mqtt_pass.value,
    base_topic: f.base_topic.value, interval_s: +f.interval_s.value, sleep_s: +f.sleep_s.value,
    ha_discovery: f.ha_discovery.checked,
  };
  const r = await fetch("/api/config", { method: "POST", body: JSON.stringify(body) });
  const res = await r.json();
  message("settings-msg", res.ok, res.ok ? "Saved. The node is restarting…" : `Not saved: ${res.error}`);
});

// ---------- firmware ----------

$("ota").addEventListener("submit", (e) => {
  e.preventDefault();
  const file = e.currentTarget.bin.files[0];
  if (!file) return;
  const bar = e.currentTarget.querySelector(".progress");
  bar.hidden = false;
  const data = new FormData();
  data.append("bin", file);
  const xhr = new XMLHttpRequest();   // fetch has no upload progress
  xhr.upload.onprogress = (p) => { bar.firstElementChild.style.width = `${(100 * p.loaded) / p.total}%`; };
  xhr.onload = () => {
    const res = JSON.parse(xhr.responseText || "{}");
    message("ota-msg", res.ok, res.ok ? "Update written. Restarting…" : `Update failed: ${res.error}`);
  };
  xhr.onerror = () => message("ota-msg", false, "Upload interrupted");
  xhr.open("POST", "/api/ota");
  xhr.send(data);
});

$("identify").addEventListener("click", () => fetch("/api/identify", { method: "POST" }));
$("restart").addEventListener("click", () => fetch("/api/restart", { method: "POST" }));

// ---------- tabs, theme ----------

document.querySelectorAll(".tabs button").forEach((b) =>
  b.addEventListener("click", () => {
    document.querySelectorAll(".tabs button").forEach((x) => x.setAttribute("aria-selected", x === b));
    for (const t of ["overview", "settings", "firmware"]) $(`tab-${t}`).hidden = t !== b.dataset.tab;
    if (b.dataset.tab === "overview" && status) renderOverview();
  }));

const params = new URLSearchParams(location.search);
const saved = localStorage.getItem("theme");
const prefersDark = window.matchMedia("(prefers-color-scheme: dark)").matches;
document.documentElement.dataset.theme = params.get("theme") || saved || (prefersDark ? "dark" : "light");
$("theme").addEventListener("click", () => {
  const next = document.documentElement.dataset.theme === "dark" ? "light" : "dark";
  document.documentElement.dataset.theme = next;
  localStorage.setItem("theme", next);
  if (status) renderOverview();
});
if (params.get("tab")) document.querySelector(`[data-tab="${params.get("tab")}"]`)?.click();

window.addEventListener("resize", () => status && renderOverview());
refresh();
setInterval(refresh, 5000);
