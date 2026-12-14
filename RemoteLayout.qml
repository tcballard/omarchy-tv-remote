import QtQuick

// All dimensions are logical pixels. Re-evaluate on output changes and
// rotation without replacing the controller or restarting its connection.
QtObject {
  required property int screenWidth
  required property int screenHeight

  readonly property bool fullscreen: screenWidth <= 540 ||
                                     (screenHeight <= 520 && screenWidth <= 960)
  readonly property bool portraitTablet: !fullscreen && screenWidth < screenHeight
  readonly property bool wide: !fullscreen && screenHeight < 600
  readonly property int edge: fullscreen ? 0 : 12
  readonly property int bar: fullscreen ? 0 : Math.min(42, Math.round(screenHeight * .08))
  readonly property int panelHeight: fullscreen ? screenHeight :
    Math.min(screenHeight - bar - edge, portraitTablet ? 900 : 764)
  readonly property int panelWidth: fullscreen ? screenWidth :
    Math.min(screenWidth - edge * 2, wide ? Math.round(panelHeight * 1.86) :
      portraitTablet ? Math.min(492, Math.round(panelHeight * .62)) :
      Math.min(424, Math.max(344, Math.round(panelHeight * .58))))
  readonly property int right: portraitTablet ? Math.floor((screenWidth-panelWidth)/2) : edge
  readonly property int top: portraitTablet ? Math.max(bar, Math.floor((screenHeight-panelHeight)/2)) : bar
}
