import QtQuick
import QtTest
import ".."

Item {
  width: 740; height: 700
  QtObject {
    id: words
    function t(key) { return key }
  }
  TextEdit { id: clipboard; visible:false; textFormat:TextEdit.PlainText }
  Remote {
    id: remote
    width:320; height:568
    catalog:words; linkState:"UNPAIRED"; motion:0
    readonly property string fixture: "ssh-ed25519 "+"A".repeat(68)
    readonly property string sample: "omarchy-tv-v1 viewer@10.0.0.8 "+fixture
    property int requests: 0
    property int submissions: 0
    function reset() {
      setupState=""
      publicKey=""
      pairError=""
    }
    onPairStart: {
      ++requests
      pairError=""
      publicKey=fixture
      setupState="request"
    }
    onPairCancel:reset()
    onPairInvalid: { reset(); pairError="invalidReply" }
    onPairSubmit:value=>{
      if (value===sample) ++submissions
      setupState="pinning"
      publicKey=""
    }
  }
  SignalSpy { id: sent; target:remote; signalName:"sendKey" }
  SignalSpy { id: retry; target:remote; signalName:"reconnect" }
  TestCase {
    name:"GuidedPairing"
    when:windowShown
    function child(name) {
      const item=findChild(remote,name)
      verify(!!item,name)
      return item
    }
    function init() {
      remote.reset()
      remote.requests=0
      remote.submissions=0
      remote.linkState="UNPAIRED"
      remote.width=320; remote.height=568
      sent.clear(); retry.clear()
      wait(20)
      verify(!child("pairLoader").item)
      compare(remote.requests,0)
    }
    function cleanup() {
      compare(sent.count,0)
      compare(retry.count,0)
      remote.reset()
    }
    function start() {
      mouseClick(child("pairStart"))
      wait(20)
      verify(remote.pairing && !!child("pairLoader").item)
      verify(!child("connection").visible && child("pairCopy").enabled)
      verify(!child("pairConnect").enabled)
    }
    function empty() {
      verify(!remote.pairing && !remote.publicKey && !child("pairLoader").item)
      compare(remote.submissions,0)
    }
    function test_explicitOnly() {
      remote.linkState="UNTRUSTED"
      verify(!child("pairStart").visible && !child("pairStart").enabled)
      verify(!child("pairGuide").visible)
      empty()
      remote.linkState="UNPAIRED"
      wait(20)
      start()
      compare(remote.requests,1)
      child("pairReply").text=remote.sample
      child("pairReply").forceActiveFocus()
      keyClick(Qt.Key_Escape)
      empty()
      wait(20)
      start()
      verify(!child("pairReply").text)
      mouseClick(child("pairCancel"))
      empty()
    }
    function test_privateSingleLine() {
      start()
      const sample=remote.sample
      const longest=sample.replace("viewer","_".repeat(32)).replace("10.0.0.8","192.168.255.254")
      for (const text of [sample,longest,sample.replace("viewer","root2"),
                          sample.replace("10.0.0.8","172.16.1.1"),sample.replace("10.0.0.8","172.31.255.254")]) {
        verify(remote.validReply(text))
        for (let i=0; i<text.length; ++i) {
          verify(child("pairPanel").plausible(text.slice(0,i),false))
          verify(!remote.validReply(text.slice(0,i)))
        }
      }
      for (const login of ["root","user name","-name","0name","_".repeat(33),"bad\nname",""])
        verify(!remote.validReply(sample.replace("viewer",login)))
      for (const address of ["127.0.0.1","8.8.8.8","172.15.1.2","172.32.1.2","192.169.1.2",
                             "10.0.0.256","10.00.0.1","10.1.1","10.0.0.8:22","10.1.2.3.","tv.local","::1"])
        verify(!remote.validReply(sample.replace("10.0.0.8",address)))
      for (const text of [sample+"\n",sample+"\u2028",sample+"\t",sample+"\x00",sample+" comment",
                          sample.replace("ed25519","rsa"),sample.replace("v1","v2"),sample+"A",sample.slice(0,-1)+"="])
        verify(!remote.validReply(text))
      child("pairReply").text=sample+"\nHome"
      empty()
      verify(child("pairError").visible)
    }
    function test_typeRotateConnect() {
      start()
      const input=child("pairReply")
      input.forceActiveFocus()
      for (const letter of remote.sample) input.insert(input.length,letter)
      verify(child("pairConnect").enabled)
      for (const size of [[320,568],[667,375]]) {
        remote.width=size[0];remote.height=size[1]
        wait(20)
        for (const name of ["pairReply","pairCopy","pairConnect","pairCancel","pairPaste"]) {
          const item=child(name)
          const p=item.mapToItem(remote,0,0)
          verify(item.visible && item.width>=44 && item.height>=44 &&
                 p.x>=0 && p.y>=0 && p.x+item.width<=remote.width && p.y+item.height<=remote.height,name)
        }
      }
      verify(input.activeFocus && input.text===remote.sample)
      keyClick(Qt.Key_Return)
      verify(child("pairConnect").activeFocus)
      compare(remote.submissions,0)
      keyClick(Qt.Key_Return)
      compare(remote.submissions,1)
      verify(!input.text && !remote.publicKey && !child("pairConnect").enabled)
    }
    function test_copyPaste() {
      // Never use a desktop clipboard, even when a developer runs this suite directly.
      if (Qt.platform.pluginName!=="offscreen") skip("Isolated offscreen clipboard required")
      start()
      mouseClick(child("pairCopy"))
      clipboard.clear(); clipboard.paste()
      verify(clipboard.text===remote.fixture)
      for (const ending of ["","\n","\r\n","\n\n"]) {
        clipboard.text=remote.sample+ending
        clipboard.selectAll(); clipboard.copy(); clipboard.deselect()
        if (ending==="\n") {
          child("pairReply").forceActiveFocus()
          keyClick(Qt.Key_V,Qt.ControlModifier)
        } else mouseClick(child("pairPaste"))
        if (ending==="\n\n") {
          empty()
          verify(child("pairError").visible)
        } else {
          verify(child("pairReply").text===remote.sample && child("pairConnect").enabled)
          compare(remote.submissions,0)
        }
      }
    }
  }
}
