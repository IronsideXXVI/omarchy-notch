const test = require("node:test");
const assert = require("node:assert/strict");
const fs = require("node:fs");
const path = require("node:path");
const vm = require("node:vm");

// Load QML `.pragma library` JS file into Node cleanly.
function loadModel() {
  const filePath = path.join(__dirname, "..", "Model.js");
  const raw = fs.readFileSync(filePath, "utf8").replace(/^\s*\.pragma\s+library\s*\n/, "");
  const mod = { exports: {} };
  const sandbox = { module: mod, exports: mod.exports };
  vm.runInNewContext(raw, sandbox, { filename: filePath });
  return mod.exports;
}

const Model = loadModel();

test("parseStatusJson parses valid hidden state", () => {
  const payload = JSON.stringify({
    supported: true,
    monitor: "eDP-1",
    state: "hidden",
    enabled: true,
    notchHidden: true,
    inFullscreen: true,
    notchRows: 74,
    fullMode: { width: 3024, height: 1964, refreshRate: 120.0 },
    notchFreeMode: { width: 3024, height: 1890, refreshRate: 120.0 },
    activeMode: { width: 3024, height: 1890, refreshRate: 120.0 },
    logicalSize: { width: 1512, height: 945 },
    scale: 2.0,
    bitdepth: 10,
    colorManagement: "hdr",
    vrr: true
  });

  const s = Model.parseStatusJson(payload);
  assert.equal(s.pluginLoaded, true);
  assert.equal(s.supported, true);
  assert.equal(s.enabled, true);
  assert.equal(s.notchHidden, true);
  assert.equal(s.inFullscreen, true);
  assert.equal(s.monitor, "eDP-1");
  assert.equal(s.notchRows, 74);
  assert.equal(s.activeWidth, 3024);
  assert.equal(s.activeHeight, 1890);
  assert.equal(s.logicalWidth, 1512);
  assert.equal(s.logicalHeight, 945);
  assert.equal(s.bitdepth, 10);
  assert.equal(s.colorManagement, "hdr");
  assert.equal(s.vrr, true);
});

test("parseStatusJson handles unsupported hardware cleanly", () => {
  const s = Model.parseStatusJson(JSON.stringify({
    supported: false,
    reason: "no_notched_apple_panel",
    notchHidden: false
  }));
  assert.equal(s.pluginLoaded, true);
  assert.equal(s.supported, false);
  assert.equal(s.notchHidden, false);
  assert.equal(s.reason, "no_notched_apple_panel");
});

test("parseStatusJson handles unloaded plugin and malformed responses", () => {
  for (const input of ["", "unknown request", "{bad json", "[]", "null"]) {
    const s = Model.parseStatusJson(input);
    assert.equal(s.pluginLoaded, false);
    assert.equal(s.supported, false);
    assert.equal(s.notchHidden, false);
  }

  // Oversized payload is rejected safely
  const huge = "{" + " ".repeat(20000) + "}";
  assert.equal(Model.parseStatusJson(huge).pluginLoaded, false);
});

test("sanitizePlainText neutralizes HTML/QML AutoText markup payloads", () => {
  const tracker = '<img src="https://example.invalid/tracker"> <b>alert</b>';
  const safe = Model.sanitizePlainText(tracker);
  assert.equal(safe.includes("<"), false);
  assert.equal(safe.includes(">"), false);

  const multiline = "line1\n\t<a href=\"http://evil\">click</a>\u0000\r\nline2";
  const safeMulti = Model.sanitizePlainText(multiline);
  assert.equal(safeMulti.includes("<"), false);
  assert.equal(safeMulti.includes(">"), false);
  assert.equal(safeMulti.includes("\n"), false);
  assert.equal(safeMulti.includes("\u0000"), false);

  const longText = "x".repeat(500);
  assert.equal(Model.sanitizePlainText(longText, 40).length, 40);
});

test("parseStatusJson sanitizes untrusted monitor and colorManagement fields", () => {
  const malicious = JSON.stringify({
    supported: true,
    monitor: '<img src="https://evil.invalid/x">eDP-1',
    state: "shown",
    notchHidden: false,
    notchRows: 74,
    activeMode: { width: 3024, height: 1964, refreshRate: 120 },
    logicalSize: { width: 1512, height: 982 },
    colorManagement: '<b>hdr</b>'
  });

  const s = Model.parseStatusJson(malicious);
  assert.equal(s.monitor.includes("<"), false);
  assert.equal(s.monitor.includes(">"), false);
  assert.equal(s.colorManagement.includes("<"), false);
  assert.equal(s.colorManagement.includes(">"), false);
});

test("buildOsdPayload neutralizes markup in icon and message", () => {
  const raw = Model.buildOsdPayload("<b>", '<img src="https://evil.invalid">Notch hidden', 1000);
  const obj = JSON.parse(raw);
  assert.equal(obj.icon.includes("<"), false);
  assert.equal(obj.message.includes("<"), false);
  assert.equal(obj.message.includes(">"), false);
  assert.equal(obj.duration, 1000);
  assert.equal(obj.value, undefined);
});

test("iconForState and formatting helpers return expected strings", () => {
  assert.equal(Model.iconForState(false, true, true), Model.ICON_FULL);
  assert.equal(Model.iconForState(true, true, true), Model.ICON_NOTCH_FREE);
  assert.equal(Model.iconForState(false, false, true), Model.ICON_UNSUPPORTED);
  assert.equal(Model.iconForState(true, true, false), Model.ICON_UNSUPPORTED);

  assert.equal(Model.formatResolution(3024, 1890), "3024×1890");
  assert.equal(Model.formatRefreshAndColor(120, 10, "hdr"), "120 Hz · 10-bit HDR");
  assert.equal(Model.formatRefreshAndColor(60, 8, "dp3"), "60 Hz · 8-bit Display P3");
});
