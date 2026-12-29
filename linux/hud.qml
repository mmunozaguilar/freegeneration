import QtQuick
import QtQuick.Controls.Basic

// Menú HUD flotante compacto estilo OptiScaler: se abre/cierra con Ctrl+Alt+O, Insert o Escape.
Window {
    id: win
    readonly property var p: backend.profile
    readonly property var game: backend.game
    readonly property var colors: game.colors
    readonly property color base: colors.base
    readonly property color raised: colors.raised
    readonly property color line: colors.line
    readonly property color accent: colors.accent
    readonly property color ink: colors.text
    readonly property color soft: colors.soft
    readonly property bool hasGame: game.key !== ""
    readonly property bool isLive: backend.live.key !== "" && backend.live.key === game.key
    readonly property bool isPaused: backend.paused

    property int page: 0
    readonly property var stats: isLive ? backend.live : ({})
    onPageChanged: scroll.contentY = 0
    onActiveFocusItemChanged: {
        if (!activeFocusItem || !scroll || !activeFocusItem.activeFocusOnTab) return
        const y = activeFocusItem.mapToItem(content, 0, 0).y
        if (y < scroll.contentY) scroll.contentY = Math.max(0, y - 8)
        else if (y + activeFocusItem.height > scroll.contentY + scroll.height)
            scroll.contentY = Math.min(scroll.contentHeight - scroll.height, y + activeFocusItem.height - scroll.height + 8)
    }
    Shortcut { sequence: "Ctrl+Tab"; onActivated: win.page = (win.page + 1) % 3 }
    title: "freegeneration HUD"
    width: capa ? screen.width : 360
    height: capa ? screen.height : panel.height
    minimumWidth: 340
    minimumHeight: 480
    x: 24
    y: 24
    visible: false
    color: "transparent"
    flags: Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint | Qt.Tool

    // En Plasma va en la capa de arriba, como la interpolación: una ventana normal quedaría debajo de ella.
    // La capa ocupa la pantalla y el panel se arrastra dentro; ventana.py deja pasar los clics fuera del panel.
    property var capa: null
    Component.onCompleted: {
        if (kde && Qt.platform.pluginName.startsWith("wayland")) try {
            capa = Qt.createQmlObject(`import QtQuick
                import org.kde.layershell as LS
                QtObject {
                    Component.onCompleted: {
                        win.LS.Window.scope = "freegeneration-hud"
                        win.LS.Window.layer = LS.Window.LayerOverlay
                        win.LS.Window.anchors = LS.Window.AnchorTop | LS.Window.AnchorBottom | LS.Window.AnchorLeft | LS.Window.AnchorRight
                        win.LS.Window.exclusionZone = -1
                        win.LS.Window.keyboardInteractivity = LS.Window.KeyboardInteractivityOnDemand
                        win.LS.Window.wantsToBeOnActiveScreen = true
                    }
                }`, win, "capa")
        } catch (e) { console.warn("HUD sin capa propia:", e) } // falta layer-shell-qt: ventana normal
        visible = true
    }

    Shortcut { sequence: "Insert"; context: Qt.ApplicationShortcut; onActivated: win.close() }
    Shortcut { sequence: "Escape"; context: Qt.ApplicationShortcut; onActivated: win.close() }

    // ------------------------------------------------------------ controles

    component Tip: HoverHandler { // la explicación al pasar el ratón, también sobre lo que está en gris
        id: over
        property string of
        property ToolTip box: ToolTip {
            parent: over.parent; text: tips[over.of] ?? ""
            delay: 400; visible: over.hovered && text !== ""
            // encima; si no cabe, debajo: nunca bajo el puntero, que parpadearía
            onAboutToShow: y = parent.mapToItem(null, 0, 0).y > implicitHeight + 12 ? -implicitHeight - 4 : parent.height + 4
            padding: 10; contentWidth: Math.min(290, words.implicitWidth)
            contentItem: Text { id: words; text: over.box.text; color: win.ink; font.pixelSize: 12; wrapMode: Text.Wrap }
            background: Rectangle { color: win.raised; radius: 6; border.width: 1; border.color: win.line }
        }
    }

    component Chip: AbstractButton {
        id: chip
        property bool active
        property string of
        Tip { of: chip.of }
        Accessible.description: tips[of] ?? ""
        implicitHeight: 30
        padding: 0
        focusPolicy: Qt.TabFocus
        background: Rectangle {
            radius: 6
            color: chip.active ? win.accent : (chip.hovered || chip.down ? Qt.lighter(win.raised, 1.25) : win.raised)
            border.width: chip.visualFocus ? 2 : 1
            border.color: chip.visualFocus ? win.ink : (chip.active ? win.accent : Qt.rgba(win.line.r, win.line.g, win.line.b, 0.5))
        }
        contentItem: Text {
            text: chip.text
            color: chip.active ? win.base : win.ink
            font.pixelSize: 12
            font.weight: chip.active ? Font.Bold : Font.DemiBold
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }
    }

    component HudSwitch: Switch {
        id: sw
        property string key
        property string note: ""
        property bool inverted
        checked: ((win.p[key] ?? 0) === 1) !== inverted
        onToggled: backend.set(key, checked !== inverted ? 1 : 0)
        Tip { of: sw.key }
        Accessible.description: tips[key] ?? ""
        leftPadding: 0
        rightPadding: 0
        topPadding: 2
        bottomPadding: 2
        spacing: 10
        width: parent ? parent.width : 300
        indicator: Rectangle {
            x: sw.width - width
            y: Math.round((sw.height - height) / 2)
            width: 36
            height: 20
            radius: 10
            color: sw.checked ? win.accent : win.raised
            border.width: sw.visualFocus ? 2 : (sw.checked ? 0 : 1)
            border.color: sw.visualFocus ? win.ink : win.line
            Rectangle {
                x: sw.checked ? parent.width - width - 3 : 3
                y: Math.round((parent.height - height) / 2)
                width: 14
                height: 14
                radius: 7
                color: sw.checked ? win.base : win.soft
                Behavior on x { NumberAnimation { duration: 100 } }
            }
        }
        contentItem: Column {
            spacing: 1
            rightPadding: 44
            Text {
                width: parent.width - parent.rightPadding
                text: sw.text
                color: win.ink
                font.pixelSize: 13
                elide: Text.ElideRight
            }
            Text {
                visible: sw.note !== ""
                width: parent.width - parent.rightPadding
                text: sw.note
                color: win.soft
                font.pixelSize: 10
                wrapMode: Text.Wrap
            }
        }
    }

    component HudSlider: Column {
        id: hs
        property string key
        property string label
        property real from: 0
        Tip { of: hs.key }
        spacing: 3
        width: parent ? parent.width : 300
        Item {
            width: parent.width
            height: 18
            Text {
                text: hs.label
                color: win.ink
                font.pixelSize: 12
                anchors.verticalCenter: parent.verticalCenter
            }
            Text {
                text: Math.round(slider.value * 100) + " %"
                color: win.accent
                font.pixelSize: 12
                font.weight: Font.DemiBold
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
            }
        }
        Slider {
            id: slider
            width: parent.width
            height: 22
            leftPadding: 0
            rightPadding: 0
            topPadding: 0
            bottomPadding: 0
            from: hs.from
            to: 1
            stepSize: 0.05
            Accessible.name: hs.label; Accessible.description: tips[hs.key] ?? ""
            value: win.p[hs.key] ?? 0.5
            // Al arrastrar el flujo solo cambia la etiqueta. Guardar al soltar.
            property bool pendingFlow: false
            onMoved: {
                if (hs.key === "FG_FLOW_SCALE" && pressed) pendingFlow = true
                else backend.set(hs.key, value)
            }
            onPressedChanged: if (!pressed && pendingFlow) {
                pendingFlow = false
                backend.set("FG_FLOW_SCALE", value)
            }
            background: Rectangle {
                y: Math.round((slider.height - height) / 2)
                width: slider.width
                height: 4
                radius: 2
                color: win.raised
                Rectangle {
                    width: slider.visualPosition * parent.width
                    height: parent.height
                    radius: 2
                    color: win.accent
                }
            }
            handle: Rectangle {
                x: slider.visualPosition * (slider.width - width)
                y: Math.round((slider.height - height) / 2)
                width: 14
                height: 14
                radius: 7
                color: slider.pressed ? win.accent : win.ink
                border.width: slider.visualFocus ? 2 : 1
                border.color: slider.visualFocus ? win.accent : win.base
            }
        }
    }

    component HudAmount: Item { // fps, o «empty» si es 0
        id: amount
        property string key
        property string label
        property string empty: "Auto"
        property int first: 60 // el primer «+»
        readonly property int value: win.p[key] ?? 0
        Tip { of: amount.key }
        width: parent ? parent.width : 300
        height: 30
        Text {
            text: amount.label
            color: win.ink
            font.pixelSize: 12
            anchors.verticalCenter: parent.verticalCenter
        }
        Row {
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            spacing: 4
            Chip {
                width: 28; height: 26; text: "−"
                enabled: amount.value > 0
                opacity: enabled ? 1 : 0.4
                onClicked: backend.set(amount.key, Math.max(0, amount.value - 5))
            }
            TextField {
                id: targetField
                Accessible.name: amount.label; Accessible.description: tips[amount.key] ?? ""
                width: 76; height: 26
                leftPadding: 4; rightPadding: 4; topPadding: 0; bottomPadding: 0
                horizontalAlignment: TextInput.AlignHCenter
                verticalAlignment: TextInput.AlignVCenter
                color: win.ink
                font.pixelSize: 12
                font.weight: Font.DemiBold
                selectByMouse: true
                inputMethodHints: Qt.ImhDigitsOnly
                validator: RegularExpressionValidator { regularExpression: /\d{0,4}|\D*/ }
                text: {
                    const v = amount.value
                    if (activeFocus) return v ? String(v) : ""
                    return v ? v + " fps" : amount.empty
                }
                background: Rectangle {
                    radius: 5
                    color: win.raised
                    border.width: targetField.activeFocus ? 2 : 1
                    border.color: targetField.activeFocus ? win.accent : Qt.rgba(win.line.r, win.line.g, win.line.b, 0.5)
                }
                onEditingFinished: {
                    const parsed = parseInt(text) || 0
                    backend.set(amount.key, Math.max(0, Math.min(1000, parsed)))
                    focus = false
                }
            }
            Chip {
                width: 28; height: 26; text: "+"
                onClicked: backend.set(amount.key, Math.min(1000, amount.value ? amount.value + 5 : amount.first))
            }
        }
    }

    // ------------------------------------------------------------ panel

    Rectangle {
        id: panel
        objectName: "panel"
        x: win.capa ? 24 : 0
        y: win.capa ? 24 : 0
        width: win.capa ? 360 : win.width
        height: Math.min(win.screen.height - 48, 680, Math.max(520, content.implicitHeight + 28))
        radius: 12
        color: Qt.rgba(win.base.r, win.base.g, win.base.b, 0.90)
        border.width: 1
        border.color: Qt.rgba(win.accent.r, win.accent.g, win.accent.b, 0.55)
        clip: true

        Flickable {
            id: scroll
            anchors.fill: parent
            anchors.margins: 14
            contentWidth: width
            contentHeight: content.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded; parent: panel; anchors { top: parent.top; right: parent.right; bottom: parent.bottom; margins: 3 } }

            Column {
                id: content
                width: parent.width
                spacing: 10

                // Cabecera arrastrable
                Item {
                    id: header
                    width: parent.width
                    height: 44

                    DragHandler {
                        target: win.capa ? panel : null
                        xAxis { minimum: 0; maximum: Math.max(0, win.width - panel.width) }
                        yAxis { minimum: 0; maximum: Math.max(0, win.height - panel.height) }
                        onActiveChanged: if (active && !win.capa) win.startSystemMove()
                    }

                    Column {
                        anchors.left: parent.left
                        anchors.right: closeBtn.left
                        anchors.rightMargin: 8
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 2

                        Text {
                            width: parent.width
                            text: win.game.name || "freegeneration"
                            color: win.ink
                            font.pixelSize: 16
                            font.weight: Font.Bold
                            elide: Text.ElideRight
                        }

                        Row {
                            spacing: 6
                            Rectangle {
                                width: 8
                                height: 8
                                radius: 4
                                anchors.verticalCenter: parent.verticalCenter
                                color: win.isPaused ? "#f5a524" : (win.isLive && backend.live.fps ? win.accent : win.soft)
                            }
                            Text {
                                text: !win.hasGame
                                    ? "Sin juego abierto"
                                    : (win.isPaused
                                    ? "Pausado"
                                    : (win.isLive && backend.live.fps === "apagado"
                                        ? "Pausado"
                                        : (win.isLive && backend.live.fps
                                            ? win.stats.measured ? win.stats.measured + " FPS   ·   " + win.stats.hz + " Hz" : "En pantalla · " + backend.live.fps
                                            : "En espera")))
                                color: win.isPaused ? "#f5a524" : (win.isLive && backend.live.fps ? win.accent : win.soft)
                                font.pixelSize: 12
                                font.weight: Font.DemiBold
                            }
                        }
                    }

                    AbstractButton {
                        id: closeBtn
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        width: 28
                        height: 28
                        onClicked: win.close()
                        Accessible.name: "Cerrar HUD"
                        background: Rectangle {
                            radius: 6
                            color: closeBtn.hovered || closeBtn.down ? "#c42b1c" : Qt.rgba(win.raised.r, win.raised.g, win.raised.b, 0.7)
                        }
                        contentItem: Text {
                            text: "×"
                            color: win.ink
                            font.pixelSize: 18
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                        }
                    }
                }

                // Separador sutil
                Rectangle {
                    width: parent.width
                    height: 1
                    color: Qt.rgba(win.line.r, win.line.g, win.line.b, 0.35)
                }

                // Aviso si no hay juego detectado
                Rectangle {
                    visible: !win.hasGame
                    width: parent.width
                    height: noGameText.implicitHeight + 16
                    radius: 8
                    color: Qt.rgba(win.raised.r, win.raised.g, win.raised.b, 0.9)
                    border.width: 1
                    border.color: Qt.rgba(win.line.r, win.line.g, win.line.b, 0.5)
                    Text {
                        id: noGameText
                        anchors.fill: parent
                        anchors.margins: 8
                        text: "Ningún juego abierto con freegeneration. Ábrelo desde Steam/Heroic o pulsa «Abrir ajustes»."
                        color: win.soft
                        font.pixelSize: 12
                        wrapMode: Text.Wrap
                    }
                }

                // Controles del juego seleccionado
                Column {
                    width: parent.width
                    spacing: 10
                    enabled: win.hasGame
                    opacity: win.hasGame ? 1 : 0.45

                Row {
                    width: parent.width
                    spacing: 4
                    Repeater {
                        model: ["GPU", "Capt. → salida", "A " + (win.stats.hz || "—") + " Hz", "Intervalo"]
                        Column {
                            required property string modelData
                            required property int index
                            width: (parent.width - 12) / 4
                            spacing: 3
                            Text { text: modelData; font.pixelSize: 11; color: win.soft }
                            Text {
                                text: !win.stats.measured ? "—" : [win.stats.gpu, win.stats.latency + " ms", win.stats.stability, win.stats.interval + " ms"][index]
                                font.pixelSize: 13; font.bold: true; color: win.ink
                            }
                        }
                    }
                }
                // Pestañas: rayadas por debajo, para que no parezcan botones como los de abajo
                Item {
                    width: parent.width; height: 38
                    Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: win.line }
                    Repeater {
                        model: ["Fluidez", "Imagen", "FPS y más"]
                        AbstractButton {
                            id: tab
                            required property string modelData
                            required property int index
                            readonly property bool active: win.page === index
                            width: parent.width / 3; height: parent.height; x: index * width
                            text: modelData; focusPolicy: Qt.TabFocus; onClicked: win.page = index
                            Accessible.role: Accessible.PageTab
                            Accessible.description: tips["pestaña"]
                            Tip { of: "pestaña" }
                            background: Rectangle {
                                color: tab.hovered && !tab.active ? win.raised : "transparent"
                                border.width: tab.visualFocus ? 2 : 0; border.color: win.ink
                                Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 3; color: win.accent; visible: tab.active }
                            }
                            contentItem: Text {
                                text: tab.text; color: tab.active || tab.hovered ? win.ink : win.soft
                                font.pixelSize: 14; font.weight: tab.active ? Font.Bold : Font.Medium
                                horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter
                            }
                        }
                    }
                }

                Column {
                    width: parent.width; spacing: 10; visible: win.page === 0
                // Botón grande Pausar / Reanudar
                AbstractButton {
                    id: pauseBtn
                    width: parent.width
                    height: 38
                    onClicked: backend.togglePause()
                    Tip { of: "pausa" }
                    background: Rectangle {
                        radius: 8
                        color: win.isPaused ? win.accent : (pauseBtn.hovered || pauseBtn.down ? Qt.lighter(win.raised, 1.25) : win.raised)
                        border.width: 1
                        border.color: pauseBtn.visualFocus ? win.ink : (win.isPaused ? win.accent : Qt.rgba(win.accent.r, win.accent.g, win.accent.b, 0.55))
                    }
                    contentItem: Text {
                        text: win.isPaused ? "Reanudar interpolación" : "Pausar interpolación"
                        color: win.isPaused ? win.base : win.ink
                        font.pixelSize: 13
                        font.weight: Font.Bold
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                }

                // Multiplicador
                Column {
                    width: parent.width
                    spacing: 5
                    Text { text: "Multiplicador"; color: win.soft; font.pixelSize: 11; font.weight: Font.DemiBold }
                    Row {
                        id: multRow
                        width: parent.width
                        spacing: 6
                        Repeater {
                            model: [
                                { label: "1x", m: 1, auto: false },
                                { label: "2x", m: 2, auto: false },
                                { label: "3x", m: 3, auto: false },
                                { label: "4x", m: 4, auto: false },
                                { label: "5x", m: 5, auto: false },
                                { label: "6x", m: 6, auto: false },
                                { label: "Auto", m: 0, auto: true }
                            ]
                            Chip {
                                required property var modelData
                                width: Math.floor((multRow.width - 36) / 7)
                                text: modelData.label
                                of: "FG_MULTIPLIER:" + (modelData.auto ? "auto" : modelData.m)
                                active: modelData.auto
                                    ? (win.p.FG_ADAPTIVE ?? 0) > 0
                                    : (win.p.FG_ADAPTIVE ?? 0) === 0 && (win.p.FG_MULTIPLIER ?? 2) === modelData.m
                                onClicked: {
                                    if (modelData.auto) {
                                        backend.set("FG_ADAPTIVE", (win.p.FG_ADAPTIVE ?? 0) > 0 ? win.p.FG_ADAPTIVE : 1)
                                    } else {
                                        backend.set("FG_MULTIPLIER", modelData.m)
                                        backend.set("FG_ADAPTIVE", 0)
                                    }
                                }
                            }
                        }
                    }
                }

                // Modo adaptativo + Objetivo FPS
                Column {
                    width: parent.width
                    spacing: 5
                    Text { text: "Modo adaptativo"; color: win.soft; font.pixelSize: 11; font.weight: Font.DemiBold }
                    Row {
                        id: adaptRow
                        width: parent.width
                        spacing: 6
                        Repeater {
                            model: ["Fijo", "Adaptativo", "Rellenar"]
                            Chip {
                                required property int index
                                required property string modelData
                                width: Math.floor((adaptRow.width - 12) / 3)
                                text: modelData
                                of: "FG_ADAPTIVE:" + index
                                active: (win.p.FG_ADAPTIVE ?? 0) === index
                                onClicked: backend.set("FG_ADAPTIVE", index)
                            }
                        }
                    }
                    HudAmount { visible: (win.p.FG_ADAPTIVE ?? 0) > 0; key: "FG_TARGET_FPS"; label: "Objetivo FPS"; first: 120 }
                }

                // Toggles rápidos
                Column {
                    width: parent.width
                    spacing: 4
                    HudSwitch { key: "FG_PERFORMANCE"; text: "Gastar menos GPU" }
                    HudSwitch {
                        key: "FG_SMOOTH"
                        text: "Suavizar"
                        enabled: (win.p.FG_EXTRAPOLATE ?? 0) === 0
                        opacity: enabled ? 1 : 0.5
                        note: enabled ? "" : "Extrapolación la anula"
                    }
                    HudSwitch {
                        key: "FG_LOW_LATENCY"
                        text: "Baja latencia (VRR)"
                        note: "El mando responde antes. Ideal con VRR"
                    }
                    HudSwitch {
                        key: "FG_EXTRAPOLATE"
                        text: "Extrapolación (experimental)"
                        note: "El menor retraso; más fallos en bordes y giros rápidos"
                    }
                    HudSwitch {
                        objectName: "videoSwitch"
                        key: "FG_VIDEO"
                        text: "Modo vídeo / anime 24 fps"
                        note: "Ritmo constante para 24/25/30 fps"
                    }
                }

                HudSwitch { key: "FG_FREESYNC"; inverted: true; enabled: !win.p.FG_INSIDE; opacity: enabled ? 1 : 0.5; text: "Apagar FreeSync al interpolar"; note: "Solo por fuera" }
                }
                Column {
                    width: parent.width; spacing: 12; visible: win.page === 1
                    Grid {
                        width: parent.width; spacing: 5; columns: 2
                        Repeater {
                            model: ["Calidad", "Equilibrado", "Rendimiento", "Personalizado"]
                            Chip {
                                required property string modelData
                                width: (parent.width - 5) / 2; of: "perfil"
                                text: modelData; active: backend.preset === modelData
                                onClicked: backend.choose(modelData)
                            }
                        }
                    }
                // Uso de GPU (FG_BALANCE)
                Column {
                    id: balanceSection
                    objectName: "balanceSection"
                    width: parent.width
                    spacing: 5
                    Text { text: "Uso de GPU"; color: win.soft; font.pixelSize: 11; font.weight: Font.DemiBold }
                    Row {
                        id: balanceRow
                        objectName: "balanceRow"
                        width: parent.width
                        spacing: 5
                        Repeater {
                            model: ["Manual", "Auto", "Ahorro"]
                            Chip {
                                required property int index
                                required property string modelData
                                width: Math.floor((balanceRow.width - 10) / 3)
                                text: modelData
                                of: "FG_BALANCE:" + index
                                active: (win.p.FG_BALANCE ?? 0) === index
                                onClicked: backend.set("FG_BALANCE", index)
                            }
                        }
                    }
                }
                // Sliders
                Column {
                    width: parent.width
                    spacing: 8
                    HudSlider { key: "FG_FLOW_SCALE"; label: "Flujo"; from: 0.25 }
                    HudSlider { key: "FG_UI_THRESHOLD"; label: "Protección HUD"; from: 0 }
                    HudSlider {
                        key: "FG_SHARPEN"; label: "Nitidez (RCAS)"; from: 0
                    }
                }

                // Escalado
                Column {
                    width: parent.width
                    spacing: 5
                    opacity: (win.p.FG_INSIDE ?? 0) === 1 ? 0.5 : 1
                    enabled: (win.p.FG_INSIDE ?? 0) === 0
                    Text { text: "Agrandar"; color: win.soft; font.pixelSize: 11; font.weight: Font.DemiBold }
                    Grid {
                        id: scaleGrid
                        objectName: "scaleGrid"
                        width: parent.width
                        columns: 3
                        spacing: 5
                        Repeater {
                            model: ["No", "Rápido", "FGNet", "Híbrido", "Entero", "Anime"]
                            Chip {
                                required property int index
                                required property string modelData
                                width: Math.floor((scaleGrid.width - 10) / 3)
                                text: modelData
                                of: "FG_SCALE:" + index
                                active: (win.p.FG_SCALE ?? 0) === index
                                onClicked: backend.set("FG_SCALE", index)
                            }
                        }
                    }
                }

                // Relación de aspecto
                Column {
                    id: aspectSection
                    objectName: "aspectSection"
                    width: parent.width
                    spacing: 5
                    enabled: !win.p.FG_INSIDE && (win.p.FG_SCALE ?? 0) > 0
                    opacity: enabled ? 1 : 0.5
                    Text { text: "Relación de aspecto"; color: win.soft; font.pixelSize: 11; font.weight: Font.DemiBold }
                    Row {
                        id: aspectRow
                        objectName: "aspectRow"
                        width: parent.width
                        spacing: 5
                        Repeater {
                            model: ["Mantener", "Llenar", "Estirar"]
                            Chip {
                                required property int index
                                required property string modelData
                                width: Math.floor((aspectRow.width - 10) / 3)
                                text: modelData
                                of: "FG_ASPECT:" + index
                                active: (win.p.FG_ASPECT ?? 0) === index
                                onClicked: backend.set("FG_ASPECT", index)
                            }
                        }
                    }
                }

                HudSwitch {
                    objectName: "cursorScaleSwitch"
                    key: "FG_CURSOR_SCALE"
                    enabled: !win.p.FG_INSIDE && (win.p.FG_SCALE ?? 0) > 0
                    opacity: enabled ? 1 : 0.5
                    text: "Cursor escalado"
                    note: "Escala el puntero con FG_Scale"
                }

                }
                Column {
                    width: parent.width; spacing: 8; visible: win.page === 2
                    Text {
                        width: parent.width; color: win.soft; wrapMode: Text.Wrap; font.pixelSize: 12
                        text: win.stats.measured
                            ? "Última muestra · " + win.stats.gaps + " huecos · " + win.stats.lost + " descartes\n"
                              + win.stats.omitted + " omitidos · " + win.stats.timeouts + " esperas vencidas\n"
                              + "Estabilidad · " + win.stats.count + " muestras evaluadas a " + win.stats.hz + " Hz"
                            : "Sin medición externa de KWin. Los guiones indican datos no disponibles."
                    }
                HudSwitch { key: "FG_SHOW_FPS"; enabled: (win.p.FG_INSIDE ?? 0) === 0; opacity: enabled ? 1 : 0.5; text: "Ver FPS en pantalla"; note: "Generados incluidos. Solo por fuera" }
                HudSwitch { key: "FG_LOG"; text: "Guardar registro" }

                // Lo que el juego abierto no puede cambiar
                Column {
                    width: parent.width
                    spacing: 4
                    Text { text: "Al volver a abrir el juego"; color: win.soft; font.pixelSize: 11; font.weight: Font.DemiBold }
                    HudAmount { key: "FG_FPS_LIMIT"; label: "Límite de fps del juego" }
                    HudSwitch { key: "FG_MANGOHUD"; text: "Abrir con MangoHud"; note: (win.p.FG_INSIDE ?? 0) === 0 ? "Al reabrir · puede dar tirones a Hz fijos por fuera" : "Al reabrir" }
                    HudSwitch { key: "FG_INSIDE"; text: "Dentro del juego"; note: backend.why }
                }
                }
                } // fin controles del juego seleccionado

                // Mensaje breve si existe
                Text {
                    visible: backend.message !== ""
                    width: parent.width
                    text: backend.message
                    color: win.soft
                    font.pixelSize: 11
                    wrapMode: Text.Wrap
                    maximumLineCount: 2
                    elide: Text.ElideRight
                }

                // Indicador compacto de auto-vigía (siempre accesible)
                AbstractButton {
                    id: vigiaBtn
                    objectName: "vigiaIndicator"
                    width: parent.width
                    height: 28
                    focusPolicy: Qt.TabFocus
                    onClicked: backend.toggleVigia()
                    Tip { of: "vigia" }
                    Accessible.name: "Auto-vigía: " + (backend.vigiaRunning ? "Activo" : "Inactivo")
                    Accessible.description: tips["vigia"] ?? ""
                    background: Rectangle {
                        radius: 6
                        color: vigiaBtn.hovered || vigiaBtn.down ? Qt.lighter(win.raised, 1.2) : Qt.rgba(win.raised.r, win.raised.g, win.raised.b, 0.75)
                        border.width: vigiaBtn.visualFocus ? 2 : 1
                        border.color: vigiaBtn.visualFocus ? win.ink : (backend.vigiaRunning ? win.accent : Qt.rgba(win.line.r, win.line.g, win.line.b, 0.5))
                    }
                    contentItem: Item {
                        Row {
                            anchors.left: parent.left
                            anchors.leftMargin: 8
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: 6
                            Rectangle {
                                width: 7; height: 7; radius: 3.5
                                anchors.verticalCenter: parent.verticalCenter
                                color: backend.vigiaRunning ? win.accent : win.soft
                            }
                            Text {
                                text: "Auto-vigía"
                                color: win.ink
                                font.pixelSize: 12
                                font.weight: Font.DemiBold
                            }
                        }
                        Text {
                            anchors.right: parent.right
                            anchors.rightMargin: 8
                            anchors.verticalCenter: parent.verticalCenter
                            text: backend.vigiaRunning ? "Activo" : "Inactivo"
                            color: backend.vigiaRunning ? win.accent : win.soft
                            font.pixelSize: 11
                            font.weight: Font.Bold
                        }
                    }
                }

                // Separador inferior
                Rectangle {
                    width: parent.width
                    height: 1
                    color: Qt.rgba(win.line.r, win.line.g, win.line.b, 0.35)
                }

                // Enlaces compactos
                Item {
                    width: parent.width
                    height: 24
                    AbstractButton {
                        id: fullLink
                        anchors.left: parent.left
                        anchors.verticalCenter: parent.verticalCenter
                        leftPadding: 0; rightPadding: 0; topPadding: 0; bottomPadding: 0
                        onClicked: backend.openFull()
                        Tip { of: "completa" }
                        contentItem: Text {
                            text: "Abrir ventana completa"
                            color: fullLink.hovered ? win.ink : win.accent
                            font.pixelSize: 12
                            font.weight: Font.DemiBold
                        }
                        background: Item {}
                    }
                    AbstractButton {
                        id: closeLink
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        leftPadding: 0; rightPadding: 0; topPadding: 0; bottomPadding: 0
                        onClicked: win.close()
                        contentItem: Text {
                            text: "Cerrar (Esc / Insert)"
                            color: closeLink.hovered ? win.ink : win.soft
                            font.pixelSize: 11
                        }
                        background: Item {}
                    }
                }
            }
        }
    }
}
