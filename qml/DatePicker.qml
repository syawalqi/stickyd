import QtQuick
import qs.Commons
import "DeadlineModel.js" as DeadlineModel

Item {
  id: picker

  property double initialTimestamp: 0
  property double nowMs: Date.now()

  property color paperColor: "#efe6c8"
  property color inkColor: "#242119"
  property color mutedColor: "#6c6452"
  property color accentColor: "#7c6026"
  property color borderColor: "#c8ba90"

  signal accepted(double timestamp)
  signal cancelled()

  property int viewYear: 2026
  property int viewMonth: 0
  property int selYear: 2026
  property int selMonth: 0
  property int selDay: 1
  property int selHour: 18
  property int selMinute: 0

  readonly property var cells: DeadlineModel.buildCalendarCells(viewYear, viewMonth, nowMs)

  function openWith(ts) {
    var now = Date.now()
    picker.nowMs = now
    var base = (ts && ts > 0) ? new Date(ts) : new Date(now + 3600000)
    picker.viewYear = base.getFullYear()
    picker.viewMonth = base.getMonth()
    picker.selYear = base.getFullYear()
    picker.selMonth = base.getMonth()
    picker.selDay = base.getDate()
    picker.selHour = base.getHours()
    picker.selMinute = (ts && ts > 0) ? base.getMinutes() : Math.floor(base.getMinutes() / 5) * 5
  }

  function shiftMonth(delta) {
    var d = new Date(viewYear, viewMonth + delta, 1)
    viewYear = d.getFullYear()
    viewMonth = d.getMonth()
  }

  function commitSelection() {
    var d = new Date(selYear, selMonth, selDay, selHour, selMinute, 0, 0)
    picker.accepted(d.getTime())
  }

  function applyRelative(minutes) {
    picker.accepted(Date.now() + minutes * 60000)
  }

  function applyTomorrowNine() {
    var d = new Date(Date.now())
    d.setDate(d.getDate() + 1)
    d.setHours(9, 0, 0, 0)
    picker.accepted(d.getTime())
  }

  clip: true

  Column {
    id: contentCol
    anchors {
      fill: parent
      margins: 8
    }
    spacing: 6

    // Quick presets row
    Row {
      width: parent.width
      spacing: 4

      Repeater {
        model: [
          { label: "+30m", kind: "rel", mins: 30 },
          { label: "+2h",  kind: "rel", mins: 120 },
          { label: "Tmrw", kind: "tmrw", mins: 0 },
          { label: "Clear", kind: "clear", mins: 0 }
        ]

        delegate: Rectangle {
          required property var modelData
          width: Math.floor((contentCol.width - 12) / 4)
          height: 20
          radius: 3
          color: presetArea.containsMouse
            ? Util.alpha(picker.inkColor, 0.14)
            : Util.alpha(picker.inkColor, 0.06)
          border.width: 1
          border.color: Util.alpha(picker.borderColor, 0.85)

          Text {
            anchors.centerIn: parent
            text: modelData.label
            font.family: Style.font.family
            font.pixelSize: 10
            color: modelData.kind === "clear" ? picker.mutedColor : picker.inkColor
          }

          MouseArea {
            id: presetArea
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: {
              if (modelData.kind === "rel") picker.applyRelative(modelData.mins)
              else if (modelData.kind === "tmrw") picker.applyTomorrowNine()
              else picker.accepted(0)
            }
          }
        }
      }
    }

    // Month header: < Month YYYY >
    Item {
      width: parent.width
      height: 22

      Rectangle {
        anchors { left: parent.left; verticalCenter: parent.verticalCenter }
        width: 22
        height: 20
        radius: 3
        color: prevArea.containsMouse ? Util.alpha(picker.inkColor, 0.12) : "transparent"
        Text {
          anchors.centerIn: parent
          text: "‹"
          font.family: Style.font.family
          font.pixelSize: 14
          color: picker.inkColor
        }
        MouseArea {
          id: prevArea
          anchors.fill: parent
          hoverEnabled: true
          cursorShape: Qt.PointingHandCursor
          onClicked: picker.shiftMonth(-1)
        }
      }

      Text {
        anchors.centerIn: parent
        text: DeadlineModel.formatMonthYear(picker.viewYear, picker.viewMonth)
        font.family: Style.font.family
        font.pixelSize: 11
        font.bold: true
        color: picker.inkColor
      }

      Rectangle {
        anchors { right: parent.right; verticalCenter: parent.verticalCenter }
        width: 22
        height: 20
        radius: 3
        color: nextArea.containsMouse ? Util.alpha(picker.inkColor, 0.12) : "transparent"
        Text {
          anchors.centerIn: parent
          text: "›"
          font.family: Style.font.family
          font.pixelSize: 14
          color: picker.inkColor
        }
        MouseArea {
          id: nextArea
          anchors.fill: parent
          hoverEnabled: true
          cursorShape: Qt.PointingHandCursor
          onClicked: picker.shiftMonth(1)
        }
      }
    }

    // Weekday headers
    Row {
      width: parent.width
      Repeater {
        model: ["Mo", "Tu", "We", "Th", "Fr", "Sa", "Su"]
        delegate: Text {
          required property string modelData
          width: Math.floor(contentCol.width / 7)
          height: 14
          horizontalAlignment: Text.AlignHCenter
          verticalAlignment: Text.AlignVCenter
          text: modelData
          font.family: Style.font.family
          font.pixelSize: 9
          color: picker.mutedColor
        }
      }
    }

    // 7x6 Calendar Grid
    Grid {
      width: parent.width
      columns: 7
      rowSpacing: 2

      Repeater {
        model: picker.cells
        delegate: Rectangle {
          required property var modelData
          readonly property bool isSelected:
            modelData.year === picker.selYear &&
            modelData.month === picker.selMonth &&
            modelData.day === picker.selDay

          width: Math.floor(contentCol.width / 7)
          height: 20
          radius: 3
          color: isSelected
            ? picker.inkColor
            : (dayArea.containsMouse ? Util.alpha(picker.inkColor, 0.12) : "transparent")
          border.width: (!isSelected && modelData.isToday) ? 1 : 0
          border.color: picker.accentColor

          Text {
            anchors.centerIn: parent
            text: String(modelData.day)
            font.family: Style.font.family
            font.pixelSize: 10
            font.bold: isSelected || modelData.isToday
            color: isSelected
              ? picker.paperColor
              : (modelData.inMonth ? picker.inkColor : Util.alpha(picker.mutedColor, 0.45))
          }

          MouseArea {
            id: dayArea
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: {
              picker.selYear = modelData.year
              picker.selMonth = modelData.month
              picker.selDay = modelData.day
              picker.viewYear = modelData.year
              picker.viewMonth = modelData.month
            }
          }
        }
      }
    }

    // Divider
    Rectangle {
      width: parent.width
      height: 1
      color: Util.alpha(picker.borderColor, 0.85)
    }

    // Time selector + Set/Cancel row
    Item {
      width: parent.width
      height: 24

      Row {
        anchors { left: parent.left; verticalCenter: parent.verticalCenter }
        spacing: 3

        Rectangle {
          width: 18; height: 20; radius: 3
          color: hmArea.containsMouse ? Util.alpha(picker.inkColor, 0.14) : Util.alpha(picker.inkColor, 0.06)
          Text { anchors.centerIn: parent; text: "−"; font.family: Style.font.family; font.pixelSize: 11; color: picker.inkColor }
          MouseArea { id: hmArea; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: picker.selHour = (picker.selHour + 23) % 24 }
        }
        Text {
          width: 18; height: 20
          horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter
          text: DeadlineModel.pad2(picker.selHour)
          font.family: Style.font.family; font.pixelSize: 11; font.bold: true
          color: picker.inkColor
        }
        Rectangle {
          width: 18; height: 20; radius: 3
          color: hpArea.containsMouse ? Util.alpha(picker.inkColor, 0.14) : Util.alpha(picker.inkColor, 0.06)
          Text { anchors.centerIn: parent; text: "+"; font.family: Style.font.family; font.pixelSize: 11; color: picker.inkColor }
          MouseArea { id: hpArea; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: picker.selHour = (picker.selHour + 1) % 24 }
        }

        Text {
          height: 20; verticalAlignment: Text.AlignVCenter
          text: ":"
          font.family: Style.font.family; font.pixelSize: 11; font.bold: true
          color: picker.mutedColor
        }

        Rectangle {
          width: 18; height: 20; radius: 3
          color: mmArea.containsMouse ? Util.alpha(picker.inkColor, 0.14) : Util.alpha(picker.inkColor, 0.06)
          Text { anchors.centerIn: parent; text: "−"; font.family: Style.font.family; font.pixelSize: 11; color: picker.inkColor }
          MouseArea { id: mmArea; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: picker.selMinute = (picker.selMinute + 55) % 60 }
        }
        Text {
          width: 18; height: 20
          horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter
          text: DeadlineModel.pad2(picker.selMinute)
          font.family: Style.font.family; font.pixelSize: 11; font.bold: true
          color: picker.inkColor
        }
        Rectangle {
          width: 18; height: 20; radius: 3
          color: mpArea.containsMouse ? Util.alpha(picker.inkColor, 0.14) : Util.alpha(picker.inkColor, 0.06)
          Text { anchors.centerIn: parent; text: "+"; font.family: Style.font.family; font.pixelSize: 11; color: picker.inkColor }
          MouseArea { id: mpArea; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: picker.selMinute = (picker.selMinute + 5) % 60 }
        }
      }

      Row {
        anchors { right: parent.right; verticalCenter: parent.verticalCenter }
        spacing: 4

        Rectangle {
          width: 24; height: 20; radius: 3
          color: cancelArea.containsMouse ? Util.alpha(picker.inkColor, 0.12) : "transparent"
          Text { anchors.centerIn: parent; text: "×"; font.family: Style.font.family; font.pixelSize: 13; color: picker.mutedColor }
          MouseArea { id: cancelArea; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: picker.cancelled() }
        }

        Rectangle {
          width: 36; height: 20; radius: 3
          color: setArea.containsMouse ? Util.alpha(picker.inkColor, 0.85) : picker.inkColor
          Text { anchors.centerIn: parent; text: "Set"; font.family: Style.font.family; font.pixelSize: 10; font.bold: true; color: picker.paperColor }
          MouseArea { id: setArea; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: picker.commitSelection() }
        }
      }
    }
  }
}
