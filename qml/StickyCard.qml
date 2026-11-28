import QtQuick
import qs.Commons
import "DeadlineModel.js" as DeadlineModel

Rectangle {
  id: card

  required property var note
  required property double nowMs
  required property real boundsWidth
  required property real boundsHeight

  signal changed()
  signal addRequested()
  signal deleteRequested(string noteId)
  signal snoozeRequested(string noteId, int minutes)
  signal deadlineUpdated(string noteId, double timestamp)

  readonly property string urgency: note ? DeadlineModel.urgencyLevel(note.deadlineAt, nowMs) : "none"
  readonly property bool isWarning: urgency === "warning"
  readonly property bool isOverdue: urgency === "overdue"
  readonly property bool isUrgent: isWarning || isOverdue

  readonly property var palette: DeadlineModel.paletteForNote(
    note ? note.paper : "cream",
    note ? note.deadlineAt : 0,
    nowMs
  )

  property bool editing: false
  property bool pickingDeadline: false
  onPickingDeadlineChanged: if (note) note.pickingDeadline = pickingDeadline

  readonly property real effectiveWidth: note ? Math.max(pickingDeadline ? 260 : 210, Math.round(note.w)) : 270
  readonly property real effectiveHeight: note ? Math.max(pickingDeadline ? 325 : 150, Math.round(note.h)) : 210

  x: note ? Math.min(Math.round(note.x), Math.max(0, boundsWidth - effectiveWidth)) : 48
  y: note ? (pickingDeadline
      ? Math.min(Math.round(note.y), Math.max(28, boundsHeight - effectiveHeight - 8))
      : Math.round(note.y)) : 64
  width: effectiveWidth
  height: effectiveHeight
  clip: true

  radius: 3
  color: card.palette.paper
  border.width: card.isUrgent ? 2 : 1
  border.color: card.palette.border

  // Matte adhesive top band & drag handle
  Rectangle {
    id: header
    anchors {
      top: parent.top
      left: parent.left
      right: parent.right
      margins: card.border.width
    }
    height: 28
    color: card.palette.header

    Rectangle {
      anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
      height: 1
      color: Util.alpha(card.palette.border, 0.7)
    }

    MouseArea {
      anchors.fill: parent
      cursorShape: pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
      property real pressX: 0
      property real pressY: 0
      onPressed: function(mouse) {
        pressX = mouse.x
        pressY = mouse.y
        card.editing = false
      }
      onReleased: card.changed()
      onPositionChanged: function(mouse) {
        if (!pressed || !card.note) return
        var maxX = Math.max(0, card.boundsWidth - card.effectiveWidth)
        var maxY = Math.max(28, card.boundsHeight - card.effectiveHeight)
        card.note.x = Math.max(0, Math.min(maxX, card.note.x + (mouse.x - pressX)))
        card.note.y = Math.max(28, Math.min(maxY, card.note.y + (mouse.y - pressY)))
      }
    }

    // Left: paper swatch + created date
    Row {
      anchors { left: parent.left; leftMargin: 8; verticalCenter: parent.verticalCenter }
      spacing: 6

      Rectangle {
        visible: !card.isUrgent
        width: 10
        height: 10
        radius: 2
        anchors.verticalCenter: parent.verticalCenter
        color: card.palette.paper
        border.width: 1
        border.color: card.palette.accent

        MouseArea {
          anchors.fill: parent
          anchors.margins: -4
          cursorShape: Qt.PointingHandCursor
          onClicked: {
            if (!card.note) return
            card.note.paper = DeadlineModel.nextPaperId(card.note.paper)
            card.changed()
          }
        }
      }

      Text {
        anchors.verticalCenter: parent.verticalCenter
        text: card.note ? DeadlineModel.formatShortDate(card.note.createdAt) : ""
        font.family: Style.font.family
        font.pixelSize: 11
        color: card.palette.muted
      }
    }

    // Right: Snooze (+15m when urgent), Pin, +, ×
    Row {
      anchors { right: parent.right; rightMargin: 6; verticalCenter: parent.verticalCenter }
      spacing: 2

      Rectangle {
        visible: card.isUrgent
        width: snoozeTxt.implicitWidth + 10
        height: 20
        radius: 3
        anchors.verticalCenter: parent.verticalCenter
        color: card.palette.accent
        Text {
          id: snoozeTxt
          anchors.centerIn: parent
          text: "+15m"
          font.family: Style.font.family
          font.pixelSize: 10
          font.bold: true
          color: "#ffffff"
        }
        MouseArea {
          anchors.fill: parent
          cursorShape: Qt.PointingHandCursor
          onClicked: if (card.note) card.snoozeRequested(card.note.noteId, 15)
        }
      }

      Rectangle {
        width: 22
        height: 20
        radius: 3
        anchors.verticalCenter: parent.verticalCenter
        color: (card.note && card.note.pinned) ? Util.alpha(card.palette.accent, 0.2) : "transparent"
        Text {
          anchors.centerIn: parent
          text: (card.note && card.note.pinned) ? "󰐃" : "󰤱"
          font.family: Style.font.family
          font.pixelSize: 12
          color: (card.note && card.note.pinned) ? card.palette.accent : card.palette.muted
        }
        MouseArea {
          anchors.fill: parent
          cursorShape: Qt.PointingHandCursor
          onClicked: {
            if (!card.note) return
            card.note.pinned = !card.note.pinned
            card.changed()
          }
        }
      }

      Rectangle {
        width: 20
        height: 20
        radius: 3
        anchors.verticalCenter: parent.verticalCenter
        color: "transparent"
        Text {
          anchors.centerIn: parent
          text: "+"
          font.family: Style.font.family
          font.pixelSize: 13
          color: card.palette.muted
        }
        MouseArea {
          anchors.fill: parent
          cursorShape: Qt.PointingHandCursor
          onClicked: card.addRequested()
        }
      }

      Rectangle {
        width: 20
        height: 20
        radius: 3
        anchors.verticalCenter: parent.verticalCenter
        color: "transparent"
        Text {
          anchors.centerIn: parent
          text: "×"
          font.family: Style.font.family
          font.pixelSize: 13
          color: card.palette.muted
        }
        MouseArea {
          anchors.fill: parent
          cursorShape: Qt.PointingHandCursor
          onClicked: if (card.note) card.deleteRequested(card.note.noteId)
        }
      }
    }
  }

  // Body area: lightweight static Text at rest; lazy-loaded TextEdit / DatePicker on demand
  Item {
    anchors {
      top: header.bottom
      left: parent.left
      right: parent.right
      bottom: footer.top
      leftMargin: card.border.width
      rightMargin: card.border.width
    }
    clip: true

    // Lightweight read-only view (used for 99% of notes at rest — 0 TextEdit/Flickable overhead)
    Text {
      visible: !card.editing && !card.pickingDeadline
      anchors {
        fill: parent
        topMargin: 8
        leftMargin: 10
        rightMargin: 10
        bottomMargin: 6
      }
      wrapMode: Text.Wrap
      elide: Text.ElideRight
      font.family: Style.font.family
      font.pixelSize: 13
      color: (card.note && card.note.text.length > 0) ? card.palette.ink : Util.alpha(card.palette.muted, 0.65)
      text: (card.note && card.note.text.length > 0) ? card.note.text : "Write a reminder..."

      MouseArea {
        anchors.fill: parent
        cursorShape: Qt.IBeamCursor
        onClicked: card.editing = true
      }
    }

    // Lazy interactive editor (only instantiated for the single note being typed in)
    Loader {
      id: editorLoader
      active: card.editing && !card.pickingDeadline
      anchors {
        fill: parent
        topMargin: 8
        leftMargin: 10
        rightMargin: 10
        bottomMargin: 6
      }
      sourceComponent: Flickable {
        id: bodyFlick
        contentWidth: width
        contentHeight: Math.max(height, noteEdit.paintedHeight + 8)
        clip: true

        TextEdit {
          id: noteEdit
          width: bodyFlick.width
          height: Math.max(bodyFlick.height, paintedHeight + 8)
          wrapMode: TextEdit.Wrap
          selectByMouse: true
          font.family: Style.font.family
          font.pixelSize: 13
          color: card.palette.ink
          selectionColor: Util.alpha(card.palette.accent, 0.28)
          selectedTextColor: card.palette.ink
          text: card.note ? card.note.text : ""

          Component.onCompleted: {
            forceActiveFocus()
            cursorPosition = text.length
          }

          onTextChanged: {
            if (card.note && text !== card.note.text) {
              card.note.text = text
              card.changed()
            }
          }

          onActiveFocusChanged: {
            if (!activeFocus) card.editing = false
          }

          Keys.onEscapePressed: card.editing = false
        }
      }
    }

    // Lazy DatePicker (only instantiated while picking a deadline — 0 idle calendar cells!)
    Loader {
      id: pickerLoader
      active: card.pickingDeadline
      anchors.fill: parent
      source: "DatePicker.qml"
      onLoaded: {
        item.nowMs = Qt.binding(function() { return card.nowMs })
        item.paperColor = Qt.binding(function() { return card.palette.paper })
        item.inkColor = Qt.binding(function() { return card.palette.ink })
        item.mutedColor = Qt.binding(function() { return card.palette.muted })
        item.accentColor = Qt.binding(function() { return card.palette.accent })
        item.borderColor = Qt.binding(function() { return card.palette.border })
        item.openWith(card.note ? card.note.deadlineAt : 0)
        item.accepted.connect(function(ts) {
          card.pickingDeadline = false
          if (card.note) card.deadlineUpdated(card.note.noteId, ts)
        })
        item.cancelled.connect(function() {
          card.pickingDeadline = false
        })
      }
    }
  }

  // Footer: overflow-safe deadline chip + resize grip
  Item {
    id: footer
    anchors {
      left: parent.left
      right: parent.right
      bottom: parent.bottom
      leftMargin: card.border.width
      rightMargin: card.border.width
      bottomMargin: card.border.width
    }
    height: 26

    Rectangle {
      anchors { top: parent.top; left: parent.left; right: parent.right }
      height: 1
      color: Util.alpha(card.palette.border, 0.65)
    }

    Rectangle {
      anchors {
        left: parent.left
        leftMargin: 8
        right: resizeGrip.left
        rightMargin: 6
        verticalCenter: parent.verticalCenter
      }
      height: 20
      clip: true
      radius: 3
      color: card.pickingDeadline
        ? Util.alpha(card.palette.ink, 0.1)
        : (card.isUrgent ? Util.alpha(card.palette.accent, 0.14) : "transparent")

      Text {
        anchors {
          left: parent.left
          right: parent.right
          leftMargin: 4
          rightMargin: 4
          verticalCenter: parent.verticalCenter
        }
        elide: Text.ElideRight
        maximumLineCount: 1
        font.family: Style.font.family
        font.pixelSize: 11
        font.bold: card.isUrgent
        color: card.isUrgent
          ? card.palette.accent
          : ((card.note && card.note.deadlineAt > 0) ? card.palette.ink : card.palette.muted)
        text: {
          if (!card.note || !card.note.deadlineAt || card.note.deadlineAt <= 0) return "󰥔 Set deadline"
          var cd = DeadlineModel.formatCountdown(card.note.deadlineAt, card.nowMs)
          if (card.isUrgent) return "󰥔 " + cd
          return "󰥔 " + DeadlineModel.formatDateTime(card.note.deadlineAt) + " (" + cd + ")"
        }
      }

      MouseArea {
        anchors.fill: parent
        cursorShape: Qt.PointingHandCursor
        onClicked: {
          card.editing = false
          card.pickingDeadline = !card.pickingDeadline
        }
      }
    }

    Item {
      id: resizeGrip
      anchors { right: parent.right; rightMargin: 4; bottom: parent.bottom; bottomMargin: 2 }
      width: 16
      height: 16

      Text {
        anchors.centerIn: parent
        text: "◢"
        font.pixelSize: 9
        color: Util.alpha(card.palette.muted, 0.65)
      }

      MouseArea {
        anchors.fill: parent
        cursorShape: Qt.SizeFDiagCursor
        property real pressX: 0
        property real pressY: 0
        onPressed: function(mouse) { pressX = mouse.x; pressY = mouse.y }
        onReleased: card.changed()
        onPositionChanged: function(mouse) {
          if (!pressed || !card.note) return
          card.note.w = Math.max(210, Math.min(600, card.note.w + (mouse.x - pressX)))
          card.note.h = Math.max(150, Math.min(540, card.note.h + (mouse.y - pressY)))
        }
      }
    }
  }
}
