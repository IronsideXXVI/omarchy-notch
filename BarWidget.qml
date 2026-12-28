import QtQuick
import qs.Commons
import qs.Commons as Commons
import qs.Ui
import "Model.js" as Model

BarWidget {
  id: root
  moduleName: "ironsidexxvi.notch"

  readonly property var notchService: bar && bar.shell && typeof bar.shell.serviceFor === "function"
    ? bar.shell.serviceFor("ironsidexxvi.notch") : null

  // Writable properties so `omarchy agent look plugin . --set notchHidden=true`
  // can inspect every visual state cleanly without a live service.
  property bool notchHidden: false
  property bool supported: true
  property bool pluginLoaded: true
  property string monitorName: "eDP-1"
  property int notchRows: 74
  property int activeWidth: 3024
  property int activeHeight: notchHidden ? 1890 : 1964
  property int logicalWidth: 1512
  property int logicalHeight: notchHidden ? 945 : 982
  property real refreshRate: 120
  property int bitdepth: 10
  property string colorManagement: "hdr"

  property bool popupOpen: false

  readonly property bool hideWhenUnsupported: root.setting("hideWhenUnsupported", true)
  readonly property bool showOsdSetting: root.setting("showOsd", true)

  readonly property bool effectiveHidden: notchService && notchService.initialized
    ? notchService.notchHidden : root.notchHidden
  readonly property bool effectiveSupported: notchService && notchService.initialized
    ? notchService.supported : root.supported
  readonly property bool effectivePluginLoaded: notchService && notchService.initialized
    ? notchService.pluginLoaded : root.pluginLoaded
  readonly property string effectiveMonitor: notchService && notchService.initialized
    ? notchService.monitorName : root.monitorName
  readonly property int effectiveNotchRows: notchService && notchService.initialized
    ? notchService.notchRows : root.notchRows
  readonly property int effectiveActiveWidth: notchService && notchService.initialized
    ? notchService.activeWidth : root.activeWidth
  readonly property int effectiveActiveHeight: notchService && notchService.initialized
    ? notchService.activeHeight : root.activeHeight
  readonly property int effectiveLogicalWidth: notchService && notchService.initialized
    ? notchService.logicalWidth : root.logicalWidth
  readonly property int effectiveLogicalHeight: notchService && notchService.initialized
    ? notchService.logicalHeight : root.logicalHeight
  readonly property real effectiveRefreshRate: notchService && notchService.initialized
    ? notchService.activeRefreshHz : root.refreshRate
  readonly property int effectiveBitdepth: notchService && notchService.initialized
    ? notchService.bitdepth : root.bitdepth
  readonly property string effectiveColorManagement: notchService && notchService.initialized
    ? notchService.colorManagement : root.colorManagement

  readonly property bool shouldShowWidget: !hideWhenUnsupported || effectiveSupported || !effectivePluginLoaded

  function close() {
    popupOpen = false
  }

  function syncServiceSettings() {
    if (notchService) {
      notchService.showOsd = root.showOsdSetting
    }
  }

  function triggerToggle() {
    if (notchService) {
      notchService.toggle()
    } else if (root.bar) {
      root.bar.run("omarchy-notch toggle")
    }
  }

  function triggerRebuild() {
    root.popupOpen = false
    if (notchService) {
      notchService.rebuildPlugin()
    } else if (root.bar) {
      root.bar.run("omarchy-notch rebuild")
    }
  }

  onNotchServiceChanged: syncServiceSettings()
  onShowOsdSettingChanged: syncServiceSettings()
  Component.onCompleted: syncServiceSettings()

  visible: shouldShowWidget
  implicitWidth: shouldShowWidget ? button.implicitWidth : 0
  implicitHeight: shouldShowWidget ? button.implicitHeight : 0

  Commons.Translations {
    id: strings
    directory: Qt.resolvedUrl("i18n")
  }

  readonly property string physicalResText: Model.formatResolution(
    root.effectiveActiveWidth, root.effectiveActiveHeight, Commons.I18n.formatNumber)
  readonly property string logicalResText: Model.formatResolution(
    root.effectiveLogicalWidth, root.effectiveLogicalHeight, Commons.I18n.formatNumber)
  readonly property string displaySummaryText: Model.formatRefreshAndColor(
    root.effectiveRefreshRate, root.effectiveBitdepth, root.effectiveColorManagement, Commons.I18n.formatNumber)

  readonly property string modeBadgeText: !root.effectivePluginLoaded
    ? strings.t("mode.pluginUnavailable")
    : (!root.effectiveSupported
      ? strings.t("mode.unsupported")
      : (root.effectiveHidden ? strings.t("mode.notchFree") : strings.t("mode.fullPanel")))

  readonly property string safeTooltipText: Model.sanitizePlainText(
    !root.effectivePluginLoaded
      ? strings.t("tooltip.pluginUnavailable")
      : (!root.effectiveSupported
        ? strings.t("tooltip.unsupported")
        : (root.effectiveHidden
          ? strings.t("tooltip.hidden").arg(root.physicalResText)
          : strings.t("tooltip.shown").arg(root.physicalResText))),
    160)

  WidgetButton {
    id: button
    anchors.fill: parent
    bar: root.bar
    text: Model.iconForState(root.effectiveHidden, root.effectiveSupported, root.effectivePluginLoaded)
    active: root.effectiveHidden && root.effectiveSupported && root.effectivePluginLoaded
    activeColor: Commons.Color.accent
    dimmed: !root.effectiveSupported || !root.effectivePluginLoaded
    tooltipText: root.safeTooltipText
    onPressed: function(mouseButton) {
      if (mouseButton === Qt.RightButton) {
        root.popupOpen = !root.popupOpen
      } else if (mouseButton === Qt.LeftButton) {
        if (!root.effectivePluginLoaded || !root.effectiveSupported) {
          root.popupOpen = !root.popupOpen
        } else {
          root.triggerToggle()
        }
      }
    }
  }

  PopupCard {
    id: popup
    anchorItem: root
    bar: root.bar
    owner: root
    open: root.popupOpen
    contentWidth: popup.fittedContentWidth(Style.space(288))
    contentHeight: popup.fittedContentHeight(column.implicitHeight)

    Column {
      id: column
      width: parent.width
      spacing: Style.space(10)

      Row {
        width: parent.width
        spacing: Style.space(8)

        PlainText {
          text: Model.iconForState(root.effectiveHidden, root.effectiveSupported, root.effectivePluginLoaded)
          color: root.effectiveHidden ? Commons.Color.accent : Commons.Color.popups.text
          font.pixelSize: Style.font.iconLarge
          anchors.verticalCenter: parent.verticalCenter
        }

        Column {
          width: parent.width - Style.space(28)
          spacing: Style.space(2)
          anchors.verticalCenter: parent.verticalCenter

          PlainText {
            text: strings.t("title")
            font.pixelSize: Style.font.subtitle
            font.bold: true
            width: parent.width
            elide: Text.ElideRight
          }

          PlainText {
            text: root.modeBadgeText
            color: root.effectiveHidden ? Commons.Color.accent : Qt.darker(Commons.Color.popups.text, 1.35)
            font.pixelSize: Style.font.bodySmall
            width: parent.width
            elide: Text.ElideRight
          }
        }
      }

      PanelSeparator {
        foreground: Commons.Color.popups.text
      }

      Column {
        width: parent.width
        spacing: Style.space(6)
        visible: root.effectiveSupported && root.effectivePluginLoaded

        Row {
          width: parent.width
          spacing: Style.space(8)

          PlainText {
            text: strings.t("popup.resolutionLabel")
            color: Qt.darker(Commons.Color.popups.text, 1.45)
            font.pixelSize: Style.font.bodySmall
            width: Style.space(84)
          }

          PlainText {
            text: strings.t("popup.resolutionValue")
              .arg(root.physicalResText)
              .arg(root.logicalResText)
            font.pixelSize: Style.font.bodySmall
            width: parent.width - Style.space(92)
            elide: Text.ElideRight
          }
        }

        Row {
          width: parent.width
          spacing: Style.space(8)

          PlainText {
            text: strings.t("popup.notchBandLabel")
            color: Qt.darker(Commons.Color.popups.text, 1.45)
            font.pixelSize: Style.font.bodySmall
            width: Style.space(84)
          }

          PlainText {
            text: (root.effectiveHidden
              ? strings.tn("popup.notchBandOff", root.effectiveNotchRows)
              : strings.tn("popup.notchBandActive", root.effectiveNotchRows))
              .arg(Commons.I18n.formatNumber(root.effectiveNotchRows))
            font.pixelSize: Style.font.bodySmall
            width: parent.width - Style.space(92)
            elide: Text.ElideRight
          }
        }

        Row {
          width: parent.width
          spacing: Style.space(8)

          PlainText {
            text: strings.t("popup.displayLabel")
            color: Qt.darker(Commons.Color.popups.text, 1.45)
            font.pixelSize: Style.font.bodySmall
            width: Style.space(84)
          }

          PlainText {
            text: root.displaySummaryText
            font.pixelSize: Style.font.bodySmall
            width: parent.width - Style.space(92)
            elide: Text.ElideRight
          }
        }
      }

      PlainText {
        visible: !root.effectivePluginLoaded
        width: parent.width
        wrapMode: Text.WordWrap
        text: strings.t("popup.pluginMissingHint")
        color: Qt.darker(Commons.Color.popups.text, 1.35)
        font.pixelSize: Style.font.bodySmall
      }

      Button {
        visible: root.effectiveSupported && root.effectivePluginLoaded
        width: parent.width
        bordered: true
        active: root.effectiveHidden
        text: root.effectiveHidden ? strings.t("action.showFull") : strings.t("action.hideNotch")
        iconText: root.effectiveHidden ? Model.ICON_FULL : Model.ICON_NOTCH_FREE
        foreground: Commons.Color.popups.text
        onClicked: {
          root.popupOpen = false
          root.triggerToggle()
        }
      }

      Button {
        visible: !root.effectivePluginLoaded
        width: parent.width
        bordered: true
        text: strings.t("action.rebuild")
        foreground: Commons.Color.popups.text
        onClicked: root.triggerRebuild()
      }
    }
  }
}
