import QtQuick
import QtTest
import ".."

Item {
  width: 750; height: 874
  QtObject { id: strings; function t(key) { return key } }
  Remote { id: view; width:402; height:874; catalog:strings; linkState:"READY"; motion:0 }
  SignalSpy { id: sent; target:view; signalName:"sendKey" }
  SignalSpy { id: connectRequested; target:view; signalName:"reconnect" }
  SignalSpy { id: messages; target:view; signalName:"sendText" }
  TestCase {
    name:"Remote"
    when:windowShown
    function init() {
      view.inputGrant="";view.inputMode="";messages.clear()
      view.width=402;view.height=874;view.linkState="READY";view.context="Home"
      view.playbackControls=-1;view.speed=1
      view.audio="Sound";view.arrows=false;view.sheet=false;view.forceActiveFocus()
      sent.clear();connectRequested.clear();wait(20)
    }
    function item(name) { const b=findChild(view,name);verify(!!b,name);return b }
    function tap(name) {const b=item(name);mouseClick(b,b.width/2,b.height/2)}
    function hold(name) {
      const b=item(name)
      mousePress(b,b.width/2,b.height/2);wait(550);mouseRelease(b,b.width/2,b.height/2)
    }
    function check(name) { compare(sent.count,1);compare(sent.signalArguments[0][0],name);sent.clear() }
    function geometry(name,x,y,w,h) {
      const b=item(name),p=b.mapToItem(view,0,0)
      compare([p.x,p.y,b.width,b.height],[x,y,w,h])
    }
    function test_automatic() {
      view.inputMode="masked";view.inputGrant="0123456789ab"
      tryCompare(view,"editing",true)
      const field=item("draft")
      field.text="sample"
      compare(field.displayText,"●●●●●●")
      verify(!item("showDraft").visible)
      view.inputGrant="";verify(!view.editing);compare(field.text,"")
      view.inputMode="pin";view.inputGrant="123456789abc"
      tryCompare(view,"editing",true)
      verify(!item("showDraft").visible)
      field.text="12345";verify(!field.valid)
      field.text="123456";verify(field.valid)
      compare(field.displayText,"●●●●●●")
      tap("Insert");compare(messages.count,1);compare(messages.signalArguments[0][1],false)
      compare(field.text,"")
      view.textResult(true);verify(!view.editing)
    }
    function test_streamhubSearch() {
      view.width=375;view.height=667
      view.inputMode="search";view.inputGrant="aabbccddeeff"
      tryCompare(view,"editing",true)
      const field=item("draft")
      verify(field.activeFocus)
      field.text="Café 🎥 20% & 'test'?"
      compare(field.displayText,field.text)
      tap("showDraft");verify(field.displayText!==field.text)
      tap("showDraft");compare(field.displayText,field.text)
      keyClick(Qt.Key_Backspace);compare(field.text,"Café 🎥 20% & 'test'")
      keyClick(Qt.Key_Return)
      compare(messages.count,1)
      compare(Array.from(messages.signalArguments[0]),["Café 🎥 20% & 'test'",true])
      keyClick(Qt.Key_Return);compare(messages.count,1)
      view.textResult(true);verify(!view.editing);compare(field.text,"")
      view.inputMode="query";view.inputGrant="123456789abc";wait(100)
      verify(!view.editing);tap("keyboard");verify(view.editing)
      field.text="discard";keyClick(Qt.Key_Escape)
      compare(field.text,"");verify(!view.editing);compare(messages.count,1)
      view.inputMode="search";view.inputGrant="222222222222"
      tryCompare(view,"editing",true)
      field.text="aborted";view.linkState="OFFLINE";view.linkState="READY"
      verify(!view.editing);compare(field.text,"")
      compare(messages.count,1);compare(sent.count,0)
    }
    function test_streamhubCapabilities() {
      view.width=375;view.height=667;view.playbackControls=0
      verify(!item("play").enabled);tap("play");keyClick(Qt.Key_Space);compare(sent.count,0)
      view.context="Video";view.playbackControls=1;wait(20)
      verify(item("play").enabled);compare(item("play").symbol,"Pause")
      verify(item("Info").enabled);tap("Info");check("Info")
      for(const name of ["Rewind","Forward","Captions"]) {
        verify(!item(name).enabled);tap(name);compare(sent.count,0)
      }
      view.playbackControls=3
      tap("Forward");check("Forward");tap("Rewind");check("Rewind")
      verify(!item("Captions").enabled)
      view.playbackControls=39;compare(item("play").symbol,"Resume")
      tap("Captions");check("Captions");tap("play");check("Play")
      view.context="Home";view.playbackControls=0;wait(20)
      verify(!item("Forward").enabled);verify(!item("play").enabled)
    }
    function test_browserCapabilities() {
      view.width=375;view.height=667;view.context="Browser";view.playbackControls=0;wait(20)
      for (const name of ["play","BrowserBack","BrowserForward"]) {
        verify(!item(name).enabled);tap(name)
      }
      keyClick(Qt.Key_Space);compare(sent.count,0)
      tap("Refresh");check("Refresh")
      tap("back");check("Back")
      view.playbackControls=2
      compare(item("play").symbol,"Play");verify(!item("play").enabled)
      tap("BrowserBack");check("BrowserBack");verify(!item("BrowserForward").enabled)
      view.playbackControls=5
      verify(!item("BrowserBack").enabled);tap("BrowserForward");check("BrowserForward")
      compare(item("play").symbol,"Pause");tap("play");check("Play")
      view.playbackControls=39
      compare(item("play").symbol,"Resume");keyClick(Qt.Key_Space);check("Play")
      for(const name of ["Captions","Rewind","Forward","Info"]) verify(!view.supported(name))
      view.playbackControls=-1
      compare(item("play").symbol,"Play")
      for(const name of ["BrowserBack","BrowserForward","Refresh"]) {tap(name);check(name)}
      tap("play");check("Play")
    }
    function test_browserSearchStaysMasked() {
      view.width=375;view.height=667;view.context="Browser";view.playbackControls=0
      view.inputMode="masked";view.inputGrant="123456789abc"
      tryCompare(view,"editing",true)
      const field=item("draft")
      field.text="sample"
      compare(field.displayText,"●●●●●●");verify(!item("showDraft").visible)
      view.inputGrant="bbbbbbbbbbbb"
      compare(field.text,"");compare(messages.count,0)
      tryCompare(view,"editing",true)
      verify(!view.searchField);verify(!item("showDraft").visible)
      field.text="discard";keyClick(Qt.Key_Escape)
      view.inputMode="";view.inputGrant="cccccccccccc";wait(70)
      verify(!view.editing);tap("keyboard");verify(view.editing)
      field.text="sample";compare(field.displayText,"●●●●●●")
      view.linkState="OFFLINE";verify(!view.editing);compare(field.text,"");compare(messages.count,0)
    }
    function test_browserInsertAfterPin() {
      view.width=375;view.height=667;view.context="Browser"
      view.inputMode="keypad";view.inputGrant="001122334455";view.openEditor()
      verify(view.editing);verify(item("Insert").x>0)
      view.inputMode="";view.inputGrant="abcdef123456";view.openEditor()
      // No wait for a polish pass. An immediate Insert must never submit.
      verify(item("Insert").x>item("Paste").x)
      verify(item("Search").x>item("Insert").x)
      item("draft").text="fixture";tap("Insert")
      compare(messages.count,1);compare(messages.signalArguments[0][1],false)
      view.textResult(true)
    }
    function test_padSpeed() {
      const pad=item("padTouch")
      view.speed=0;verify(pad.repeatFactor<1)
      view.speed=1;compare(pad.repeatFactor,1)
      view.speed=2;verify(pad.repeatFactor>1)
    }
    function test_editor() {
      view.width=375;view.height=667;view.context="Browser"
      view.inputGrant="aabbccddeeff";wait(20)
      tap("keyboard");verify(view.editing)
      const field=item("draft");verify(field.activeFocus)
      keyClick(Qt.Key_C);keyClick(Qt.Key_A);keyClick(Qt.Key_Space);keyClick(Qt.Key_Backspace)
      compare(field.text,"ca");compare(sent.count,0)
      field.text="Café 🎥";tap("Insert")
      compare(messages.count,1);compare(Array.from(messages.signalArguments[0]),["Café 🎥",false])
      view.textResult(true);verify(!view.editing);compare(field.text,"")
      tap("Keyboard");verify(view.editing)
      field.text="search";keyClick(Qt.Key_Return)
      compare(messages.count,2);compare(Array.from(messages.signalArguments[1]),["search",true])
      view.textResult(true)
      keyClick(Qt.Key_K,Qt.ControlModifier);verify(view.editing)
      field.text="discard";tap("Cancel");verify(!view.editing);compare(field.text,"")
      tap("keyboard");field.text="x".repeat(193);verify(!item("Search").enabled)
      view.inputGrant="";verify(!view.editing);compare(field.text,"")
      view.inputGrant="0123456789ab";tap("keyboard");field.text="edit";view.linkState="OFFLINE"
      compare(field.text,"");compare(messages.count,2);compare(sent.count,0)
    }
    function test_smallPhone() {
      view.width=375;view.height=667;wait(20)
      geometry("selector",10,10,297,48);geometry("mute",317,10,48,48)
      geometry("surface",10,68,355,355)
      geometry("back",10,433,172,68);geometry("home",193,433,172,68)
      geometry("play",10,589,172,68);geometry("quieter",193,584,172,73)
      view.arrows=true;wait(10)
      compare(item("surface").color.a,0)
      const sel=item("Select")
      compare(sel.mapToItem(item("surface"),sel.width/2,sel.height/2),Qt.point(177.5,177.5))
      const pos=item("Select").mapToItem(view,0,0)
      view.context="Video";wait(20)
      compare(item("Select").mapToItem(view,0,0),pos)
      tap("Down");check("Down");tap("Forward");check("Forward")
      view.width=667;view.height=375;wait(20)
      geometry("surface",10,10,355,355)
      tap("louder");check("Louder");tap("Select");check("Select")
      for (const name of ["mute","selector","back","home","play","apps","louder","quieter","Up","Down","Left","Right","Select","Rewind","Forward","Info","Captions"]) {
        const b=item(name),p=b.mapToItem(view,b.width/2,b.height/2)
        verify(b.width>=44 && b.height>=44 && p.x>=b.width/2 && p.y>=b.height/2 &&
               p.x+b.width/2<=view.width && p.y+b.height/2<=view.height,name)
      }
    }
    function test_reference() {
      geometry("mute",330,62,56,56);geometry("selector",16,62,298,56)
      geometry("surface",16,150,370,372);geometry("play",16,738,178,86)
      geometry("apps",16,638,178,86);verify(item("apps").enabled)
      compare(item("back").label,"Menu")
      geometry("back",16,538,178,86);geometry("home",208,538,178,86)
      view.context="Video";wait(20)
      geometry("Rewind",32,458,52,52);geometry("Forward",318,458,52,52)
      geometry("surface",16,150,370,372);geometry("back",16,538,178,86)
      tap("Forward");check("Forward")
      view.context="Home";wait(10);tap("padTouch");check("Select")
    }
    function test_volume() {
      geometry("louder",208,638,178,93);geometry("quieter",208,731,178,93)
      tap("louder");check("Louder");tap("quieter");check("Quieter");tap("mute");check("Mute")
      const b=item("quieter")
      mousePress(b,30,30);wait(770);mouseRelease(b,30,30)
      verify(sent.count>=2)
      for(const a of sent.signalArguments)compare(a[0],"Quieter")
      sent.clear();wait(220);compare(sent.count,0)
      view.audio="None";wait(20)
      verify(!b.enabled);verify(!item("mute").enabled)
      keyClick(Qt.Key_Plus);compare(sent.count,0)
    }
    function test_controls() {
      tap("play");check("Play");tap("back");check("Back");hold("back");check("Home")
      tap("home");tap("home");wait(320);check("Apps")
      hold("home");check("Controls");tap("home");wait(320);check("Home")
      view.arrows=true;wait(10);tap("Up");check("Up");tap("Select");check("Select")
    }
    function test_arrowRespondsOnPress() {
      view.arrows=true;wait(20)
      for (const name of ["Up","Right","Down","Left"]) {
        const b=item(name)
        mousePress(b,b.width/2,b.height/2);check(name)
        wait(60);mouseRelease(b,b.width/2,b.height/2)
        compare(sent.count,0)
      }
      hold("Select");check("Context")
    }
    function test_offline() {
      tap("home");view.linkState="OFFLINE";wait(300)
      keyClick(Qt.Key_Left);compare(sent.count,0)
      keyClick(Qt.Key_Return);compare(connectRequested.count,1)
      view.linkState="READY";wait(20)
      compare(view.sheet,false);compare(sent.count,0)
      tap("selector");verify(view.sheet);keyClick(Qt.Key_Escape);verify(!view.sheet)
    }
    function test_pad_mode() {
      view.arrows=false;view.expanded=false;tap("selector");wait(50);tap("preferences");wait(50);verify(view.expanded)
      tap("padMode");verify(view.arrows);tap("padBackground");verify(view.padBackground)
      tap("padBackground");keyClick(Qt.Key_Escape);wait(200)
      const b=item("Left")
      mousePress(b,25,25);wait(680);mouseRelease(b,25,25)
      verify(sent.count>=2)
      for(const row of sent.signalArguments)compare(row[0],"Left")
      sent.clear();wait(220);compare(sent.count,0)
      tap("apps");check("Apps")
      keyClick(Qt.Key_Escape);check("Back")
    }
    function test_keys() {
      for (let pair of [[Qt.Key_Return,"Select"],[Qt.Key_Backspace,"Back"],[Qt.Key_Home,"Home"],[Qt.Key_Up,"Up"],[Qt.Key_Space,"Play"],[Qt.Key_C,"Controls"],[Qt.Key_A,"Apps"],[Qt.Key_Plus,"Louder"],[Qt.Key_Minus,"Quieter"]]){
        keyClick(pair[0]);check(pair[1])
      }
    }
  }
}
