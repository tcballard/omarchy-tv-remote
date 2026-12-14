pragma ComponentBehavior: Bound
import QtQuick

// Only loaded after the user chooses to create a request. The only value a
// controller copies is the public key, on an explicit press of the copy button.
Flickable {
  id: panel
  objectName: "pairPanel"
  required property var controller
  readonly property bool ready: controller.setupState === "request"
  readonly property bool compact: height < 430
  property bool copied: false
  property bool rejecting: false
  property bool pasting: false
  clip: true
  contentHeight: Math.max(height, form.implicitHeight + 24)
  boundsBehavior: Flickable.StopAtBounds

  // Support incomplete input while typing, but require an exact, single-line
  // private IPv4 endpoint and public key before enabling Connect. The helper
  // separately verifies the key, account and existing host pin.
  function plausible(value, complete) {
    if (typeof value !== "string" || value.length > 143 || /[^\x20-\x7e]/.test(value)) return false
    const prefix = "omarchy-tv-v1 "
    if (value.length <= prefix.length) return !complete && prefix.startsWith(value)
    if (!value.startsWith(prefix)) return false
    const parts = value.slice(prefix.length).split(" ")
    const endpoint = parts[0].split("@")
    if (!/^[a-z_][a-z0-9_-]{0,31}$/.test(endpoint[0])) return false
    if (endpoint.length === 1) return !complete && parts.length === 1
    if (endpoint.length !== 2 || endpoint[0] === "root") return false
    const ip = endpoint[1].split(".")
    if (ip.length > 4) return false
    for (let i=0; i<ip.length; ++i) {
      if (i === ip.length-1 && ip[i] === "") return !complete && parts.length === 1
      if (!/^(0|[1-9][0-9]{0,2})$/.test(ip[i]) || Number(ip[i]) > 255) return false
    }
    if (ip.length < 4) return !complete && parts.length === 1
    if (!(ip[0]==="10" || (ip[0]==="172" && Number(ip[1])>=16 && Number(ip[1])<=31) ||
          (ip[0]==="192" && ip[1]==="168"))) return false
    if (parts.length === 1) return !complete
    if (parts.length === 2) return !complete && "ssh-ed25519".startsWith(parts[1])
    return parts.length === 3 && parts[1] === "ssh-ed25519" &&
           /^[A-Za-z0-9+/]{0,68}$/.test(parts[2]) && (!complete || parts[2].length === 68)
  }
  function validReply(value) { return plausible(value, true) }
  function clearDraft() {
    if (reply.activeFocus) Qt.inputMethod.hide()
    reply.clear()
    copied = false
  }
  function reject() {
    if (rejecting || !ready) return
    rejecting = true
    clearDraft()
    controller.pairInvalid()
  }
  function pasteReply() {
    if (!ready || rejecting) return
    pasting = true
    reply.clear()
    reply.paste()
    // The TV's terminal may include its final line ending in the selection.
    const value = reply.text.replace(/\r?\n$/, "")
    pasting = false
    if (!validReply(value)) reject()
    else reply.text = value
  }
  onReadyChanged: if (!ready) clearDraft()
  Component.onDestruction: clearDraft()

  component Label: Text {
    width: form.width
    textFormat: Text.PlainText
    wrapMode: Text.WordWrap
    font.family: panel.controller.family
    font.pixelSize: 14
    color: panel.controller.fg
  }
  component Action: RemoteButton {
    required property string title
    label: panel.controller.catalog.t(title)
    property bool primary: false
    accent: panel.controller.accent
    line: panel.controller.line
    foreground: !enabled ? panel.controller.unavailable : primary ? accent : panel.controller.fg
    material: primary && enabled ? Qt.tint(panel.controller.key,Qt.alpha(accent,.16)) : panel.controller.key
    motion: panel.controller.animate
    contrast: panel.controller.contrast
    height: 46
    Label {
      anchors.centerIn: parent
      width: parent.width-8
      horizontalAlignment: Text.AlignHCenter
      wrapMode: Text.NoWrap
      fontSizeMode: Text.HorizontalFit; minimumPixelSize: 11
      color: parent.foreground
      text: parent.label
    }
  }
  TextEdit {
    id: source
    visible: false
    readOnly: true
    textFormat: TextEdit.PlainText
    text: panel.ready ? panel.controller.publicKey : ""
  }
  Column {
    id: form
    width: Math.min(540,panel.width-32)
    x: Math.floor((panel.width-width)/2)
    y: Math.max(12,Math.floor((panel.height-implicitHeight)/2))
    spacing: panel.compact ? 8 : 14
    Label {
      text: panel.controller.catalog.t("pairTitle")
      font.weight: Font.DemiBold
      font.pixelSize: 19
      color: panel.controller.accent
    }
    Label {
      text: panel.controller.catalog.t(panel.ready ? "pairShare" :
          panel.controller.setupState === "creating" ? "pairCreating" : "pairSaving")
    }
    Action {
      objectName: "pairCopy"
      visible: panel.ready
      enabled: visible && source.text.length === 80
      width: form.width
      title: panel.copied ? "pairCopied" : "copyPublic"
      onTap: {
        source.selectAll()
        source.copy()
        source.deselect()
        panel.copied = true
      }
    }
    Label {
      visible: panel.ready
      text: panel.controller.catalog.t("pairTrust")
    }
    Rectangle {
      visible: panel.ready
      width: form.width
      height: width >= 440 ? 76 : 110
      color: panel.controller.face
      border.color: reply.activeFocus ? panel.controller.accent : panel.controller.line
      Label {
        visible: !reply.text && !reply.preeditText
        x:10; y:9
        width: parent.width-20
        text: panel.controller.catalog.t("pairPlaceholder")
        color: panel.controller.sub
      }
      TextEdit {
        id: reply
        objectName: "pairReply"
        anchors.fill: parent
        anchors.margins: 10
        clip: true
        textFormat: TextEdit.PlainText
        wrapMode: TextEdit.WrapAnywhere
        font.family: panel.controller.family
        font.pixelSize: 13
        color: panel.controller.fg
        selectionColor: panel.controller.accent
        selectedTextColor: panel.controller.base
        activeFocusOnTab: true
        Accessible.name: panel.controller.catalog.t("pairPlaceholder")
        inputMethodHints: Qt.ImhNoAutoUppercase | Qt.ImhSensitiveData | Qt.ImhNoPredictiveText | Qt.ImhLatinOnly
        onTextChanged: if (text && panel.ready && !panel.pasting && !panel.plausible(text,false)) panel.reject()
        Keys.priority: Keys.BeforeItem
        Keys.onPressed: event => {
          if (event.matches(StandardKey.Paste)) {
            event.accepted = true
            if (!event.isAutoRepeat) panel.pasteReply()
          } else if (event.key===Qt.Key_Enter || event.key===Qt.Key_Return) {
            event.accepted = true
            if (!event.isAutoRepeat && connect.enabled) connect.forceActiveFocus()
          }
        }
      }
    }
    Row {
      spacing: 8
      width: form.width
      readonly property int unit: Math.floor((width-2*spacing)/3)
      Action {
        objectName:"pairCancel"
        title:"Cancel"
        width:panel.ready ? parent.unit : parent.width
        onTap: { panel.clearDraft(); panel.controller.pairCancel() }
      }
      Action {
        objectName:"pairPaste"
        title:"Paste"
        width:parent.unit
        visible:panel.ready
        onTap:panel.pasteReply()
      }
      Action {
        id:connect
        objectName:"pairConnect"
        title:"pairConnect"
        width:parent.unit
        visible:panel.ready
        enabled:visible && panel.validReply(reply.text)
        primary:true
        onTap: if (enabled) panel.controller.pairSubmit(reply.text)
      }
    }
  }
}
