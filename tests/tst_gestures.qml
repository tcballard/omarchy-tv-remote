import QtQuick
import QtTest
import ".."

Item {
  width: 400
  height: 500
  GesturePad {
    id: pad
    anchors.fill: parent
  }
  SignalSpy { id: sent; target: pad; signalName: "action" }
  TestCase {
    name: "RemoteGestures"
    when: windowShown
    function init() {
      pad.visible = true
      pad.enabled = true
      pad.sensitivity = 1
      pad.repeatFactor = 1
      pad.cancel()
      sent.clear()
    }
    function sequence() {
      return sent.signalArguments.map(row => row[0]).join(" ")
    }
    function start() { mousePress(pad,200,200,Qt.LeftButton,Qt.NoModifier,2) }
    function drag(x,y) { mouseMove(pad,200+x,200+y,3,Qt.LeftButton) }
    function end(x,y) { mouseRelease(pad,200+x,200+y,Qt.LeftButton,Qt.NoModifier,2) }

    function test_tapSlop() {
      start(); drag(8,0); end(8,0)
      start(); drag(9,0); drag(1,0); end(1,0)
      start(); drag(13,0); end(13,0)
      start(); drag(6,6); end(6,6)
      compare(sequence(),"Select")
    }
    function test_tapTimeout() {
      start(); wait(290); end(0,0)
      compare(sequence(),"")
    }
    function test_longHoldOnce() {
      start()
      tryCompare(sent,"count",1,800)
      drag(50,0); end(50,0)
      compare(sequence(),"Context")
    }
    function test_oneContactOneStep() {
      start(); drag(14,0); compare(sequence(),"Right")
      drag(49,0); compare(sequence(),"Right")
      drag(50,0); compare(sequence(),"Right")
      drag(122,0); end(122,0)
      compare(sequence(),"Right")
      for (const gain of [.75,1,1.3]) {
        pad.sensitivity=gain
        for (const delta of [[60,1],[-70,3],[1,55],[0,-94]]) {
          start(); drag(delta[0],delta[1]); end(delta[0],delta[1])
        }
      }
      compare(sequence(),"Right"+" Right Left Down Up".repeat(3))
    }
    function test_releaseOnlySwipe() {
      start(); end(70,0)
      start(); end(0,-60)
      start(); end(22,22)
      compare(sequence(),"Right Up")
    }
    function test_returnToCenterStopsRepeat() {
      start(); drag(40,0); drag(2,0); wait(520); end(1,0)
      compare(sequence(),"Right")
    }
    function test_axisLock() {
      start(); drag(22,22); compare(sequence(),"")
      drag(23,30); drag(160,35); drag(140,-24); end(140,-24)
      compare(sequence(),"Down Up")
      start(); drag(-15,-3); drag(-17,-120); end(-17,-120)
      compare(sequence(),"Down Up Left")
    }
    function test_touch() {
      const t = touchEvent(pad)
      t.press(0,pad,120,180).commit()
      t.release(0,pad,120,180).commit()
      tryCompare(sent,"count",1,500)
      t.press(0,pad,110,210).commit()
      t.move(0,pad,110,160).commit()
      t.release(0,pad,110,160).commit()
      tryCompare(sent,"count",2,500)
      compare(sequence(),"Select Up")
    }
    function test_repeatStopsOnRelease() {
      start(); drag(-20,0); wait(210)
      compare(sequence(),"Left")
      tryVerify(() => sent.count >= 6,1100)
      compare(pad.repeats >= 5,true)
      end(-20,0)
      const count = sent.count
      wait(200)
      compare(sent.count,count)
      for (let row of sent.signalArguments) compare(row[0],"Left")
    }
    function test_cancelled() {
      start(); pad.enabled=false; pad.enabled=true; end(0,0)
      start(); pad.visible=false; pad.visible=true; end(0,0)
      start(); drag(0,20); pad.enabled=false; pad.enabled=true
      wait(420); end(0,20)
      compare(sequence(),"Down")
      start(); pad.cancel(); wait(480); end(0,0)
      compare(sequence(),"Down")
    }
    function test_wheel() {
      mouseWheel(pad,200,200,0,120)
      mouseWheel(pad,200,200,0,-60)
      mouseWheel(pad,200,200,0,-60)
      mouseWheel(pad,200,200,-120,0)
      mouseWheel(pad,200,200,120,0)
      compare(sequence(),"Up Down Left Right")
    }
    function test_sensitivityAndRepeatFactor() {
      pad.sensitivity=.5; start(); drag(20,0); end(20,0)
      compare(sequence(),"")
      pad.sensitivity=2; pad.repeatFactor=2
      start(); drag(10,0); tryVerify(() => sent.count>=2,320); end(10,0)
      compare(sent.signalArguments[0][0],"Right")
    }
    function test_fastFlick() {
      start(); drag(190,0); end(190,0)
      compare(sequence(),"Right")
    }
  }
}
