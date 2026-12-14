import QtQuick
import qs.Commons as Commons
import qs.Ui

BarWidget {
  id: root
  moduleName: "io.github.tcballard.tvremote"
  implicitWidth: button.implicitWidth
  implicitHeight: button.implicitHeight
  Commons.Translations { id: strings; directory: Qt.resolvedUrl("i18n") }
  BarIconButton {
    id: button
    anchors.fill: parent
    bar: root.bar
    text: "\u{F0502}"
    tooltipText: strings.t("title")
    onPressed: if (root.bar) root.bar.run("omarchy-shell tvremote toggle")
  }
}
