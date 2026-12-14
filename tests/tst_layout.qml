import QtQuick
import QtTest
import ".."

Item {
  width: 1040; height: 940
  QtObject {
    id: words
    function t(key) {
      return ({device:"Omarchy TV", title:"Omarchy TV Remote", pair:"<b>Pairing</b>",
               pinHost:"Read the setup guide and verify the host key."})[key] || key
    }
  }
  RemoteLayout { id: layout; screenWidth:375; screenHeight:667 }
  Remote {
    id: remote
    width:layout.panelWidth; height:layout.panelHeight; framed:!layout.fullscreen
    catalog:words; linkState:"READY"; motion:0; audio:"Sound"; context:"Browser"
    playbackControls:7
  }
  SignalSpy { id: sent; target:remote; signalName:"sendKey" }
  SignalSpy { id: closed; target:remote; signalName:"closeRequested" }
  SignalSpy { id: reconnect; target:remote; signalName:"reconnect" }

  TestCase {
    name:"AdaptiveRemote"
    when:windowShown
    function size(w,h) {
      layout.screenWidth=w; layout.screenHeight=h
      wait(20)
    }
    function init() {
      remote.inputGrant=""
      remote.inputMode=""
      remote.arrows=true
      remote.sheet=false
      remote.linkState="READY"
      remote.inputGrant="abcdef123456"
      size(375,667)
      remote.forceActiveFocus()
      sent.clear(); closed.clear(); reconnect.clear()
    }
    function child(name) {
      const item=findChild(remote,name)
      verify(!!item,name)
      return item
    }
    function test_geometry_data() {
      return [
        {tag:"narrow",w:320,h:568,full:true},
        {tag:"narrow landscape",w:568,h:320,full:true},
        {tag:"phone",w:375,h:667,full:true},
        {tag:"phone landscape",w:667,h:375,full:true},
        {tag:"tall",w:402,h:874,full:true},
        {tag:"tall landscape",w:874,h:402,full:true},
        {tag:"tablet",w:800,h:1280,full:false},
        {tag:"tablet landscape",w:1280,h:800,full:false},
        {tag:"short laptop",w:1024,h:600,full:false},
        {tag:"short landscape panel",w:1024,h:480,full:false},
        {tag:"laptop",w:1280,h:720,full:false},
        {tag:"desktop",w:1920,h:1080,full:false}
      ]
    }
    function test_geometry(data) {
      size(data.w,data.h)
      compare(layout.fullscreen,data.full)
      compare(remote.framed,!data.full)
      if (data.full) compare([remote.width,remote.height,layout.right,layout.top],[data.w,data.h,0,0])
      else {
        verify(layout.right>0 && layout.top>0)
        verify(remote.width+layout.right<=data.w && remote.height+layout.top<=data.h)
      }
      verify(!child("deviceLabel").truncated,"device name")
      compare(child("closePanel").visible,!data.full)
      const keys=["selector","keyboard","mute","back","home","apps","play","louder","quieter",
                  "Up","Right","Down","Left","Select","BrowserBack","Keyboard","Refresh","BrowserForward"]
      if (!data.full) keys.push("closePanel")
      const occupied=[]
      for (const name of keys) {
        const button=child(name)
        verify(button.visible && button.enabled,name)
        const center=button.mapToItem(remote,button.width/2,button.height/2)
        const x=center.x-button.width/2,y=center.y-button.height/2
        const right=x+button.width,bottom=y+button.height
        verify(button.width>=44 && button.height>=44 && x>=0 && y>=0 &&
               right<=remote.width && bottom<=remote.height,name+" bounds")
        for(const box of occupied)
          verify(right<=box.x || x>=box.right || bottom<=box.y || y>=box.bottom,name+" overlaps "+box.name)
        occupied.push({name,x,y,right,bottom})
      }
      const down=child("Down")
      mouseClick(down,down.width/2,down.height-2)
      compare(sent.count,1); compare(sent.signalArguments[0][0],"Down")
      if (!data.full) {
        mouseClick(child("closePanel"))
        compare(closed.count,1)
      }
    }
    function test_rotateAndEdit() {
      remote.arrows=false
      const surface=child("padTouch")
      mousePress(surface,100,110)
      size(667,375)
      mouseRelease(surface,100,110)
      compare(sent.count,0)
      keyClick(Qt.Key_K,Qt.ControlModifier)
      verify(remote.editing)
      const field=child("draft")
      field.text="private"
      size(375,667)
      verify(field.activeFocus)
      compare(field.displayText,"●●●●●●●")
      keyClick(Qt.Key_Escape)
      compare(field.text,"")
      compare(sent.count,0)
    }
    function test_noUnexpectedCommands() {
      for (const name of ["Voice","Power","Guide","Rewind","Select\nRight"]) {
        verify(!remote.supported(name))
        remote.press(name)
      }
      compare(sent.count,0)
    }
    function test_keyboardOptions() {
      size(1024,480)
      keyClick(Qt.Key_Comma,Qt.ControlModifier)
      verify(remote.sheet)
      tryVerify(() => child("preferences").activeFocus)
      keyClick(Qt.Key_Return)
      verify(remote.expanded)
      keyClick(Qt.Key_Down); keyClick(Qt.Key_Down)
      tryVerify(() => child("padMode").activeFocus)
      keyClick(Qt.Key_Space)
      verify(!remote.arrows)
      keyClick(Qt.Key_Escape)
      verify(!remote.sheet)
      compare(sent.count,0)
      keyClick(Qt.Key_Left)
      compare(sent.signalArguments[0][0],"Left")
      keyClick(Qt.Key_W,Qt.ControlModifier)
      compare(closed.count,1)
    }
    function test_pairingAndReconnect() {
      remote.linkState="UNPAIRED"
      verify(child("connection").visible)
      wait(20)
      verify(!child("pinHelp").visible)
      mouseClick(child("pairGuide"))
      wait(20)
      compare(child("pairCommand").text,"bin/pair init")
      compare(child("connectionHelp").textFormat,Text.PlainText)
      verify(child("pinHelp").visible)
      mouseClick(child("retry"))
      compare(reconnect.count,1)
      remote.linkState="CONNECTING"
      verify(!child("retry").visible)
      keyClick(Qt.Key_Return)
      compare(reconnect.count,1)
      remote.linkState="UNTRUSTED"
      verify(!child("pinHelp").visible)
      keyClick(Qt.Key_Return)
      compare(reconnect.count,2)
      mouseClick(child("closeRemote"))
      compare(closed.count,1)
      compare(sent.count,0)
    }
  }
}
