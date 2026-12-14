import QtQuick

Rectangle {
  id: key
  required property string label
  required property color material
  required property color foreground
  property string symbol: ""
  property real iconSize: 24
  property int longMs: 450
  property bool allowHold: false
  property bool activateOnPress: false
  property bool tile: true
  required property color accent
  required property color line
  property bool highlighted: false
  property real motion: 1
  property bool contrast: false
  property bool held: false
  signal tap()
  signal hold()
  signal releaseHold()
  signal start()
  readonly property bool tracking: enabled && visible && finger.pressed && finger.containsMouse
  readonly property bool down: finger.pressed || highlighted
  border.width: activeFocus || contrast || down ? 2 : 1
  border.color: activeFocus || down || (enabled && finger.containsMouse) ? accent : tile ? (contrast ? foreground : line) : "transparent"
  color: down ? Qt.tint(material,Qt.alpha(accent,.30)) :
         enabled && finger.containsMouse ? Qt.tint(material,Qt.alpha(accent,.13)) : tile ? material : "transparent"
  Behavior on color { ColorAnimation { duration: key.down ? 0 : 110*key.motion } }
  activeFocusOnTab: enabled
  Accessible.name: label
  Accessible.role: Accessible.Button
  Accessible.onPressAction: if(enabled)tap()
  Keys.onPressed: event => {
    if ([Qt.Key_Return,Qt.Key_Space,Qt.Key_Enter].includes(event.key)) {
      event.accepted=true
      if (!event.isAutoRepeat) tap()
    }
  }
  Glyph {
    anchors.centerIn: parent
    visible: key.symbol!==""
    symbol: key.symbol
    ink: key.down ? key.accent : key.foreground
    width: key.iconSize
  }
  MouseArea {
    id: finger
    anchors.fill: parent
    hoverEnabled: true
    cursorShape: Qt.PointingHandCursor
    pressAndHoldInterval: key.longMs
    onPressed: { key.held=false; key.start(); if(key.activateOnPress) key.tap() }
    onPressAndHold: if (key.allowHold && containsMouse) {key.held=true;key.hold()}
    onClicked: if (!key.held && !key.activateOnPress) key.tap()
    onReleased: key.releaseHold()
    onCanceled: {key.held=true;key.releaseHold()}
  }
}
