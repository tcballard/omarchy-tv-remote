import QtQuick
import Quickshell
import Quickshell.Io
import Quickshell.Wayland
import qs.Commons
import qs.Commons as Commons

Item {
  id: root
  property var shell: null
  property var manifest: null
  property bool shown: false
  readonly property bool locked: !!(shell && shell.sessionLocked)
  onLockedChanged: if (locked && shown) closeRemote()
  property string linkState: "IDLE"
  property bool closing: false
  property string keyboardToken: ""
  property string keyboardMode: ""
  function editorState(grant,opened) {
    if (shown && !locked && link.running && linkState==="READY" && grant && grant===keyboardToken)
      link.write((opened?"Edit ":"Dismiss ")+grant+"\n")
  }
  signal typed(bool ok)
  function sendText(value, submit) {
    if (locked || !shown || !link.running || linkState!=="READY" || !keyboardToken ||
        !value || value.length>192 || /[\x00-\x1f\x7f-\x9f\u2028\u2029]/.test(value)) {
      typed(false)
      return
    }
    try {
      link.write("Text "+keyboardToken+" "+(submit?"1":"0")+" "+encodeURIComponent(value)+"\n")
    } catch(e) { typed(false) }
  }
  property string activeContext: "Home"
  property int playbackControls: -1
  property string sound: "None"
  property var tvColors: []
  property var prefs: ({})
  property bool everReady: false
  property int retries: 0
  onLinkStateChanged: {
    if (linkState !== "UNPAIRED" && (setupState || pairError)) cancelPair()
    if (linkState !== "CONNECTING") opening.stop()
    if (linkState === "READY") everReady=true
    else { keyboardToken=""; keyboardMode=""; activeContext="Home"; playbackControls=-1; sound="None"; tvColors=[] }
  }
  // A peer can send READY and immediately exit. Only a continuous
  // connection earns a new retry budget. A drop stops this timer.
  Timer {
    interval: 5000
    running: root.shown && root.linkState==="READY" && root.retries>0
    onTriggered: root.retries=0
  }
  Timer {
    id: retry
    interval: Math.min(5000,250*Math.pow(2,root.retries-1))
    onTriggered: if (root.shown && root.linkState==="OFFLINE") root.connectTV(true)
  }
  // The bridge has its own nine-second connection deadline. Also recover
  // if launching the client failed before it could write a status line.
  Timer {
    id: opening
    interval: 11000
    onTriggered: {
      if (!root.shown || root.closing || root.linkState !== "CONNECTING") return
      root.linkState = "ERROR"
      if (link.running) link.running = false
    }
  }
  readonly property string client: decodeURIComponent(String(Qt.resolvedUrl("bin/tv-link")).replace(/^file:\/\//, ""))

  // Pairing is a local, interactive operation. Never expose the request
  // or the TV reply through IPC, command arguments or a status message.
  property string setupState: ""
  property string publicKey: ""
  property string pairError: ""
  readonly property bool canPair: shown && !locked && !closing && linkState === "UNPAIRED"
  function beginPair() {
    if (!canPair || setupState) return
    pairError = ""
    setupState = "creating"
  }
  function cancelPair() {
    if (pairWorker.item) pairWorker.item.stop()
    publicKey = ""
    pairError = ""
    setupState = ""
  }
  function failPair(reason) {
    cancelPair()
    if (canPair) pairError = reason
  }
  function finishPair(value) {
    if (!canPair || setupState !== "request" || !pairWorker.item) return
    if (!surface.item?.controllerView.validReply(value)) {
      failPair("invalidReply")
      return
    }
    setupState = "pinning"
    publicKey = ""
    pairWorker.item.pin(value)
  }
  Loader {
    id: pairWorker
    active: root.setupState !== ""
    onLoaded: if (root.canPair && root.setupState === "creating") item.start()
    sourceComponent: Component {
      Item {
        id: worker
        readonly property string helper: decodeURIComponent(String(Qt.resolvedUrl("bin/pair")).replace(/^file:\/\//, ""))
        property string candidate: ""
        property string reply: ""
        property bool invalid: false
        property bool sent: false
        property bool cancelled: false
        function current(phase) {
          return !cancelled && root.canPair && pairWorker.item === worker && root.setupState === phase
        }
        function start() {
          deadline.restart()
          init.running = true
        }
        function pin(value) {
          reply = value
          deadline.restart()
          save.stdinEnabled = true
          save.running = true
        }
        function stop() {
          cancelled = true
          deadline.stop()
          candidate = reply = ""
          save.stdinEnabled = false
          if (init.running) init.running = false
          if (save.running) save.running = false
        }
        Timer {
          id: deadline
          interval: 12000
          onTriggered: if (worker.current("creating") || worker.current("pinning")) root.failPair("pairFailed")
        }
        Process {
          id: init
          command: [worker.helper, "init"]
          stderr: SplitParser { onRead: () => {} }
          stdout: SplitParser {
            onRead: data => {
              if (!worker.current("creating")) return
              if (worker.candidate || data.length !== 80 || !/^ssh-ed25519 [A-Za-z0-9+/]{68}$/.test(data))
                worker.invalid = true
              else worker.candidate = data
            }
          }
          onExited: code => {
            if (!worker.current("creating")) return
            deadline.stop()
            if (code !== 0 || worker.invalid || !worker.candidate) {
              root.failPair("pairFailed")
              return
            }
            root.publicKey = worker.candidate
            worker.candidate = ""
            root.setupState = "request"
          }
        }
        Process {
          id: save
          command: [worker.helper, "pin-stdin"]
          stdout: SplitParser { onRead: () => {} }
          stderr: SplitParser { onRead: () => {} }
          onStarted: {
            if (!worker.current("pinning") || !worker.reply) return
            write(worker.reply + "\n")
            worker.reply = ""
            worker.sent = true
            stdinEnabled = false
          }
          onExited: code => {
            if (!worker.current("pinning")) return
            if (code !== 0 || !worker.sent) {
              root.failPair("pairFailed")
              return
            }
            root.cancelPair()
            root.connectTV()
          }
        }
      }
    }
  }

  function openRemote() {
    if (locked) return "locked"
    if (!shown) {
      linkState = "CONNECTING"
      shown = true
      connectTV()
    }
    return "ok"
  }
  function statusRemote() { return shown ? linkState : "CLOSED" }
  function toggleRemote() {
    if (!shown) return openRemote()
    closeRemote()
    return "ok"
  }
  function closeRemote() {
    if (!shown) return
    cancelPair()
    retry.stop()
    opening.stop()
    retries=0
    everReady=false
    closing = closing || link.running
    shown = false
    linkState = "IDLE"
    link.stdinEnabled = false
    if (closing) stopDelay.restart()
  }
  function connectTV(retrying = false) {
    if (locked || !shown || closing || link.running || setupState) return
    retry.stop()
    if (!retrying) retries=0
    stopDelay.stop()
    linkState = "CONNECTING"
    opening.restart()
    link.stdinEnabled = true
    link.running = true
  }
  function sendKey(name) {
    if (locked || !shown || !link.running || linkState !== "READY") return
    if (["Apps", "Back", "BrowserBack", "BrowserForward", "Captions", "ChannelDown", "ChannelUp", "Context", "Controls", "Down", "Forward", "Guide", "Home", "Info", "Left", "Louder", "Mute", "Next", "Play", "Previous", "Queue", "Quieter", "Refresh", "Rewind", "Right", "Rotate", "Select", "Up"].indexOf(name) !== -1)
      link.write(name + "\n")
  }
  IpcHandler {
    target: "tvremote"
    // Read the version from the loaded service, even if its manifest has just changed.
    function runtimeVersion(): string { return "0.8.2" }
    function status(): string { return root.statusRemote() }
    function toggle(): string { return root.toggleRemote() }
    function open(): string { return root.openRemote() }
    function close(): string { root.closeRemote(); return "ok" }
  }
  Commons.Translations { id: strings; directory: Qt.resolvedUrl("i18n") }
  Timer {
    id: stopDelay
    interval: 1200
    onTriggered: {
      if (link.running) link.running = false
      else {
        root.closing = false
        if (root.shown) root.connectTV()
      }
    }
  }
  Process {
    id: link
    command: [root.client, "--ui-v2"]
    running: false
    stdout: SplitParser {
      onRead: data => {
        const code = data.trim()
        if (!root.shown || root.closing) return
        if (root.linkState==="READY" && /^Keyboard (off|[a-f0-9]{12}( (masked|pin|keypad|search|query))?)$/.test(code)) {
          const parts=code.split(" ")
          root.keyboardMode=parts[2]||""
          root.keyboardToken=parts[1]==="off"?"":parts[1]
        } else if (root.linkState==="READY" && ["Typed","Rejected"].includes(code)) {
          root.typed(code==="Typed")
        } else if (root.linkState==="READY" && /^STATE (Home|Video|Music|Live|Photos|Browser) (Muted|Sound|None)( ([0-9]|[1-5][0-9]|6[0-3]))?$/.test(code)) {
          const parts=code.split(" ")
          root.activeContext=parts[1]
          root.sound=parts[2]
          root.playbackControls=parts.length===4 ? Number(parts[3]) : -1
        } else if (root.linkState==="READY" && /^THEME( #[0-9a-fA-F]{6}){3}$/.test(code)) {
          root.tvColors=code.split(" ").slice(1)
        } else if (["READY","OFFLINE","UNTRUSTED","UNPAIRED","ERROR"].includes(code))
          root.linkState = code
      }
    }
    onExited: {
      stopDelay.stop()
      opening.stop()
      if (root.closing) {
        root.closing = false
        if (root.shown) Qt.callLater(root.connectTV)
        return
      }
      if (!root.shown) return
      if (root.linkState === "READY" || root.linkState === "CONNECTING") {
        root.linkState = "OFFLINE"
      }
      if (root.shown && root.everReady && root.linkState==="OFFLINE" && root.retries<5) {
        root.retries++
        retry.restart()
      }
    }
  }

  // Release both the Wayland surface and SSH connection between uses.
  Loader {
    id: surface
    active: root.shown
    sourceComponent: Component {
      Item {
        property alias controllerView: controller
        PanelWindow {
          id: panel
          RemoteLayout {
            id: layout
            screenWidth: panel.screen?.width || 375
            screenHeight: panel.screen?.height || 667
          }
          anchors { top: true; right: true }
          margins { top: layout.top; right: layout.right }
          implicitWidth: layout.panelWidth
          implicitHeight: layout.panelHeight
          exclusionMode: ExclusionMode.Ignore
          WlrLayershell.namespace: "omarchy-tv-remote"
          WlrLayershell.layer: WlrLayer.Overlay
          // Follow Omarchy's KeyboardPanel. Acquire focus on map so that
          // shortcuts work immediately, then let other desktop apps be clicked.
          property bool primed: false
          onBackingWindowVisibleChanged: {
            primed = false
            if (backingWindowVisible) prime.restart()
          }
          Timer { id: prime; interval: 75; onTriggered: panel.primed = true }
          WlrLayershell.keyboardFocus: !root.shown ? WlrKeyboardFocus.None :
            layout.fullscreen || controller.editing || !primed ? WlrKeyboardFocus.Exclusive : WlrKeyboardFocus.OnDemand
          visible: root.shown
          color: Commons.Color.popups.background
          Remote {
            anchors.fill: parent
            id: controller
            catalog: strings
            setupState: root.setupState
            publicKey: root.publicKey
            pairError: root.pairError
            onPairStart: root.beginPair()
            onPairCancel: root.cancelPair()
            onPairSubmit: value => root.finishPair(value)
            onPairInvalid: root.failPair("invalidReply")
            inputGrant: root.keyboardToken
            inputMode: root.keyboardMode
            onEditorState:(grant,opened)=>root.editorState(grant,opened)
            onSendText: (value,submit)=>root.sendText(value,submit)
            Connections {
              target: root
              function onTyped(ok) { controller.textResult(ok) }
            }
            shellBackground: Commons.Color.popups.background
            shellForeground: Commons.Color.popups.text
            shellAccent: Commons.Color.accent
            shellMuted: Commons.Color.muted
            family: Style.font.family
            motion: Style.duration(100)/100
            framed: !layout.fullscreen
            linkState: root.linkState
            context: root.activeContext
            playbackControls: root.playbackControls
            audio: root.sound
            tvPalette: root.tvColors
            Component.onCompleted: {
              for (const key in root.prefs) this[key]=root.prefs[key]
              forceActiveFocus()
            }
            Component.onDestruction: root.prefs=({arrows,padBackground,contrast,reduce,sensitivityLevel,speed,themeMode})
            rtl: Commons.I18n.rightToLeft
            onCloseRequested: root.closeRemote()
            onReconnect: root.connectTV()
            onSendKey: name => root.sendKey(name)
          }
        }
      }
    }
  }
}
