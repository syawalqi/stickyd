.pragma library

var PAPERS = [
  { id: "cream", label: "Cream", paper: "#efe6c8", header: "#e5d9b4", border: "#c8ba90", ink: "#242119", muted: "#6c6452", accent: "#7c6026" },
  { id: "sage",  label: "Sage",  paper: "#dde6d5", header: "#d0ddc5", border: "#b1c2a3", ink: "#1e261c", muted: "#586653", accent: "#3f623a" },
  { id: "slate", label: "Slate", paper: "#dce4ec", header: "#cdd8e3", border: "#aebece", ink: "#1c232b", muted: "#556270", accent: "#395a7a" },
  { id: "stone", label: "Stone", paper: "#e8e3dc", header: "#ddd6cd", border: "#c2b9ad", ink: "#25221f", muted: "#6a635b", accent: "#645649" }
];

var ORANGE_PAPER = {
  paper: "#f4dec2",
  header: "#ebd0ad",
  border: "#c98b44",
  ink: "#2b1d0e",
  muted: "#754f25",
  accent: "#a85c18"
};

var URGENT_PAPER = {
  paper: "#f3d5d5",
  header: "#eac1c1",
  border: "#b83b3b",
  ink: "#2e1212",
  muted: "#7a2c2c",
  accent: "#a82424"
};

function parseHex(hex) {
  var h = String(hex || "#000000").replace("#", "");
  return [
    parseInt(h.slice(0, 2), 16) || 0,
    parseInt(h.slice(2, 4), 16) || 0,
    parseInt(h.slice(4, 6), 16) || 0
  ];
}

function toHex2(n) {
  var v = Math.max(0, Math.min(255, Math.round(n)));
  var s = v.toString(16);
  return s.length < 2 ? "0" + s : s;
}

function lerpHex(hexA, hexB, t) {
  var a = parseHex(hexA);
  var b = parseHex(hexB);
  var k = Math.max(0, Math.min(1, t));
  return "#" +
    toHex2(a[0] + (b[0] - a[0]) * k) +
    toHex2(a[1] + (b[1] - a[1]) * k) +
    toHex2(a[2] + (b[2] - a[2]) * k);
}

function lerpPalette(pA, pB, t) {
  return {
    paper:  lerpHex(pA.paper,  pB.paper,  t),
    header: lerpHex(pA.header, pB.header, t),
    border: lerpHex(pA.border, pB.border, t),
    ink:    lerpHex(pA.ink,    pB.ink,    t),
    muted:  lerpHex(pA.muted,  pB.muted,  t),
    accent: lerpHex(pA.accent, pB.accent, t)
  };
}

function paletteForNote(paperId, deadlineAt, nowMs) {
  var base = paperById(paperId);
  if (!deadlineAt || deadlineAt <= 0) return base;
  var hoursLeft = (deadlineAt - nowMs) / 3600000;
  if (hoursLeft <= 1.0) return URGENT_PAPER;
  if (hoursLeft >= 24.0) return base;
  if (hoursLeft > 6.0) {
    return lerpPalette(base, ORANGE_PAPER, (24.0 - hoursLeft) / 18.0);
  }
  return lerpPalette(ORANGE_PAPER, URGENT_PAPER, (6.0 - hoursLeft) / 5.0);
}

function paperById(id) {
  for (var i = 0; i < PAPERS.length; i++) {
    if (PAPERS[i].id === id) return PAPERS[i];
  }
  return PAPERS[0];
}

function nextPaperId(id) {
  for (var i = 0; i < PAPERS.length; i++) {
    if (PAPERS[i].id === id) return PAPERS[(i + 1) % PAPERS.length].id;
  }
  return PAPERS[1].id;
}

var MONTHS = ["Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"];
var FULL_MONTHS = [
  "January", "February", "March", "April", "May", "June",
  "July", "August", "September", "October", "November", "December"
];

function pad2(n) {
  return n < 10 ? "0" + n : String(n);
}

function formatShortDate(ms) {
  if (!ms || ms <= 0) return "";
  var d = new Date(ms);
  return MONTHS[d.getMonth()] + " " + d.getDate();
}

function formatDateTime(ms) {
  if (!ms || ms <= 0) return "";
  var d = new Date(ms);
  return MONTHS[d.getMonth()] + " " + d.getDate() + " · " + pad2(d.getHours()) + ":" + pad2(d.getMinutes());
}

function formatMonthYear(year, month) {
  return FULL_MONTHS[month] + " " + year;
}

// Build a 42-cell Monday-first calendar grid for (year, month)
function buildCalendarCells(year, month, nowMs) {
  var first = new Date(year, month, 1);
  // JS getDay(): 0=Sun..6=Sat -> Monday-first 0=Mon..6=Sun
  var startOffset = (first.getDay() + 6) % 7;
  var startDate = new Date(year, month, 1 - startOffset);

  var today = new Date(nowMs);
  var ty = today.getFullYear();
  var tm = today.getMonth();
  var td = today.getDate();

  var cells = [];
  for (var i = 0; i < 42; i++) {
    var d = new Date(startDate.getFullYear(), startDate.getMonth(), startDate.getDate() + i);
    cells.push({
      year: d.getFullYear(),
      month: d.getMonth(),
      day: d.getDate(),
      inMonth: d.getMonth() === month,
      isToday: d.getFullYear() === ty && d.getMonth() === tm && d.getDate() === td
    });
  }
  return cells;
}

function urgencyLevel(deadlineAt, nowMs) {
  if (!deadlineAt || deadlineAt <= 0) return "none";
  var diffMs = deadlineAt - nowMs;
  if (diffMs <= 0) return "overdue";
  if (diffMs <= 60 * 60 * 1000) return "warning";
  return "normal";
}

function formatCountdown(deadlineAt, nowMs) {
  if (!deadlineAt || deadlineAt <= 0) return "";
  var diffMs = deadlineAt - nowMs;
  var overdue = diffMs <= 0;
  var absMin = Math.floor(Math.abs(diffMs) / 60000);

  if (overdue) {
    if (absMin < 1) return "OVERDUE";
    if (absMin < 60) return "OVERDUE " + absMin + "m";
    var oh = Math.floor(absMin / 60);
    var om = absMin % 60;
    if (oh < 24) return "OVERDUE " + oh + "h" + (om > 0 ? " " + om + "m" : "");
    var od = Math.floor(oh / 24);
    return "OVERDUE " + od + "d";
  }

  if (absMin < 1) return "<1m";
  if (absMin < 60) return absMin + "m";
  var h = Math.floor(absMin / 60);
  var m = absMin % 60;
  if (h < 24) return h + "h" + (m > 0 ? " " + m + "m" : "");
  var days = Math.floor(h / 24);
  var remH = h % 24;
  return days + "d" + (remH > 0 ? " " + remH + "h" : "");
}

function parseClockTime(str) {
  var m = /^\s*(\d{1,2})(?::(\d{2}))?\s*(am|pm)?\s*$/i.exec(str);
  if (!m) return null;
  var h = parseInt(m[1], 10);
  var min = m[2] !== undefined ? parseInt(m[2], 10) : 0;
  var ampm = m[3] ? m[3].toLowerCase() : "";
  if (min < 0 || min > 59) return null;
  if (ampm) {
    if (h < 1 || h > 12) return null;
    if (ampm === "pm" && h !== 12) h += 12;
    if (ampm === "am" && h === 12) h = 0;
  } else {
    if (h < 0 || h > 23) return null;
  }
  return { h: h, m: min };
}

function monthIndex(token) {
  var t = token.toLowerCase().slice(0, 3);
  for (var i = 0; i < MONTHS.length; i++) {
    if (MONTHS[i].toLowerCase() === t) return i;
  }
  return -1;
}

function parseDeadline(raw, nowMs) {
  var s = String(raw || "").trim();
  if (!s) return { ok: true, timestamp: 0 };

  var now = new Date(nowMs);

  var rel = s.replace(/^in\s+/i, "").replace(/^\+/, "").trim();
  var relRegex = /^(?:(\d+)\s*d)?\s*(?:(\d+)\s*h)?\s*(?:(\d+)\s*m)?$/i;
  var rm = relRegex.exec(rel);
  if (rm && (rm[1] || rm[2] || rm[3])) {
    var addMs =
      (rm[1] ? parseInt(rm[1], 10) * 86400000 : 0) +
      (rm[2] ? parseInt(rm[2], 10) * 3600000 : 0) +
      (rm[3] ? parseInt(rm[3], 10) * 60000 : 0);
    if (addMs > 0) return { ok: true, timestamp: nowMs + addMs };
  }

  var dayWord = /^(today|tomorrow|tmr)(?:\s+(.+))?$/i.exec(s);
  if (dayWord) {
    var d = new Date(nowMs);
    if (dayWord[1].toLowerCase() !== "today") d.setDate(d.getDate() + 1);
    if (dayWord[2]) {
      var t = parseClockTime(dayWord[2]);
      if (!t) return { ok: false, error: "Invalid time" };
      d.setHours(t.h, t.m, 0, 0);
    } else {
      d.setHours(9, 0, 0, 0);
    }
    return { ok: true, timestamp: d.getTime() };
  }

  var clock = parseClockTime(s);
  if (clock) {
    var cd = new Date(nowMs);
    cd.setHours(clock.h, clock.m, 0, 0);
    if (cd.getTime() <= nowMs) cd.setDate(cd.getDate() + 1);
    return { ok: true, timestamp: cd.getTime() };
  }

  var iso = /^(\d{4})-(\d{1,2})-(\d{1,2})(?:[ T](.+))?$/.exec(s);
  if (iso) {
    var y = parseInt(iso[1], 10);
    var mo = parseInt(iso[2], 10) - 1;
    var da = parseInt(iso[3], 10);
    var it = iso[4] ? parseClockTime(iso[4]) : { h: 9, m: 0 };
    if (!it) return { ok: false, error: "Invalid time" };
    var id = new Date(y, mo, da, it.h, it.m, 0, 0);
    if (!isNaN(id.getTime())) return { ok: true, timestamp: id.getTime() };
  }

  var mon = /^([A-Za-z]{3,9})\s+(\d{1,2})(?:\s+(.+))?$/.exec(s);
  if (mon) {
    var mi = monthIndex(mon[1]);
    if (mi >= 0) {
      var mda = parseInt(mon[2], 10);
      var mt = mon[3] ? parseClockTime(mon[3]) : { h: 9, m: 0 };
      if (!mt) return { ok: false, error: "Invalid time" };
      var md = new Date(now.getFullYear(), mi, mda, mt.h, mt.m, 0, 0);
      if (md.getTime() < nowMs - 86400000) md.setFullYear(md.getFullYear() + 1);
      if (!isNaN(md.getTime())) return { ok: true, timestamp: md.getTime() };
    }
  }

  var parsed = Date.parse(s);
  if (!isNaN(parsed)) return { ok: true, timestamp: parsed };

  return { ok: false, error: "Invalid date" };
}
