import QtQuick
import Quickshell
import Quickshell.Io
import Quickshell.Wayland
import qs.Commons
import qs.Ui
import "DeadlineModel.js" as DeadlineModel

Item {
  id: root

  readonly property string home: Quickshell.env("HOME")
  readonly property string statePath: home + "/.local/state/omarchy/sticky-notes.json"

  property bool loaded: false
  property bool notesVisible: true
  property double nowMs: Date.now()
  property var noteIds: []
  property var noteObjects: ({})
  property int stateRevision: 0

  // Strictly split IDs per layer so each note is instantiated ONCE (never duplicated!)
  readonly property var unpinnedIds: {
    var _r = stateRevision
    var out = []
    for (var i = 0; i < noteIds.length; i++) {
      var n = noteObjects[noteIds[i]]
      if (n && !n.pinned) out.push(noteIds[i])
    }
    return out
  }

  readonly property var pinnedIds: {
    var _r = stateRevision
    var out = []
    for (var i = 0; i < noteIds.length; i++) {
      var n = noteObjects[noteIds[i]]
      if (n && n.pinned) out.push(noteIds[i])
    }
    return out
  }

  Component {
    id: noteObjComp
    QtObject {
      property string noteId: ""
      property string text: ""
      property double createdAt: 0
      property double deadlineAt: 0
      property real x: 48
      property real y: 64
      property real w: 270
      property real h: 210
      property bool pinned: false
      property bool pickingDeadline: false
      property string paper: "cream"
      property int lastPingStage: 0
      property double lastOverduePingAt: 0
      onPinnedChanged: root.stateRevision += 1
    }
  }

  FileView {
    id: stateFile
    path: root.statePath
    watchChanges: false
    atomicWrites: true
    printErrors: false
    onLoaded: root.loadFromRaw(text())
    onLoadFailed: root.loadFromRaw("")
  }

  Timer {
    id: saveTimer
    interval: 400
    repeat: false
    onTriggered: root.flushState()
  }

  Timer {
    id: clockTimer
    interval: 30000
    repeat: true
    running: true
    onTriggered: root.tickDeadlines()
  }

  function scheduleSave() {
    if (!root.loaded) return
    saveTimer.restart()
  }

  function flushState() {
    var arr = []
    for (var i = 0; i < root.noteIds.length; i++) {
      var n = root.noteObjects[root.noteIds[i]]
      if (!n) continue
      arr.push({
        id: n.noteId,
        text: n.text,
        createdAt: n.createdAt,
        deadlineAt: n.deadlineAt,
        x: Math.round(n.x),
        y: Math.round(n.y),
        width: Math.round(n.w),
        height: Math.round(n.h),
        pinned: Boolean(n.pinned),
        paper: n.paper,
        lastPingStage: n.lastPingStage,
        lastOverduePingAt: n.lastOverduePingAt
      })
    }
    stateFile.setText(JSON.stringify({ version: 1, visible: root.notesVisible, notes: arr }, null, 2) + "\n")
  }

  function clearAllNotes() {
    var oldMap = root.noteObjects
    root.noteIds = []
    root.noteObjects = ({})
    root.stateRevision += 1
    for (var k in oldMap) {
      if (oldMap[k]) oldMap[k].destroy()
    }
  }

  function createNoteObject(props) {
    var now = Date.now()
    var count = root.noteIds.length
    var offset = (count % 6) * 28
    var id = props && props.noteId ? String(props.noteId) : ("note-" + now + "-" + Math.floor(Math.random() * 100000))
    return noteObjComp.createObject(root, {
      noteId: id,
      text: props && props.text !== undefined ? String(props.text) : "",
      createdAt: props && props.createdAt ? Number(props.createdAt) : now,
      deadlineAt: props && props.deadlineAt ? Number(props.deadlineAt) : 0,
      x: props && props.x !== undefined ? Number(props.x) : (48 + offset),
      y: props && props.y !== undefined ? Number(props.y) : (64 + offset),
      w: Math.max(210, props && props.w ? Number(props.w) : 270),
      h: Math.max(150, props && props.h ? Number(props.h) : 210),
      pinned: Boolean(props && props.pinned),
      paper: props && props.paper ? String(props.paper) : "cream",
      lastPingStage: props && props.lastPingStage ? Number(props.lastPingStage) : 0,
      lastOverduePingAt: props && props.lastOverduePingAt ? Number(props.lastOverduePingAt) : 0
    })
  }

  function loadFromRaw(raw) {
    clearAllNotes()
    var parsed = null
    if (raw && String(raw).trim() !== "") {
      try { parsed = JSON.parse(raw) } catch (e) { parsed = null }
    }

    var ids = []
    var map = ({})
    if (parsed && Array.isArray(parsed.notes)) {
      root.notesVisible = parsed.visible !== undefined ? Boolean(parsed.visible) : true
      for (var i = 0; i < parsed.notes.length; i++) {
        var n = parsed.notes[i]
        var obj = createNoteObject({
          noteId: String(n.id || ("note-" + i)),
          text: String(n.text || ""),
          createdAt: Number(n.createdAt || Date.now()),
          deadlineAt: Number(n.deadlineAt || 0),
          x: n.x !== undefined ? Number(n.x) : (48 + i * 28),
          y: n.y !== undefined ? Number(n.y) : (64 + i * 28),
          w: Number(n.width || 270),
          h: Number(n.height || 210),
          pinned: Boolean(n.pinned),
          paper: String(n.paper || "cream"),
          lastPingStage: Number(n.lastPingStage || 0),
          lastOverduePingAt: Number(n.lastOverduePingAt || 0)
        })
        ids.push(obj.noteId)
        map[obj.noteId] = obj
      }
    } else {
      root.notesVisible = true
      var welcome = createNoteObject({ text: "Welcome to Sticky Notes!", paper: "cream" })
      ids.push(welcome.noteId)
      map[welcome.noteId] = welcome
    }

    root.noteObjects = map
    root.noteIds = ids
    root.stateRevision += 1
    root.loaded = true
    if (!parsed) root.flushState()
    root.tickDeadlines()
  }

  function addNote(initialText) {
    var baseX = 48, baseY = 64, nextPaper = "cream"
    if (root.noteIds.length > 0) {
      var last = root.noteObjects[root.noteIds[root.noteIds.length - 1]]
      if (last) {
        baseX = Math.min(960, last.x + 32)
        baseY = Math.min(540, last.y + 32)
        nextPaper = DeadlineModel.nextPaperId(last.paper)
      }
    }
    var obj = createNoteObject({ text: initialText || "", x: baseX, y: baseY, paper: nextPaper })
    var map = root.noteObjects
    map[obj.noteId] = obj
    root.noteObjects = map
    root.noteIds = root.noteIds.concat([obj.noteId])
    root.stateRevision += 1
    root.notesVisible = true
    root.scheduleSave()
  }

  function deleteNote(noteId) {
    var idx = root.noteIds.indexOf(noteId)
    if (idx < 0) return
    var nextIds = root.noteIds.slice(0, idx).concat(root.noteIds.slice(idx + 1))
    var obj = root.noteObjects[noteId]
    var map = root.noteObjects
    delete map[noteId]
    root.noteIds = nextIds
    root.noteObjects = map
    root.stateRevision += 1
    if (obj) obj.destroy()
    root.scheduleSave()
  }

  function updateDeadline(noteId, timestamp) {
    var n = root.noteObjects[noteId]
    if (!n) return
    n.deadlineAt = timestamp
    n.lastPingStage = 0
    n.lastOverduePingAt = 0
    root.scheduleSave()
    root.tickDeadlines()
  }

  function snoozeNote(noteId, minutes) {
    var n = root.noteObjects[noteId]
    if (!n) return
    var now = Date.now()
    n.deadlineAt = Math.max(now, n.deadlineAt || now) + minutes * 60000
    n.lastPingStage = 0
    n.lastOverduePingAt = 0
    root.nowMs = now
    root.scheduleSave()
    root.tickDeadlines()
  }

  function sendCriticalPing(noteText, countdownLabel, overdue) {
    var firstLine = String(noteText || "").trim().split("\n")[0] || "Untitled sticky note"
    if (firstLine.length > 90) firstLine = firstLine.slice(0, 87) + "..."
    Quickshell.execDetached([
      "notify-send", "-u", "critical", "-a", "Sticky Notes",
      overdue ? "STICKY NOTE OVERDUE" : "Sticky Note Deadline Near",
      firstLine + "\n" + countdownLabel
    ])
  }

  function tickDeadlines() {
    var now = Date.now()
    root.nowMs = now
    var changed = false
    for (var i = 0; i < root.noteIds.length; i++) {
      var n = root.noteObjects[root.noteIds[i]]
      if (!n || !n.deadlineAt || n.deadlineAt <= 0) continue
      var diffMs = n.deadlineAt - now
      var level = DeadlineModel.urgencyLevel(n.deadlineAt, now)
      if (level === "warning" || level === "overdue") {
        if (!root.notesVisible) { root.notesVisible = true; changed = true }
        var countdown = DeadlineModel.formatCountdown(n.deadlineAt, now)
        if (level === "overdue") {
          if (!n.pinned) { n.pinned = true; changed = true }
          if (n.lastPingStage < 3 || (now - n.lastOverduePingAt) >= 15 * 60 * 1000) {
            n.lastPingStage = 3
            n.lastOverduePingAt = now
            root.sendCriticalPing(n.text, countdown, true)
            changed = true
          }
        } else if (diffMs <= 15 * 60 * 1000) {
          if (n.lastPingStage < 2) {
            if (!n.pinned) n.pinned = true
            n.lastPingStage = 2
            root.sendCriticalPing(n.text, countdown, false)
            changed = true
          }
        } else if (n.lastPingStage < 1) {
          if (!n.pinned) n.pinned = true
          n.lastPingStage = 1
          root.sendCriticalPing(n.text, countdown, false)
          changed = true
        }
      }
    }
    if (changed) root.scheduleSave()
  }

  IpcHandler {
    target: "sticky-notes"
    function toggle(): string {
      if (!root.notesVisible) {
        if (root.noteIds.length === 0) root.addNote("")
        root.notesVisible = true
      } else {
        root.notesVisible = false
      }
      root.scheduleSave()
      return root.notesVisible ? "shown" : "hidden"
    }
    function add(): string { root.addNote(""); return "ok" }
    function status(): string {
      return JSON.stringify({
        visible: root.notesVisible,
        count: root.noteIds.length,
        pinned: root.pinnedIds.length,
        unpinned: root.unpinnedIds.length
      })
    }
  }

  // Layer 1 (Bottom): Desktop notes ONLY
  Variants {
    model: Quickshell.screens

    PanelWindow {
      id: desktopWin
      required property var modelData
      screen: modelData
      visible: root.notesVisible && root.unpinnedIds.length > 0

      anchors { top: true; bottom: true; left: true; right: true }
      color: "transparent"
      WlrLayershell.namespace: "galih-sticky-notes-desktop"
      WlrLayershell.layer: WlrLayer.Bottom
      WlrLayershell.keyboardFocus: WlrKeyboardFocus.OnDemand
      exclusionMode: ExclusionMode.Ignore

      mask: Region { regions: desktopMaskInst.maskList }

      Instantiator {
        id: desktopMaskInst
        model: root.unpinnedIds
        property var maskList: []
        delegate: Region {
          readonly property var n: root.noteObjects[modelData]
          readonly property int ew: n ? Math.max(n.pickingDeadline ? 260 : 210, Math.round(n.w)) : 0
          readonly property int eh: n ? Math.max(n.pickingDeadline ? 325 : 150, Math.round(n.h)) : 0
          x: n ? Math.min(Math.round(n.x), Math.max(0, desktopWin.width - ew)) : 0
          y: n ? (n.pickingDeadline ? Math.min(Math.round(n.y), Math.max(28, desktopWin.height - eh - 8)) : Math.round(n.y)) : 0
          width: ew
          height: eh
        }
        onObjectAdded: function(idx, obj) { maskList = maskList.concat([obj]) }
        onObjectRemoved: function(idx, obj) { maskList = maskList.filter(function(r) { return r !== obj }) }
      }

      Repeater {
        model: root.unpinnedIds
        delegate: StickyCard {
          required property string modelData
          note: root.noteObjects[modelData]
          nowMs: root.nowMs
          boundsWidth: desktopWin.width
          boundsHeight: desktopWin.height
          onChanged: root.scheduleSave()
          onAddRequested: root.addNote("")
          onDeleteRequested: function(id) { root.deleteNote(id) }
          onSnoozeRequested: function(id, mins) { root.snoozeNote(id, mins) }
          onDeadlineUpdated: function(id, ts) { root.updateDeadline(id, ts) }
        }
      }
    }
  }

  // Layer 3 (Overlay): Pinned notes ONLY
  Variants {
    model: Quickshell.screens

    PanelWindow {
      id: overlayWin
      required property var modelData
      screen: modelData
      visible: root.notesVisible && root.pinnedIds.length > 0

      anchors { top: true; bottom: true; left: true; right: true }
      color: "transparent"
      WlrLayershell.namespace: "galih-sticky-notes-overlay"
      WlrLayershell.layer: WlrLayer.Overlay
      WlrLayershell.keyboardFocus: WlrKeyboardFocus.OnDemand
      exclusionMode: ExclusionMode.Ignore

      mask: Region { regions: overlayMaskInst.maskList }

      Instantiator {
        id: overlayMaskInst
        model: root.pinnedIds
        property var maskList: []
        delegate: Region {
          readonly property var n: root.noteObjects[modelData]
          readonly property int ew: n ? Math.max(n.pickingDeadline ? 260 : 210, Math.round(n.w)) : 0
          readonly property int eh: n ? Math.max(n.pickingDeadline ? 325 : 150, Math.round(n.h)) : 0
          x: n ? Math.min(Math.round(n.x), Math.max(0, overlayWin.width - ew)) : 0
          y: n ? (n.pickingDeadline ? Math.min(Math.round(n.y), Math.max(28, overlayWin.height - eh - 8)) : Math.round(n.y)) : 0
          width: ew
          height: eh
        }
        onObjectAdded: function(idx, obj) { maskList = maskList.concat([obj]) }
        onObjectRemoved: function(idx, obj) { maskList = maskList.filter(function(r) { return r !== obj }) }
      }

      Repeater {
        model: root.pinnedIds
        delegate: StickyCard {
          required property string modelData
          note: root.noteObjects[modelData]
          nowMs: root.nowMs
          boundsWidth: overlayWin.width
          boundsHeight: overlayWin.height
          onChanged: root.scheduleSave()
          onAddRequested: root.addNote("")
          onDeleteRequested: function(id) { root.deleteNote(id) }
          onSnoozeRequested: function(id, mins) { root.snoozeNote(id, mins) }
          onDeadlineUpdated: function(id, ts) { root.updateDeadline(id, ts) }
        }
      }
    }
  }
}
