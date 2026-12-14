import QtQuick

Item {
  id: pad
  objectName: "padTouch"
  property real sensitivity: 1
  property real repeatFactor: 1
  signal action(string name)

  // Lock a swipe to the first unambiguous axis. One outward movement is
  // one step, regardless of its length or the number of touch samples.
  readonly property real gain: Math.max(.5, Math.min(2, sensitivity))
  readonly property real speed: Math.max(.5, Math.min(2, repeatFactor))
  property bool armed: false
  property bool tapCandidate: false
  property real began: 0
  property real startX: 0
  property real startY: 0
  property real anchor: 0
  property string axis: ""
  property string direction: ""
  property int repeats: 0
  property real wheelAt: 0
  property string wheelAxis: ""
  property real wheelRemainder: 0

  function cancel() {
    armed = false
    tapCandidate = false
    hold.stop()
    repeat.stop()
    repeats = 0
    axis = ""
    direction = ""
    wheelRemainder = 0
    wheelAxis = ""
  }

  function stepName(horizontal, distance) {
    return horizontal ? (distance > 0 ? "Right" : "Left") : (distance > 0 ? "Down" : "Up")
  }

  function move(x, y) {
    if (!armed || !enabled || !visible) return
    const dx = Math.abs(x - startX), dy = Math.abs(y - startY)
    if (dx * dx + dy * dy > 64) {
      tapCandidate = false
      hold.stop()
    }
    const threshold = Math.max(9, 14 / gain)
    if (!axis) {
      if (Math.max(dx, dy) < threshold || Math.max(dx, dy) < 1.3 * Math.min(dx, dy)) return
      axis = dx > dy ? "x" : "y"
    }
    const pos = axis === "x" ? x : y
    const delta = pos - (axis === "x" ? startX : startY)
    if (Math.abs(delta) < threshold) {
      repeat.stop()
      return
    }
    const next = stepName(axis === "x", delta)
    const changed = direction !== next
    // Repeat only while held away from the origin. Travelling farther
    // restarts the delay so a slow swipe can't generate a burst of steps.
    if (!changed && repeat.running && Math.abs(pos - anchor) <= 8) return
    anchor = pos
    direction = next
    repeats = 0
    repeat.interval = Math.round(350 / speed)
    repeat.restart()
    if (changed) action(direction)
  }

  function scroll(event) {
    event.accepted = true
    if (armed || !enabled || !visible) return
    const pixel = event.pixelDelta.x !== 0 || event.pixelDelta.y !== 0
    const d = pixel ? event.pixelDelta : event.angleDelta
    const horizontal = Math.abs(d.x) > Math.abs(d.y)
    const delta = horizontal ? d.x : -d.y
    const key = (horizontal ? "x" : "y") + (pixel ? "p" : "a")
    const now = Date.now()
    if (key !== wheelAxis || now - wheelAt > 250 || delta * wheelRemainder < 0)
      wheelRemainder = 0
    wheelAt = now
    wheelAxis = key
    wheelRemainder += delta / (pixel ? 36 / gain : 120)
    const steps = Math.floor(Math.abs(wheelRemainder))
    wheelRemainder %= 1
    for (let i = 0; enabled && visible && i < Math.min(4,steps); ++i)
      action(stepName(horizontal,delta))
  }

  onEnabledChanged: if (!enabled) cancel()
  onVisibleChanged: if (!visible) cancel()
  onWidthChanged: if (armed) cancel()
  onHeightChanged: if (armed) cancel()

  Timer {
    id: hold
    interval: 450
    onTriggered: {
      if (!pad.armed || !pad.tapCandidate || !touch.pressed || !pad.enabled || !pad.visible) return
      pad.cancel()
      pad.action("Context")
    }
  }

  Timer {
    id: repeat
    onTriggered: {
      if (!pad.armed || !pad.direction || !touch.pressed || !pad.enabled || !pad.visible) return
      pad.repeats++
      interval = Math.round((pad.repeats < 5 ? 110 : 65) / pad.speed)
      restart()
      pad.action(pad.direction)
    }
  }

  MouseArea {
    id: touch
    anchors.fill: parent
    acceptedButtons: Qt.LeftButton
    preventStealing: true
    onPressed: mouse => {
      pad.cancel()
      pad.startX = mouse.x
      pad.startY = mouse.y
      pad.began = Date.now()
      pad.tapCandidate = true
      pad.armed = true
      hold.restart()
    }
    onPositionChanged: mouse => { if (pressed) pad.move(mouse.x, mouse.y) }
    onCanceled: pad.cancel()
    onReleased: mouse => {
      // A fast touch can be coalesced into a press and a release.
      if (!pad.axis) pad.move(mouse.x,mouse.y)
      const dx = mouse.x - pad.startX, dy = mouse.y - pad.startY
      const elapsed = Date.now() - pad.began
      const tap = pad.armed && pad.tapCandidate && pad.enabled && pad.visible &&
                  elapsed >= 0 && elapsed <= 250 && dx*dx + dy*dy <= 64 &&
                  contains(Qt.point(mouse.x,mouse.y))
      pad.cancel()
      if (tap) pad.action("Select")
    }
    onWheel: wheel => pad.scroll(wheel)
  }

  Rectangle {
    visible: touch.pressed && pad.armed && touch.containsMouse
    x: Math.max(0,Math.min(pad.width-width,touch.mouseX - width/2))
    y: Math.max(0,Math.min(pad.height-height,touch.mouseY - height/2))
    width: 16
    height: 16
    radius: 0
    color: "#44ffffff"
  }
}
