pragma ComponentBehavior: Bound
import QtQuick

Rectangle {
  id: root
  required property var catalog
  required property string linkState
  property string context: "Home"
  // -1 means this context has no capability report. Browser and Video
  // share Play (1) and paused (32), with context-specific navigation bits.
  property int playbackControls: -1
  readonly property string playSymbol: playbackControls < 0 || !(playbackControls & 1) ? "Play" : (playbackControls & 32) ? "Resume" : "Pause"
  property string audio: "None"
  property var tvPalette: []
  property bool rtl: false
  property real motion: 1
  property bool sheet: false
  property bool expanded: false
  property bool arrows: true
  property bool padBackground: false
  // Omarchy boot artwork, tinted to the active palette.
  component Mark: Image {
    height: width
    sourceSize: Qt.size(96,96)
    source: "data:image/svg+xml;charset=utf-8," + encodeURIComponent("<svg fill=\"none\" height=\"1200\" viewBox=\"0 0 1200 1200\" width=\"1200\" xmlns=\"http://www.w3.org/2000/svg\"><path clip-rule=\"evenodd\" d=\"m1200 1200h-480v-80h400v-1040h-479.996v160h-400v720h720v-720h-80v-80h159.996v880h-400v160h-640v-1200h1200zm-1120-80h480v-80h-400l.004-400h-80.004zm0-560h80.004v-400h400v-80h-480.004z\" fill=\"#9ece6a\" fill-rule=\"evenodd\"/></svg>".replace("#9ece6a",root.accent.toString()))
  }
  property bool contrast: false
  property bool reduce: false
  property int sensitivityLevel: 1
  property int speed: 1
  property int themeMode: 0
  property string flash: ""
  readonly property bool online: linkState === "READY"
  readonly property bool busy: linkState === "CONNECTING"
  readonly property real animate: reduce ? 0 : motion
  readonly property bool landscape: width>height && width>=480
  readonly property bool themed: themeMode===2 && tvPalette.length===3
  readonly property bool tokyo: themeMode===1
  property color shellBackground: "#100f17"
  property color shellForeground: "#e5dfef"
  property color shellAccent: "#c2aaf4"
  property color shellMuted: "#9993ad"
  property string family: "monospace"
  property bool framed: false
  readonly property color base: contrast ? "#000" : themed ? tvPalette[0] : tokyo ? "#1a1b26" : shellBackground
  readonly property color fg: contrast ? "#fff" : themed ? tvPalette[2] : tokyo ? "#c0caf5" : shellForeground
  readonly property color accent: contrast ? fg : themed ? tvPalette[1] : tokyo ? "#7aa2f7" : shellAccent
  readonly property color sub: contrast ? "#ddd" : themed || tokyo ? Qt.tint(base,Qt.alpha(fg,.72)) : shellMuted
  readonly property color unavailable: Qt.tint(base,Qt.alpha(fg,contrast ? .67 : .38))
  readonly property color face: Qt.tint(base,Qt.alpha(fg,.048))
  readonly property color key: Qt.tint(base,Qt.alpha(fg,.092))
  readonly property color line: Qt.tint(base,Qt.alpha(fg,.20))
  readonly property var rows: ({
    Home:[], Video:["Rewind","Info","Captions","Forward"],
    Music:["Previous","Info","Queue","Next"], Live:["ChannelDown","Guide","Captions","ChannelUp"],
    Photos:["Previous","Info","Rotate","Next"], Browser:["BrowserBack","Keyboard","Refresh","BrowserForward"]
  })
  readonly property var actions: online ? (rows[context] || []) : []
  readonly property string device: catalog.t("device")
  signal closeRequested()
  signal reconnect()
  property string setupState: ""
  property string publicKey: ""
  property string pairError: ""
  property bool showGuide: false
  readonly property bool pairing: linkState === "UNPAIRED" && setupState !== ""
  signal pairStart()
  signal pairCancel()
  signal pairSubmit(string value)
  signal pairInvalid()
  function validReply(value) { return pairing && !!setup.item?.validReply(value) }
  onPairingChanged: {
    showGuide=false
    forceActiveFocus()
  }
  signal sendKey(string name)
  signal sendText(string value, bool submit)
  property string inputGrant: ""
  property string inputMode: ""
  property string editingGrant: ""
  property bool masked: true
  property bool pinField: false
  property bool searchField: false
  signal editorState(string grant,bool opened)
  property bool editing: false
  property bool sending: false
  property bool textError: false
  readonly property bool canType: online && inputGrant!==""
  function openEditor() {
    if (!canType || sheet || editing) return
    cancel()
    textError=false
    editingGrant=inputGrant
    pinField=inputMode==="pin" || inputMode==="keypad"
    searchField=inputMode==="search" || inputMode==="query"
    masked=!searchField
    editing=true
    // Switching from the two PIN buttons to the four browser buttons can
    // otherwise leave Insert and Search stacked until the next frame.
    editorActions.forceLayout()
    editorState(editingGrant,true)
    draft.forceActiveFocus()
    Qt.inputMethod.show()
  }
  function closeEditor() {
    if (!editing) return
    sendTimeout.stop()
    sending=false
    editorState(editingGrant,false)
    editingGrant=""
    editing=false
    forceActiveFocus()
    Qt.inputMethod.hide()
    draft.clear()
  }
  function deliver(submit) {
    if (!editing || !canType || sending || !draft.valid) return
    sending=true
    sendTimeout.restart()
    sendText(draft.text,submit && !pinField)
    draft.clear()
  }
  function textResult(ok) {
    if (!sending) return
    sendTimeout.stop()
    sending=false
    closeEditor()
    if (!ok) { textError=true; warning.restart() }
  }
  onInputGrantChanged: {
    if(editing) closeEditor()
    autoEditor.restart()
  }
  Timer {
    id:autoEditor;interval:35
    onTriggered:if(root.online && root.inputGrant && ["pin","masked","search"].includes(root.inputMode)) root.openEditor()
  }
  Timer {id:sendTimeout;interval:5000;onTriggered:root.textResult(false)}
  Timer {id:warning;interval:3500;onTriggered:root.textError=false}
  color: base
  border.width: framed ? 2 : 0
  border.color: accent
  focus: true
  function supported(name) {
    if (!online) return false
    if (name==="Keyboard") return canType
    if (!["Up","Right","Down","Left","Select","Context","Back","Home","Apps","Controls","Play",
          "Quieter","Louder","Mute"].includes(name) && !actions.includes(name)) return false
    if (name==="Info") return context==="Video"
    if (["Captions","Rewind","Forward"].includes(name) && context!=="Video") return false
    if (name==="Refresh") return context==="Browser"
    if (name==="BrowserBack" || name==="BrowserForward") {
      const bit = name==="BrowserBack" ? 2 : 4
      return context==="Browser" && (playbackControls<0 || (playbackControls & bit)!==0)
    }
    if (["Mute","Louder","Quieter"].includes(name)) return audio!=="None"
    if (playbackControls<0) return true
    if (name==="Play") return (playbackControls & 1)!==0
    if (name==="Rewind" || name==="Forward") return (playbackControls & 3)===3
    if (name==="Captions") return (playbackControls & 5)===5
    return true
  }
  function press(name) {
    if (editing || !supported(name)) return
    flash=name
    reset.restart()
    sendKey(name)
  }
  function homeTap() {
    if (doubleTap.running) { doubleTap.stop(); press("Apps") }
    else doubleTap.start()
  }
  function cancel() {
    doubleTap.stop()
    reset.stop()
    flash=""
  }
  onSheetChanged: {
    cancel()
    if (!sheet) {
      expanded=false
      forceActiveFocus()
    } else {
      options.contentY=0
      preferences.forceActiveFocus()
    }
  }
  onLinkStateChanged: { closeEditor(); cancel(); sheet=false; showGuide=false; forceActiveFocus() }
  Timer { id: doubleTap; interval: 250; onTriggered: root.press("Home") }
  Timer { id: reset; interval: 105; onTriggered: root.flash="" }
  Keys.onPressed: event => {
    if (pairing) {
      if (event.key===Qt.Key_Escape || event.key===Qt.Key_Back) {
        event.accepted=true
        if (!event.isAutoRepeat) pairCancel()
      } else if (event.modifiers===Qt.ControlModifier && event.key===Qt.Key_W) {
        event.accepted=true
        if (!event.isAutoRepeat) closeRequested()
      }
      return
    }
    if (editing) {
      if (event.key===Qt.Key_Escape || event.key===Qt.Key_Back) {
        event.accepted=true
        if(!sending) closeEditor()
      }
      return
    }
    if (event.key===Qt.Key_K && event.modifiers===Qt.ControlModifier) {
      event.accepted=true
      openEditor()
      return
    }
    if (event.modifiers===Qt.ControlModifier && [Qt.Key_W,Qt.Key_Comma].includes(event.key)) {
      event.accepted=true
      if (!event.isAutoRepeat) {
        if (event.key===Qt.Key_W) closeRequested()
        else if (online) sheet=!sheet
      }
      return
    }
    if (event.modifiers & (Qt.AltModifier|Qt.ControlModifier|Qt.MetaModifier)) return
    let name=""
    switch(event.key){
      case Qt.Key_Escape: case Qt.Key_Back:
        event.accepted=true
        if (!event.isAutoRepeat) { if(sheet)sheet=false;else if(online && !(event.modifiers & Qt.ShiftModifier))press("Back");else closeRequested() }
        return
      case Qt.Key_Return: case Qt.Key_Enter: name="Select";break
      case Qt.Key_Space: name="Play";break
      case Qt.Key_Home: name="Home";break
      case Qt.Key_Backspace: name="Back";break
      case Qt.Key_Left: name="Left";break
      case Qt.Key_Right: name="Right";break
      case Qt.Key_Up: name="Up";break
      case Qt.Key_Down: name="Down";break
      case Qt.Key_C: name="Controls";break
      case Qt.Key_A: name="Apps";break
      case Qt.Key_M: name="Mute";break
      case Qt.Key_Minus: name="Quieter";break
      case Qt.Key_Equal: case Qt.Key_Plus: name="Louder";break
    }
    if (sheet && (name==="Down" || name==="Up")) {
      const choices = Array.from(menu.children).filter(entry => entry.visible && entry.enabled && entry.activeFocusOnTab)
      const index = choices.findIndex(entry => entry.activeFocus)
      if (choices.length) choices[(index+(name==="Down"?1:-1)+choices.length)%choices.length].forceActiveFocus()
      event.accepted=true
      return
    }
    if (!name || sheet) return
    event.accepted=true
    if (!online) { if(!busy && name==="Select" && !event.isAutoRepeat)reconnect();return }
    if (["Mute","Louder","Quieter"].includes(name) && audio==="None") return
    if (!event.isAutoRepeat || ["Left","Right","Up","Down","Quieter","Louder"].includes(name)) press(name)
  }
  component Label: Text {
    color: root.fg
    font.family: root.family
    font.pixelSize: 15
    textFormat: Text.PlainText
    elide: Text.ElideRight
    verticalAlignment: Text.AlignVCenter
  }
  component Button: RemoteButton {
    property string cmd: ""
    label: root.catalog.t(cmd)
    material: root.key
    accent: root.accent
    line: root.line
    foreground: enabled ? root.fg : root.unavailable
    contrast: root.contrast
    motion: root.animate
    symbol: cmd
    highlighted: cmd!=="" && root.flash===cmd
    width: 56; height: width
    onStart: root.forceActiveFocus()
  }
  Item {
    id: grid
    anchors.centerIn: parent
    width: Math.min(root.landscape?960:492,root.width)
    height: root.height
    visible: root.online
    enabled: visible && !root.sheet && !root.editing
    readonly property bool compact: Math.min(width,height)<=390 && Math.max(width,height)<=720
    readonly property int side: compact ? 10 : 16
    readonly property int headH: compact ? 48 : Math.min(56, Math.max(44,Math.round(width*.16)))
    readonly property int gap: compact ? 10 : root.landscape?8:width<360?9:16
    readonly property int topInset: compact ? side : root.landscape?14:Math.round(Math.min(62,Math.max(18,62-(874-height)*.2)))
    readonly property int clearance: compact ? side : root.landscape?14:Math.round(Math.min(50,Math.max(20,50-(874-height)*.14)))
    readonly property int rowW: !root.landscape ? width-2*side :
        compact ? Math.max(224,width-height-side) : Math.max(276,Math.round(width*.45))
    readonly property int middle: Math.min(110,Math.floor(rowW*.334),Math.max(76,Math.floor(height*.18)))
    readonly property int outer: Math.round(middle*84/110)
    Item {
      id: header
      width: grid.rowW; height: grid.headH
      x: root.landscape?grid.width-width-grid.side:grid.side
      y: grid.topInset
      readonly property int stride: height + grid.gap
      readonly property bool showMute: !root.canType || width >= (root.framed ? 3 : 2)*stride + 120
      readonly property int count: (root.framed ? 1 : 0) + (showMute ? 1 : 0) + (root.canType ? 1 : 0)
      Button {
        id: selector
        objectName:"selector"
        cmd:"device"; symbol:"";label:root.device
        x: 0
        width: parent.width-header.stride*header.count; height: parent.height
        onTap: root.sheet=true
        Item {
          anchors.fill: parent
          Mark { visible:parent.width>=154; x: parent.width<200 ? 10 : 16; anchors.verticalCenter: parent.verticalCenter; width: parent.width<200 ? 17 : 21 }
          Label {
            objectName:"deviceLabel"
            anchors.verticalCenter: parent.verticalCenter
            x: parent.width<154 ? 7 : Math.round((parent.width-width)/2)
            width: parent.width-(parent.width<154 ? 35 : parent.width<200 ? 66 : 82)
            font.pixelSize: Math.min(17, Math.max(11,Math.floor(width/6.5)))
            fontSizeMode: Text.HorizontalFit
            minimumPixelSize: 10
            font.weight: Font.DemiBold
            text: root.device
            horizontalAlignment: Text.AlignHCenter
          }
          Glyph {
            anchors.right: parent.right; anchors.rightMargin: parent.width<200 ? 10 : 16
            anchors.verticalCenter: parent.verticalCenter
            width: 15; symbol: "Chevron"; ink: root.sub
            visible: !root.busy
          }
          Rectangle {
            visible: root.busy; width: 9;height: 9;color: root.accent
            anchors.right:parent.right;anchors.rightMargin:18;anchors.verticalCenter:parent.verticalCenter
            SequentialAnimation on opacity {
              running: root.busy && root.animate>0
              loops: Animation.Infinite
              NumberAnimation { from:.3; to:1; duration:240*root.animate }
              NumberAnimation { from:1; to:.3; duration:240*root.animate }
            }
          }
        }
      }
      Button {
        objectName:"keyboard";cmd:"Keyboard"
        visible:root.canType;enabled:visible
        width:parent.height;x:selector.width+grid.gap
        onTap:root.openEditor()
      }
      Button {
        objectName:"mute";cmd:"Mute";width:parent.height;iconSize:23
        visible:header.showMute
        x:parent.width-width-(root.framed ? header.stride : 0)
        enabled:visible && root.online && root.audio!=="None"
        symbol:root.audio==="Muted"?"Muted":"Mute"
        label:root.catalog.t(root.audio==="Muted"?"Unmute":"Mute")
        foreground:!enabled?root.unavailable:root.audio==="Muted"?root.accent:root.fg
        onTap:root.press(cmd)
      }
      Button {
        objectName:"closePanel";cmd:"Close";anchors.right:parent.right
        width:parent.height;iconSize:20
        visible:root.framed;enabled:visible
        onTap:root.closeRequested()
      }
    }
    Rectangle {
      id: pad
      objectName: "surface"
      x:grid.side
      y:root.landscape?grid.topInset:header.y+header.height+(grid.compact ? grid.gap : Math.round(Math.min(32,Math.max(16,32-(874-grid.height)*.08))))
      width: root.landscape ? header.x-2*grid.side : grid.rowW
      height: (root.landscape ? grid.height-grid.clearance : transport.y-grid.gap)-y
      color: root.padBackground ? root.face : root.arrows ? "transparent" : Qt.tint(root.base,Qt.alpha(root.fg,.026))
      border.color: root.contrast ? root.fg : root.line
      border.width: root.contrast ? 2 : root.padBackground || !root.arrows ? 1 : 0
      readonly property int actionHeight: height < 260 ? 56 : 64
      Glyph {
        id: swipeCue
        visible: !root.arrows
        // Only show an arrow as feedback after a gesture. The idle graphic
        // must not look like four buttons whose taps would send Select.
        readonly property int direction: ["Up","Right","Down","Left"].indexOf(root.flash)
        width: 38
        x: Math.round((pad.width-width)/2)
        y: Math.round((pad.height-(root.actions.length?pad.actionHeight:0)-height)/2)-15
        symbol: direction>=0 ? "Up" : "Pad"
        rotation: Math.max(0,direction)*90
        ink: direction>=0 || root.flash==="Select" ? root.accent : root.sub
      }
      Label {
        visible: !root.arrows
        y: swipeCue.y+swipeCue.height+8
        x: 8; width: parent.width-16
        horizontalAlignment: Text.AlignHCenter
        color: root.sub; font.pixelSize: 14
        fontSizeMode: Text.HorizontalFit; minimumPixelSize: 11
        text: root.catalog.t("hint")
      }
      GesturePad {
        Accessible.role: Accessible.Button
        Accessible.name: root.catalog.t("pad")
        Accessible.description: root.catalog.t("hint")
        Accessible.onPressAction: if(enabled)root.press("Select")
        anchors.fill:parent
        visible:!root.arrows && root.online
        enabled: visible && !root.sheet
        sensitivity:[.75,1,1.3][root.sensitivityLevel]
        repeatFactor:[.8,1,1.35][root.speed]
        onAction: name=>root.press(name)
      }
      Item {
        id: directions
        visible: root.arrows && root.online
        anchors.fill:parent
        // Keep the pad stable as playback controls appear. On short screens
        // move the arrows up to preserve a separate 44 px contextual row.
        readonly property int usable: height-pad.actionHeight
        readonly property int preferred: root.framed ? 100 : Math.max(75,Math.floor((usable-pad.actionHeight-2)/3))
        readonly property real step: Math.max(50,Math.min(100,preferred,Math.floor((Math.min(width,usable)-20)/3)))
        readonly property real centerY: Math.min(height/2,height-pad.actionHeight-1-step*1.5)
        Repeater {
          model:["Up","Right","Down","Left","Select"]
          delegate: Button {
            required property int index
            required property string modelData
            objectName:modelData; cmd:modelData; symbol:index===4?"":"Up"
            rotation:index<4?90*index:0
            width:Math.max(44,directions.step-6)
            x:(directions.width-width)/2+[0,1,0,-1,0][index]*directions.step
            y:directions.centerY-height/2+[-1,0,1,0,0][index]*directions.step
            id: direction
            material: index===4 ? Qt.tint(root.key,Qt.alpha(root.accent,.16)) : root.key
            iconSize: Math.min(32,width*.42)
            activateOnPress:index!==4
            allowHold:true
            longMs: index===4 ? 450 : 380
            onTap:root.press(cmd)
            onHold:{
              if(index===4) root.press("Context")
              else {root.press(cmd); heldArrow.start()}
            }
            onReleaseHold:heldArrow.stop()
            onTrackingChanged:if(!tracking)heldArrow.stop()
            Timer {
              id:heldArrow
              interval:[165,120,90][root.speed]
              repeat:true
              onTriggered:if(direction.tracking && root.online && !root.sheet && !root.editing)root.press(direction.cmd);else stop()
            }
            Label {
              visible:direction.index===4
              anchors.centerIn:parent
              color:root.accent
              font.pixelSize:Math.min(16,Math.max(11,parent.width*.21))
              font.weight:Font.DemiBold
              text:root.catalog.t("Select")
            }
          }
        }
      }
      Item {
        id: contextRow
        anchors.fill:parent
        property var buttons:[]
        enabled:root.actions.length>0 && root.online
        opacity:enabled?1:0
        Behavior on opacity {NumberAnimation{duration:180*root.animate;easing.type:Easing.OutCubic}}
        Connections {
          target:root
          function onActionsChanged() {if(root.actions.length)contextRow.buttons=root.actions}
        }
        Component.onCompleted:buttons=root.actions
        // A disabled contextual key must not become a tap on the pad below.
        MouseArea {
          anchors { left:parent.left; right:parent.right; bottom:parent.bottom }
          height:pad.actionHeight
        }
        Repeater {
          model:contextRow.buttons
          delegate: Button {
            required property int index
            required property string modelData
            cmd:modelData
            objectName:cmd
            tile:false;width:52;iconSize:27
            enabled:root.supported(cmd)
            foreground:enabled?root.fg:root.unavailable
            x:Math.round(grid.outer/2+index*(pad.width-grid.outer)/3-width/2)
            y:pad.height-pad.actionHeight
            onTap:if(cmd==="Keyboard")root.openEditor();else root.press(cmd)
          }
        }
      }
    }
    Item {
      id:transport
      x:header.x; width:grid.rowW
      readonly property int gap: grid.compact || grid.height<700 ? 10 : 14
      readonly property int unit: Math.min(grid.compact && root.landscape ? 96 : 86,Math.floor((root.landscape ? grid.height-grid.clearance-header.y-header.height-3*gap : grid.height*.31)/3))
      readonly property int col: Math.floor((width-gap)/2)
      height:3*unit+2*gap
      y:grid.height-height-grid.clearance
      component KeyTile: Button {
        width: transport.col
        height: transport.unit
        enabled: root.online
        iconSize: Math.min(30,height*.46)
      }
      KeyTile {
        objectName:"back";cmd:"Back";foreground:root.accent
        symbol:"";label:root.catalog.t("Menu")
        Label {
          anchors.centerIn:parent
          text:root.catalog.t("Menu").toUpperCase()
          color:root.accent
          font.pixelSize:Math.min(18,parent.height*.27)
          font.letterSpacing:1.5
          font.weight:Font.DemiBold
        }
        allowHold:true;enabled:true
        onTap:if(root.online)root.press(cmd);else root.closeRequested()
        onHold:if(root.online)root.press("Home")
      }
      KeyTile {
        objectName:"home";cmd:"Home";anchors.right:parent.right;symbol:""
        Mark { anchors.centerIn:parent; width:parent.iconSize }
        allowHold:true
        onTap:root.homeTap()
        onHold:{doubleTap.stop();root.press("Controls")}
      }
      KeyTile {
        objectName:"apps";cmd:"Apps";symbol:"";y:transport.unit+transport.gap
        onTap:root.press(cmd)
        Label {
          anchors.centerIn:parent
          text:parent.label
          font.pixelSize:Math.min(16,parent.height*.25)
        }
      }
      KeyTile {
        objectName:"play";cmd:"Play";anchors.bottom:parent.bottom
        enabled:root.supported(cmd)
        symbol:root.playSymbol;label:root.catalog.t(symbol)
        onTap:root.press(cmd)
      }
      component VolumeKey: Button {
        width:transport.col
        iconSize:Math.min(30,height*.46)
        id:volume
        anchors.right:parent.right
        height:transport.unit+transport.gap/2
        enabled:root.online && root.audio!=="None"
        allowHold:true
        longMs:380
        onTap:root.press(cmd)
        onHold:{root.press(cmd);repeatVolume.start()}
        onReleaseHold:repeatVolume.stop()
        onTrackingChanged:if(!tracking)repeatVolume.stop()
        Timer {
          id:repeatVolume
          interval:155; repeat:true
          onTriggered:if(volume.tracking)root.press(volume.cmd);else stop()
        }
      }
      VolumeKey {objectName:"louder";cmd:"Louder";y:transport.unit+transport.gap}
      VolumeKey {objectName:"quieter";cmd:"Quieter";anchors.bottom:parent.bottom}
    }
  }
  Flickable {
    id: connection
    objectName: "connection"
    anchors.fill: parent
    anchors.margins: root.framed ? 4 : 0
    visible: !root.online && !root.pairing
    enabled: visible && !root.sheet
    clip: true
    contentHeight: Math.max(height, welcome.implicitHeight + 32)
    boundsBehavior: Flickable.StopAtBounds
    Column {
      id: welcome
      width: Math.min(444, connection.width-40)
      x: (connection.width-width)/2
      y: Math.max(16,Math.round((connection.height-implicitHeight)/2))
      spacing: connection.height<410 ? 9 : 16
      Mark { width: connection.height<410?28:42; anchors.horizontalCenter:parent.horizontalCenter }
      Label {
        text: root.catalog.t("title")
        width: parent.width; horizontalAlignment: Text.AlignHCenter
        font.pixelSize: 20; font.weight: Font.DemiBold
        fontSizeMode: Text.HorizontalFit; minimumPixelSize: 15
      }
      Label {
        objectName:"connectionStatus"
        text:root.catalog.t(root.linkState)
        width:parent.width;horizontalAlignment:Text.AlignHCenter
        color:root.accent;font.pixelSize:16
      }
      Label {
        objectName:"connectionHelp"
        text:root.catalog.t(({UNPAIRED:root.showGuide?"pair":"pairIntro",UNTRUSTED:"trust",ERROR:"error",IDLE:"idle",CONNECTING:"connecting"})[root.linkState] || "offline")
        width:parent.width
        color:root.sub;wrapMode:Text.WordWrap;font.pixelSize:14
        horizontalAlignment:Text.AlignHCenter
      }
      Label {
        objectName:"pairError"
        visible:root.linkState==="UNPAIRED" && root.pairError!=="" && !root.showGuide
        text:root.catalog.t(root.pairError || "pairFailed")
        width:parent.width
        color:root.accent;wrapMode:Text.WordWrap;font.pixelSize:14
        horizontalAlignment:Text.AlignHCenter
      }
      Row {
        visible:root.linkState==="UNPAIRED"
        enabled:visible
        spacing:10; width:parent.width
        Button {
          objectName:"pairStart"
          cmd:"pairStart";symbol:""
          width:Math.floor((parent.width-10)/2);height:50
          material: Qt.tint(root.key,Qt.alpha(root.accent,.16))
          onTap:if(enabled)root.pairStart()
          Label {anchors.centerIn:parent;text:parent.label;color:root.accent;font.pixelSize:14}
        }
        Button {
          objectName:"pairGuide"
          cmd:root.showGuide?"hideGuide":"pairGuide";symbol:""
          width:Math.floor((parent.width-10)/2);height:50
          onTap:root.showGuide=!root.showGuide
          Label {anchors.centerIn:parent;text:parent.label;font.pixelSize:14}
        }
      }
      Rectangle {
        visible:root.linkState==="UNPAIRED" && root.showGuide
        width:parent.width; height:44
        color:root.face
        Label { objectName:"pairCommand"; anchors.centerIn:parent; text:"bin/pair init";color:root.accent }
      }
      Label {
        objectName:"pinHelp"
        visible:root.linkState==="UNPAIRED" && root.showGuide
        text:root.catalog.t("pinHost")
        width:parent.width
        color:root.sub;wrapMode:Text.WordWrap;font.pixelSize:14
        horizontalAlignment:Text.AlignHCenter
      }
      Row {
        spacing:10; width:parent.width
        Button {
          objectName:"closeRemote"
          cmd:"Close";symbol:""
          width:root.busy?parent.width:Math.floor((parent.width-10)/2);height:50
          onTap:root.closeRequested()
          Label {anchors.centerIn:parent;text:parent.label;font.pixelSize:14}
        }
        Button {
          objectName:"retry"
          cmd:"retry";symbol:""
          visible:!root.busy;enabled:visible
          width:Math.floor((parent.width-10)/2);height:50
          material: root.linkState==="UNPAIRED" ? root.key : Qt.tint(root.key,Qt.alpha(root.accent,.16))
          onTap:root.reconnect()
          Label {anchors.centerIn:parent;text:parent.label;color:root.linkState==="UNPAIRED" ? root.fg : root.accent;font.pixelSize:14}
        }
      }
    }
  }
  Loader {
    id: setup
    objectName:"pairLoader"
    anchors.fill:parent
    anchors.margins:root.framed ? 4 : 0
    active:root.pairing
    sourceComponent:Component { PairPanel { controller:root } }
  }
  Rectangle {
    id:shade
    anchors.fill:parent
    visible:root.sheet || opacity>0
    enabled:root.sheet
    opacity:root.sheet ? 1:0
    color:"#80000000"
    Behavior on opacity {NumberAnimation {duration:root.animate*120}}
    MouseArea {anchors.fill:parent;onClicked:root.sheet=false}
    Rectangle {
      width:Math.min(480,parent.width);height:Math.min(parent.height-10,menu.implicitHeight+30)
      anchors.horizontalCenter:parent.horizontalCenter
      y:root.sheet ? shade.height-height:shade.height
      Behavior on y {NumberAnimation {duration:root.animate*(root.sheet?260:140);easing.type:Easing.OutCubic}}
      color:root.base
      border.width:2; border.color:root.accent
      MouseArea {anchors.fill:parent}
      Flickable {
        id: options
        anchors.fill:parent;anchors.margins:14
        clip:true;contentHeight:menu.implicitHeight;boundsBehavior:Flickable.StopAtBounds
        Column {
          id:menu
          width:parent.width;spacing:grid.compact?5:6
          component Entry: Rectangle {
            required property string title
            property string detail:""
            signal selected()
            width:menu.width;height:grid.compact?44:48
            color:click.pressed || click.containsMouse || activeFocus ? Qt.tint(root.base,Qt.alpha(root.accent,.18)) : root.face
            Accessible.role:Accessible.Button
            Accessible.name:title+" "+detail
            Accessible.onPressAction:selected()
            activeFocusOnTab:true
            Keys.onPressed: event => {
              if ([Qt.Key_Return,Qt.Key_Enter,Qt.Key_Space].includes(event.key)) {
                event.accepted=true
                if (!event.isAutoRepeat) selected()
              }
            }
            onActiveFocusChanged: {
              if (!activeFocus) return
              if (y<options.contentY) options.contentY=y
              else if (y+height>options.contentY+options.height) options.contentY=y+height-options.height
            }
            border.color:activeFocus || click.containsMouse ? root.accent : root.line
            Label {x:14;height:parent.height;width:parent.width-value.width-36;text:parent.title;color:root.fg}
            Label {id:value;anchors.right:parent.right;anchors.rightMargin:14;height:parent.height;text:parent.detail;color:root.accent;font.pixelSize:14}
            MouseArea {
              id:click;hoverEnabled:true;anchors.fill:parent;cursorShape:Qt.PointingHandCursor
              onClicked:{parent.forceActiveFocus();parent.selected()}
            }
          }
          Entry {title:root.device;detail:root.catalog.t(root.linkState);onSelected:root.sheet=false}
          Entry {id:preferences;objectName:"preferences";title:root.catalog.t("preferences");detail:root.catalog.t(root.expanded?"hide":"show");onSelected:root.expanded=!root.expanded}
          Entry {objectName:"padBackground";visible:root.expanded;title:root.catalog.t("padBackground");detail:root.catalog.t(root.padBackground?"yes":"no");onSelected:root.padBackground=!root.padBackground}
          Entry {objectName:"padMode";visible:root.expanded;title:root.catalog.t("mode");detail:root.catalog.t(root.arrows?"buttons":"swipe");onSelected:root.arrows=!root.arrows}
          Entry {visible:root.expanded;title:root.catalog.t("sensitivity");detail:root.catalog.t(["low","normal","high"][root.sensitivityLevel]);onSelected:root.sensitivityLevel=(root.sensitivityLevel+1)%3}
          Entry {visible:root.expanded;title:root.catalog.t("speed");detail:root.catalog.t(["slow","normal","fast"][root.speed]);onSelected:root.speed=(root.speed+1)%3}
          Entry {visible:root.expanded;title:root.catalog.t("palette");detail:root.catalog.t(["local","tokyo","match"][root.themeMode]);onSelected:root.themeMode=(root.themeMode+1)%3}
          Entry {visible:root.expanded;title:root.catalog.t("contrast");detail:root.catalog.t(root.contrast?"yes":"no");onSelected:root.contrast=!root.contrast}
          Entry {visible:root.expanded;title:root.catalog.t("reduce");detail:root.catalog.t(root.reduce?"yes":"no");onSelected:root.reduce=!root.reduce}
          Entry {objectName:"closeOptions";title:root.catalog.t("Close");onSelected:root.closeRequested()}
          Entry {title:root.catalog.t("done");onSelected:root.sheet=false}
        }
      }
    }
  }

  Rectangle {
    visible: root.textError && !root.sheet
    anchors.centerIn: parent
    width:Math.min(parent.width-12,390);height:60
    color:root.key;border.color:root.accent
    Label {anchors.centerIn:parent;font.pixelSize:14;text:root.catalog.t("failed")}
  }
  Rectangle {
    visible:root.editing
    anchors.fill:parent
    color:"#b0000000"
    MouseArea {anchors.fill:parent;onClicked:if(!root.sending)root.closeEditor()}
    Rectangle {
      id: editor
      anchors.horizontalCenter:parent.horizontalCenter
      width:Math.min(parent.width,480);height:156
      color:root.base;border.color:root.accent
      MouseArea {anchors.fill:parent}
      Rectangle {
        id:box
        x:10;y:10;width:parent.width-20;height:48
        color:root.face;border.color:draft.activeFocus?root.accent:root.line
        Label {
          anchors.fill:parent;anchors.leftMargin:12
          visible:!draft.text && !draft.preeditText
          color:root.sub;text:root.catalog.t(root.pinField?"pin":root.searchField?"YouTubeSearch":"draft")
        }
        TextInput {
          id:draft
          objectName:"draft"
          anchors.fill:parent;anchors.leftMargin:12;anchors.rightMargin:root.searchField?80:12
          echoMode:root.masked || root.pinField ? TextInput.Password : TextInput.Normal
          passwordCharacter:"●"
          passwordMaskDelay:0
          maximumLength:root.pinField?6:512
          readonly property bool valid:root.pinField ? /^[0-9]{6}$/.test(text) : text.length>0 && text.length<=192 && !/[\x00-\x1f\x7f-\x9f\u2028\u2029]/.test(text)
          Accessible.name:root.catalog.t(root.pinField?"pin":root.searchField?"YouTubeSearch":"draft")
          font.family:root.family;font.pixelSize:17
          color:root.fg;selectionColor:root.accent;selectedTextColor:root.base
          verticalAlignment:TextInput.AlignVCenter
          clip:true;selectByMouse:true;readOnly:root.sending
          inputMethodHints:Qt.ImhNoAutoUppercase | Qt.ImhSensitiveData | Qt.ImhNoPredictiveText | (root.pinField ? Qt.ImhDigitsOnly : 0) | (root.masked ? Qt.ImhHiddenText : 0)
          onAccepted:root.deliver(true)
        }
        RemoteButton {
          objectName:"showDraft"; visible:root.searchField; enabled:visible && !root.sending
          anchors.right:parent.right
          width:76;height:parent.height
          label:root.catalog.t(root.masked?"show":"hide")
          tile:false; symbol:""; motion:root.animate;material:root.face
          accent:root.accent;line:root.line;foreground:root.accent
          Label {anchors.centerIn:parent;text:parent.label;color:root.accent}
          onTap:{ root.masked=!root.masked; draft.forceActiveFocus() }
        }
      }
      Row {
        id:editorActions
        y:68;x:10;spacing:6
        Repeater {
          model:root.pinField?["Cancel","Insert"]:["Cancel","Paste","Insert","Search"]
          delegate: RemoteButton {
            required property string modelData
            objectName:modelData
            label:root.catalog.t(root.pinField && modelData==="Insert"?"unlock":root.searchField && modelData==="Search"?"submitSearch":modelData)
            width:Math.floor((editor.width-(root.pinField?26:38))/(root.pinField?2:4));height:46
            motion:root.animate;contrast:root.contrast
            accent:root.accent;line:root.line;material:root.key
            foreground:!enabled?root.unavailable:modelData==="Search"?root.accent:root.fg
            enabled:root.editing && !root.sending && (modelData==="Cancel" || (modelData==="Paste"?draft.canPaste:draft.valid))
            Label {anchors.centerIn:parent;text:parent.label;color:parent.foreground;font.pixelSize:14}
            onTap:{
              if(modelData==="Cancel")root.closeEditor()
              else if(modelData==="Paste"){draft.forceActiveFocus();draft.paste()}
              else root.deliver(modelData==="Search")
            }
          }
        }
      }
      Label {
        x:10;y:115;height:38;width:parent.width-20;font.pixelSize:13
        color:root.sub;wrapMode:Text.WordWrap
        text:root.catalog.t(root.sending?"sending":root.pinField?"pinHint":draft.text && !draft.valid?"invalid":root.searchField?"searchHint":"textHint")
      }
    }
  }
}
