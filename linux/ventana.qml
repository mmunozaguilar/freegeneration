import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Effects

// El arte del juego sale cortado en cuadros: los que dibuja el juego y, entre ellos, los que genera freegeneration.
ApplicationWindow {
    id: win
    readonly property var p: backend.profile
    readonly property var game: backend.game
    readonly property var stats: backend.live.key === game.key ? backend.live : ({})
    readonly property var rate: backend.rate
    readonly property real u: Math.min(width / 1180, height / 760) // todo crece con la ventana: a pantalla completa se lee desde el sofá
    readonly property real slant: 0.21 // la inclinación de la cursiva del titular
    readonly property string display: "Open Sans Condensed ExtraBold"
    readonly property bool any: backend.games.length > 0

    property color base: game.colors.base
    property color raised: game.colors.raised
    property color line: game.colors.line
    property color accent: game.colors.accent
    property color ink: game.colors.text
    property color soft: game.colors.soft
    Behavior on base { ColorAnimation { duration: 350 } }
    Behavior on raised { ColorAnimation { duration: 350 } }
    Behavior on accent { ColorAnimation { duration: 350 } }

    title: "freegeneration"
    width: 1180; height: 760; minimumWidth: 900; minimumHeight: 580
    visible: true
    flags: Qt.Window | Qt.FramelessWindowHint // sin barra de título: se mueve por el arte y se estira por los bordes
    color: base
    font.family: "Open Sans"; font.pixelSize: 15 * u
    palette.toolTipBase: raised; palette.toolTipText: ink; palette.windowText: ink; palette.text: ink; palette.buttonText: ink

    onClosing: contentItem.forceActiveFocus() // guarda el número a medio escribir

    function grow() { visibility = visibility === Window.Windowed ? Window.Maximized : Window.Windowed }
    function skew(s) { return Qt.matrix4x4(1, s, 0, 0,  0, 1, 0, 0,  0, 0, 1, 0,  0, 0, 0, 1) }

    Shortcut { sequence: "F11"; onActivated: win.visibility = win.visibility === Window.FullScreen ? Window.Windowed : Window.FullScreen }
    Shortcut { sequence: "Escape"; enabled: win.visibility === Window.FullScreen && !more.opened; onActivated: win.visibility = Window.Windowed }
    Shortcut { sequences: [StandardKey.Quit]; onActivated: Qt.quit() }

    // ------------------------------------------------------------ piezas

    component Slab: Rectangle { // placa inclinada como los cuadros
        antialiasing: true
        transform: Matrix4x4 { matrix: win.skew(-win.slant) }
    }

    component Ring: Rectangle { // foco del teclado
        property bool on
        anchors.fill: parent; anchors.margins: -4 * win.u
        visible: on; color: "transparent"; border.color: win.ink; border.width: 2 * win.u; radius: 6 * win.u
    }

    component Tip: HoverHandler { // la explicación al pasar el ratón, también sobre lo que está en gris
        id: over
        property string of
        property ToolTip box: ToolTip {
            parent: over.parent; text: tips[over.of] ?? ""
            delay: 400; visible: over.hovered && text !== ""
            // encima; si no cabe, debajo: nunca bajo el puntero, que parpadearía
            onAboutToShow: y = parent.mapToItem(null, 0, 0).y > implicitHeight + 12 ? -implicitHeight - 4 : parent.height + 4
            padding: 10 * win.u; contentWidth: Math.min(290 * win.u, words.implicitWidth)
            contentItem: Text { id: words; text: over.box.text; color: win.ink; font.family: win.font.family; font.pixelSize: 13 * win.u; wrapMode: Text.Wrap }
            background: Rectangle { color: win.raised; radius: 6 * win.u; border.width: 1; border.color: win.line }
        }
    }

    component PlainButton: AbstractButton {
        id: plain
        property bool strong
        property string of
        Tip { of: plain.of }
        Accessible.description: tips[of] ?? ""
        implicitHeight: 38 * win.u; implicitWidth: label.implicitWidth + 32 * win.u
        leftPadding: 14 * win.u; rightPadding: 14 * win.u
        font.weight: Font.DemiBold
        background: Rectangle {
            radius: 4 * win.u
            color: plain.strong ? win.accent : plain.hovered || plain.down ? win.raised : "transparent"
            border.width: plain.strong ? 0 : win.u; border.color: win.line
            opacity: plain.enabled ? 1 : 0.4
            Ring { on: plain.visualFocus }
        }
        contentItem: Text {
            id: label
            text: plain.text; font: plain.font; color: plain.strong ? win.base : win.ink; opacity: plain.enabled ? 1 : 0.5
            horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter; elide: Text.ElideRight
        }
    }

    component Toggle: Switch {
        id: toggle
        property string key
        property string note
        property string of: key
        property bool inverted
        property int on: 1
        property int off: 0
        checked: (win.p[key] === on) !== inverted
        onToggled: backend.set(key, checked !== inverted ? on : off)
        Tip { of: toggle.of }
        padding: 0; spacing: 12 * win.u
        Accessible.name: text; Accessible.description: tips[of] ?? ""
        indicator: Rectangle {
            width: 42 * win.u; height: 22 * win.u; radius: height / 2
            color: toggle.checked ? win.accent : win.raised; border.width: toggle.checked ? 0 : win.u; border.color: win.line
            opacity: toggle.enabled ? 1 : 0.4
            Rectangle {
                width: 16 * win.u; height: width; radius: width / 2; y: 3 * win.u
                x: toggle.checked ? parent.width - width - 3 * win.u : 3 * win.u
                color: toggle.checked ? win.base : win.soft
                Behavior on x { NumberAnimation { duration: 120 } }
            }
            Ring { on: toggle.visualFocus; radius: height / 2 }
        }
        contentItem: Column {
            leftPadding: 54 * win.u; opacity: toggle.enabled ? 1 : 0.45
            Text { text: toggle.text; color: win.ink; font: toggle.font; width: parent.width - parent.leftPadding; wrapMode: Text.Wrap }
            Text { visible: text; text: toggle.note; color: win.soft; font.family: win.font.family; font.pixelSize: 13 * win.u; width: parent.width - parent.leftPadding; wrapMode: Text.Wrap }
        }
    }

    component Corner: AbstractButton { // minimizar, maximizar y cerrar
        id: corner
        property bool closes
        width: 44 * win.u; height: 34 * win.u; focusPolicy: Qt.TabFocus
        Accessible.name: text
        background: Rectangle { radius: 4 * win.u; color: !corner.hovered && !corner.down ? "transparent" : corner.closes ? "#c42b1c" : win.raised; Ring { on: corner.visualFocus; anchors.margins: 2 * win.u } }
    }
    component Stroke: Rectangle { anchors.centerIn: parent; width: 13 * win.u; height: Math.max(1, 1.4 * win.u); color: win.ink; antialiasing: true }

    component Step: AbstractButton {
        id: step
        width: 42 * win.u; height: parent.height; autoRepeat: true
        contentItem: Text { text: step.text; color: step.hovered ? win.accent : win.ink; font.pixelSize: 22 * win.u; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
        background: Item { Ring { on: step.visualFocus; anchors.margins: 3 * win.u } }
    }

    component Amount: Item { // fps, o automático si es 0
        id: amount
        property string key
        property string name
        property string empty: "Automático"
        readonly property int value: win.p[key] ?? 0
        implicitHeight: 44 * win.u
        Tip { of: amount.key }
        function put(v) { backend.set(key, Math.max(0, Math.min(1000, v))) }
        Rectangle { anchors.fill: parent; radius: 4 * win.u; color: win.raised; border.width: field.activeFocus ? 2 * win.u : 0; border.color: win.ink }
        Step { text: "−"; Accessible.name: "Menos fps"; enabled: amount.value > 0; opacity: enabled ? 1 : 0.35; onClicked: amount.put(amount.value - 1) }
        TextField {
            id: field
            anchors.fill: parent; anchors.leftMargin: 42 * win.u; anchors.rightMargin: 42 * win.u
            Accessible.name: amount.name; Accessible.description: tips[amount.key] ?? ""
            horizontalAlignment: TextInput.AlignHCenter; verticalAlignment: TextInput.AlignVCenter
            background: null; color: win.ink; selectionColor: win.accent; selectedTextColor: win.base; selectByMouse: true
            font.weight: Font.DemiBold; font.pixelSize: 16 * win.u
            inputMethodHints: Qt.ImhDigitsOnly; validator: RegularExpressionValidator { regularExpression: /\d{0,4}|\D*/ }
            text: amount.value && !activeFocus ? amount.value + " fps" : amount.value ? amount.value : activeFocus ? "" : amount.empty
            onActiveFocusChanged: if (activeFocus) Qt.callLater(selectAll)
            onEditingFinished: { amount.put(parseInt(text) || 0); focus = false }
        }
        Step { anchors.right: parent.right; text: "+"; Accessible.name: "Más fps"; onClicked: amount.put(amount.value ? amount.value + 1 : win.rate.real || win.rate.advice || 60) }
    }

    component Percent: Column {
        id: percent
        property string key
        property string name
        property string note
        property real from: 0
        Tip { of: percent.key }
        spacing: 4 * win.u
        Item {
            width: parent.width; height: title.height
            Text { id: title; text: percent.name; color: win.ink; font: win.font }
            Text { anchors.right: parent.right; text: Math.round(slider.value * 100) + " %"; color: win.ink; font: win.font }
        }
        Slider {
            id: slider
            width: parent.width; height: 26 * win.u; padding: 0
            from: percent.from; to: 1; stepSize: 0.05; value: win.p[percent.key] ?? 0.5
            Accessible.name: percent.name; Accessible.description: tips[percent.key] ?? ""
            // Al arrastrar el flujo solo cambia la etiqueta. Guardar al soltar.
            property bool pendingFlow: false
            onMoved: {
                if (percent.key === "FG_FLOW_SCALE" && pressed) pendingFlow = true
                else backend.set(percent.key, value)
            }
            onPressedChanged: if (!pressed && pendingFlow) {
                pendingFlow = false
                backend.set("FG_FLOW_SCALE", value)
            }
            background: Rectangle {
                y: (slider.height - height) / 2; width: slider.width; height: 4 * win.u; radius: height / 2; color: win.raised
                Rectangle { width: slider.visualPosition * parent.width; height: parent.height; radius: height / 2; color: win.accent }
            }
            handle: Slab {
                x: slider.visualPosition * (slider.width - width) + 2 * win.u; y: (slider.height - height) / 2
                width: 9 * win.u; height: 22 * win.u; radius: 2 * win.u; color: win.ink
                Ring { on: slider.visualFocus }
            }
        }
        Text { width: parent.width; text: percent.note; color: win.soft; font.family: win.font.family; font.pixelSize: 13 * win.u; wrapMode: Text.Wrap }
    }

    // ------------------------------------------------------------ los cuadros

    Item {
        id: hero
        width: win.width; height: 327 * win.u; clip: true
        readonly property int asked: win.p.FG_ADAPTIVE ? 6 : (win.p.FG_MULTIPLIER ?? 2)
        readonly property url art: win.game.hero || win.game.cover
        property int m: 1
        readonly property real period: width / 4.4
        readonly property real sheet: period / 4 // ancho de un cuadro: a 4x se tocan y la imagen queda entera

        onAskedChanged: m = asked
        onArtChanged: { m = 1; spread.restart() }
        Component.onCompleted: spread.restart()
        Timer { id: spread; interval: 180; onTriggered: hero.m = hero.asked }

        readonly property bool software: GraphicsInfo.api === GraphicsInfo.Software
        Image { anchors.fill: parent; visible: hero.software; source: visible ? hero.art : ""; fillMode: Image.PreserveAspectCrop }
        Image { id: far; anchors.fill: parent; source: hero.art; sourceSize.width: 320; fillMode: Image.PreserveAspectCrop; visible: false }
        MultiEffect { anchors.fill: parent; source: far; visible: !hero.software && far.status === Image.Ready; blurEnabled: true; blur: 1; blurMax: 48; saturation: -0.45; autoPaddingEnabled: false }
        Rectangle { anchors.fill: parent; color: win.base; opacity: hero.software ? 0.22 : 0.72 }

        component Sheet: Item {
            id: sheet
            property bool made // generado
            width: hero.sheet - 2 * win.u; height: hero.height; clip: true
            transform: Matrix4x4 { matrix: win.skew(-win.slant) }
            Rectangle { // sin arte: el color del juego, de claro a oscuro
                anchors.fill: parent; visible: !picture.visible; opacity: 0.95 - 0.7 * Math.min(1, sheet.x / hero.width)
                gradient: Gradient { GradientStop { position: 0; color: win.accent } GradientStop { position: 1; color: win.raised } }
            }
            Image {
                id: picture
                x: -sheet.x; width: hero.width; height: hero.height
                transform: Matrix4x4 { matrix: win.skew(win.slant) }
                source: hero.art; visible: status === Image.Ready; fillMode: Image.PreserveAspectCrop; verticalAlignment: Image.AlignTop
            }
            Rectangle { width: parent.width; height: 5 * win.u; color: sheet.made ? win.accent : win.ink }
        }
        Repeater {
            model: hero.software ? 0 : 6
            Item {
                id: beat
                required property int index
                readonly property real start: index * hero.period - hero.sheet * 0.5
                Repeater {
                    model: 3
                    Sheet { // nace del cuadro real y se abre hasta su instante
                        id: extra
                        required property int index
                        readonly property bool on: index + 1 < hero.m
                        made: true; opacity: on ? 1 : 0; visible: opacity > 0
                        x: beat.start + (on ? (index + 1) * hero.period / hero.m : 0)
                        Behavior on x { NumberAnimation { duration: 420; easing.type: Easing.OutCubic } }
                        Behavior on opacity { NumberAnimation { duration: 200 } }
                    }
                }
                Sheet { x: beat.start }
            }
        }

        Rectangle {
            anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
            height: parent.height * 0.66
            gradient: Gradient {
                GradientStop { position: 0; color: Qt.alpha(win.base, 0) }
                GradientStop { position: 0.62; color: Qt.alpha(win.base, 0.72) }
                GradientStop { position: 1; color: win.base }
            }
        }

        DragHandler { target: null; onActiveChanged: if (active) win.startSystemMove() }
        TapHandler { onDoubleTapped: win.grow() }

        // botones de la ventana, leyenda y juego abierto
        Rectangle {
            id: chrome
            anchors { right: parent.right; top: parent.top; topMargin: 24 * win.u; rightMargin: 40 * win.u }
            width: frame.width; height: 34 * win.u; radius: 4 * win.u; color: Qt.alpha(win.base, 0.86)
            Row {
                id: frame
                Corner { text: "Minimizar"; onClicked: win.showMinimized(); Stroke {} }
                Corner { text: win.visibility === Window.Windowed ? "Maximizar" : "Restaurar"; onClicked: win.grow(); Stroke { height: width; color: "transparent"; border.color: win.ink; border.width: Math.max(1, 1.4 * win.u) } }
                Corner { text: "Cerrar"; closes: true; onClicked: win.close(); Stroke { width: 17 * win.u; rotation: 45 } Stroke { width: 17 * win.u; rotation: -45 } }
            }
        }
        Rectangle {
            anchors { right: chrome.left; top: parent.top; topMargin: 24 * win.u; rightMargin: 10 * win.u }
            width: legend.width + 28 * win.u; height: 34 * win.u; radius: 4 * win.u; color: Qt.alpha(win.base, 0.86)
            Row {
                id: legend
                anchors.centerIn: parent; spacing: 8 * win.u
                component Key: Slab { width: 8 * win.u; height: 14 * win.u; anchors.verticalCenter: parent.verticalCenter }
                component Word: Text { color: win.ink; font.family: win.font.family; font.pixelSize: 13 * win.u; anchors.verticalCenter: parent.verticalCenter }
                Key { color: win.ink }
                Word { text: "Del juego"; rightPadding: 12 * win.u }
                Key { color: win.accent }
                Word { text: "Generados" }
            }
        }
        Rectangle {
            visible: win.any && backend.live.key === win.game.key
            anchors { left: parent.left; top: parent.top; topMargin: 24 * win.u; leftMargin: 40 * win.u }
            width: now.width + 28 * win.u; height: 34 * win.u; radius: 4 * win.u; color: win.accent
            Text {
                id: now
                anchors.centerIn: parent; color: win.base; font.family: win.font.family; font.pixelSize: 14 * win.u; font.weight: Font.Bold
                text: backend.live.fps === "apagado" ? "Abierto, interpolación apagada" : backend.live.fps ? "Medido · " + (win.stats.measured ? win.stats.measured + " FPS" : backend.live.fps) : "Abierto ahora"
            }
        }

        Column {
            anchors { left: parent.left; bottom: parent.bottom; leftMargin: 40 * win.u; bottomMargin: 6 * win.u }
            spacing: 14 * win.u
            Image {
                id: logo
                source: win.game.logo; visible: status === Image.Ready
                width: 300 * win.u; height: 132 * win.u; fillMode: Image.PreserveAspectFit; horizontalAlignment: Image.AlignLeft; verticalAlignment: Image.AlignBottom
                Accessible.role: Accessible.Heading; Accessible.name: win.game.name
                layer.enabled: !hero.software; layer.effect: MultiEffect { shadowEnabled: true; shadowColor: win.base; shadowBlur: 0.8; shadowVerticalOffset: 0; shadowScale: 1.02 }
            }
            Text {
                visible: !logo.visible
                text: win.any ? win.game.name : "Todavía no hay juegos"; color: win.ink
                font.family: win.display; font.italic: true; font.pixelSize: 58 * win.u; width: hero.width - 80 * win.u; elide: Text.ElideRight
            }
            Row {
                spacing: 18 * win.u
                Text {
                    readonly property string mark: "<font color='" + win.accent + "'>"
                    textFormat: Text.StyledText
                    text: !win.any ? "Abra uno con «freegeneration» delante y saldrá aquí."
                        : win.rate.text ? "Estimación · " + win.rate.text
                        : win.rate.shown === win.rate.real ? "Estimación · " + win.rate.real + " FPS"
                        : "Estimación · " + win.rate.real + " → " + mark + win.rate.shown + " FPS</font>"
                    color: win.ink; font.family: win.display; font.italic: true; font.pixelSize: 44 * win.u
                }
                PlainButton {
                    visible: win.rate.advice > 0; strong: true; anchors.verticalCenter: parent.verticalCenter
                    of: "limitar"; text: "Limitar a " + win.rate.advice + " para ir suave"; onClicked: backend.set("FG_FPS_LIMIT", win.rate.advice)
                }
                Text {
                    visible: win.rate.note !== ""; anchors.verticalCenter: parent.verticalCenter
                    text: win.rate.note; color: win.accent; font.family: win.font.family; font.pixelSize: 15 * win.u; font.weight: Font.DemiBold
                }
            }
        }
    }

    Row {
        id: toolbar
        anchors { top: hero.bottom; topMargin: 14 * win.u; left: parent.left; leftMargin: 40 * win.u }
        visible: win.any; spacing: 10 * win.u
        TextField {
            id: query
            objectName: "search"
            width: 292 * win.u; height: 38 * win.u
            placeholderText: "Buscar juego…"; Accessible.name: placeholderText
            color: win.ink; placeholderTextColor: win.soft; leftPadding: 12 * win.u
            background: Rectangle { color: win.raised; radius: 5 * win.u; border.color: query.activeFocus ? win.accent : win.line }
            onAccepted: if (shelf.count) shelf.forceActiveFocus()
            Keys.onEscapePressed: clear()
        }
        Repeater {
            model: ["Calidad", "Equilibrado", "Rendimiento", "Personalizado"]
            PlainButton {
                required property string modelData
                of: "perfil"; text: modelData; strong: backend.preset === modelData
                onClicked: backend.choose(modelData)
            }
        }
        PlainButton { of: "medir"; text: "Medir y comparar"; onClicked: lab.open() }
    }

    // ------------------------------------------------------------ controles

    Row {
        id: controls
        visible: win.any
        anchors { top: toolbar.bottom; topMargin: 27 * win.u; left: parent.left; leftMargin: 40 * win.u; right: parent.right; rightMargin: 40 * win.u }
        height: 124 * win.u; spacing: 34 * win.u

        Row {
            id: multipliers
            leftPadding: win.slant * height; spacing: 5 * win.u; height: parent.height
            Repeater {
                model: 7
                AbstractButton {
                    id: speed
                    required property int index
                    readonly property bool automatic: index === 6
                    readonly property int m: index + 1
                    readonly property string of: "FG_MULTIPLIER:" + (automatic ? "auto" : m)
                    Tip { of: speed.of }
                    Accessible.description: tips[of] ?? ""
                    width: (automatic ? 78 : 56) * win.u; height: multipliers.height
                    checkable: true; autoExclusive: true
                    checked: automatic ? win.p.FG_ADAPTIVE > 0 : !win.p.FG_ADAPTIVE && win.p.FG_MULTIPLIER === m
                    onClicked: { if (!automatic) backend.set("FG_MULTIPLIER", m); backend.set("FG_ADAPTIVE", automatic ? win.p.FG_ADAPTIVE || 1 : 0) }
                    Accessible.role: Accessible.RadioButton
                    Accessible.name: automatic ? "Multiplicador automático" : m === 1 ? "Sin generar" : "Multiplicador " + m + "x"
                    background: Slab {
                        color: speed.checked ? win.accent : speed.hovered ? Qt.lighter(win.raised, 1.35) : win.raised
                        Behavior on color { ColorAnimation { duration: 120 } }
                        Ring { on: speed.visualFocus; radius: 0 }
                    }
                    contentItem: Item {
                        Text {
                            x: (parent.width - width) / 2 - 5 * win.u; y: 16 * win.u
                            text: speed.automatic ? "Auto" : speed.m + "x"; color: speed.checked ? win.base : win.ink
                            font.family: win.display; font.italic: true; font.pixelSize: (speed.automatic ? 28 : 34) * win.u
                        }
                        Row { // la cadencia: uno del juego y los generados
                            x: (parent.width - width) / 2 - 12 * win.u; y: 74 * win.u; spacing: 3 * win.u
                            Repeater {
                                model: 6
                                Slab {
                                    required property int index
                                    width: 5 * win.u; height: 14 * win.u
                                    color: speed.checked ? win.base : index ? win.accent : win.ink
                                    opacity: speed.automatic ? 1 - index * 0.16 : index < speed.m ? 1 : 0.18
                                }
                            }
                        }
                    }
                }
            }
        }

        Column {
            id: middle
            width: 236 * win.u; spacing: 5 * win.u
            Text { text: "Límite del juego"; color: win.soft; font: win.font }
            Amount { width: parent.width; key: "FG_FPS_LIMIT"; name: "Límite de fps del juego"; empty: win.rate.free ? "Sin límite" : "Automático" }
            Toggle { width: parent.width; key: "FG_PERFORMANCE"; text: "Gastar menos GPU" }
            Toggle { width: parent.width; key: "FG_SMOOTH"; enabled: !win.p.FG_EXTRAPOLATE; text: "Suavizar (más retraso)"; note: enabled ? "" : "Extrapolación la anula." }
        }

        Toggle {
            width: parent.width - x; key: "FG_INSIDE"
            text: "Dentro del juego"; note: backend.why
        }
    }

    // ------------------------------------------------------------ juegos

    ListView {
        id: shelf
        anchors { top: controls.bottom; topMargin: 20 * win.u; left: parent.left; right: parent.right; bottom: feet.top }
        orientation: ListView.Horizontal; spacing: 12 * win.u
        leftMargin: 40 * win.u; rightMargin: 40 * win.u
        readonly property string filterText: query.text.trim().toLowerCase()
        model: backend.games.filter(g => g.name.toLowerCase().includes(filterText) || g.key.toLowerCase().includes(filterText))
        onCurrentItemChanged: if (currentItem) backend.pick(currentItem.modelData.position)
        Text { visible: shelf.count === 0 && win.any; x: 40 * win.u; text: "Sin coincidencias"; color: win.soft; font: win.font }
        activeFocusOnTab: true; keyNavigationEnabled: true; highlightMoveDuration: 200
        Accessible.role: Accessible.List; Accessible.name: "Juegos"
        delegate: Item {
            id: card
            required property int index
            required property var modelData
            readonly property bool chosen: ListView.isCurrentItem
            width: height * 2 / 3; height: shelf.height - 14 * win.u; y: 4 * win.u
            Accessible.role: Accessible.ListItem; Accessible.name: modelData.name; Accessible.selected: chosen
            Rectangle {
                anchors.fill: parent; color: win.raised; clip: true
                Text {
                    anchors.fill: parent; anchors.margins: 8 * win.u; text: card.modelData.name; color: win.ink; wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                    font.family: win.display; font.italic: true; font.pixelSize: 17 * win.u; verticalAlignment: Text.AlignBottom; elide: Text.ElideRight
                }
                Image { anchors.fill: parent; source: card.modelData.cover; sourceSize.height: 400; asynchronous: true; mipmap: true; fillMode: Image.PreserveAspectCrop }
                Rectangle { anchors.fill: parent; color: win.base; opacity: card.chosen || touch.containsMouse ? 0 : 0.3; Behavior on opacity { NumberAnimation { duration: 120 } } }
            }
            Rectangle {
                visible: card.chosen; anchors.fill: parent; anchors.margins: -4 * win.u; color: "transparent"
                border.width: 3 * win.u; border.color: shelf.activeFocus ? win.ink : win.accent
            }
            MouseArea { id: touch; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: { shelf.forceActiveFocus(Qt.MouseFocusReason); shelf.currentIndex = card.index } }
            ToolTip.visible: touch.containsMouse; ToolTip.text: modelData.name; ToolTip.delay: 600
        }
    }

    Item {
        id: feet
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom; leftMargin: 40 * win.u; rightMargin: 40 * win.u }
        height: 58 * win.u; visible: win.any
        Text {
            anchors { left: parent.left; right: buttons.left; rightMargin: 20 * win.u; verticalCenter: parent.verticalCenter }
            readonly property string why: backend.live.key === win.game.key ? backend.live.why : ""
            text: backend.message || why || backend.steam.text
            color: backend.message || why || !backend.steam.ok ? win.ink : win.soft; font.family: win.font.family; font.pixelSize: 14 * win.u; wrapMode: Text.Wrap; maximumLineCount: 2; elide: Text.ElideRight
            Accessible.role: Accessible.StatusBar; Accessible.name: text
        }
        Row {
            id: buttons
            anchors { right: parent.right; verticalCenter: parent.verticalCenter }
            spacing: 10 * win.u
            PlainButton { visible: backend.newVersion !== ""; enabled: !backend.updating; of: "actualizar"; text: backend.updating ? "Actualizando…" : "Actualizar a " + backend.newVersion; onClicked: backend.update() }
            PlainButton { visible: !backend.steam.ok; strong: true; of: "steam"; text: "Copiar línea para Steam"; onClicked: backend.copy() }
            PlainButton { visible: win.any && backend.live.key === win.game.key; of: "pausa"; text: backend.paused ? "Reanudar" : "Pausar"; onClicked: backend.togglePause() }
            PlainButton { of: "mas"; text: "Más ajustes"; onClicked: more.open() }
        }
    }

    Repeater { // bordes y esquinas para estirar la ventana
        model: [Qt.TopEdge, Qt.BottomEdge, Qt.LeftEdge, Qt.RightEdge, Qt.TopEdge | Qt.LeftEdge, Qt.TopEdge | Qt.RightEdge, Qt.BottomEdge | Qt.LeftEdge, Qt.BottomEdge | Qt.RightEdge]
        MouseArea {
            required property int modelData
            readonly property bool l: modelData & Qt.LeftEdge
            readonly property bool r: modelData & Qt.RightEdge
            readonly property bool t: modelData & Qt.TopEdge
            readonly property bool b: modelData & Qt.BottomEdge
            readonly property bool both: (l || r) && (t || b)
            visible: win.visibility === Window.Windowed
            width: both ? 14 : l || r ? 6 : win.width; height: both ? 14 : t || b ? 6 : win.height
            x: r ? win.width - width : 0; y: b ? win.height - height : 0
            cursorShape: both ? (l === t ? Qt.SizeFDiagCursor : Qt.SizeBDiagCursor) : l || r ? Qt.SizeHorCursor : Qt.SizeVerCursor
            onPressed: win.startSystemResize(modelData)
        }
    }

    Popup {
        id: advice; objectName: "advice"
        property var proposal: ({})
        anchors.centerIn: parent; modal: true; focus: true
        width: 600 * win.u; padding: 24 * win.u
        background: Rectangle { color: win.base; radius: 14 * win.u; border.color: win.line }
        contentItem: Column {
            spacing: 16 * win.u
            Text { text: "Perfil recomendado"; font.bold: true; color: win.accent; font.pixelSize: 22 * win.u }
            Text {
                width: parent.width; text: advice.proposal.reason ?? ""; textFormat: Text.PlainText
                color: win.ink; font: win.font; wrapMode: Text.Wrap
            }
            Row {
                spacing: 12 * win.u
                PlainButton { text: "Cerrar"; onClicked: advice.close() }
                PlainButton {
                    of: "aplicar"; text: "Aplicar"; visible: !!advice.proposal.ready
                    onClicked: { backend.applyRecommendation(); advice.close() }
                }
            }
        }
    }

    Popup {
        id: lab
        readonly property bool current: !!win.stats.measured
        readonly property var dataView: current ? win.stats : backend.snapshot(win.game.key)
        objectName: "lab"
        anchors.centerIn: parent; modal: true; width: 840 * win.u; height: 640 * win.u
        padding: 30 * win.u
        background: Rectangle { color: win.base; radius: 14 * win.u; border.color: win.line }
        Overlay.modal: Rectangle { color: Qt.alpha("black", 0.65) }
        Column {
            width: parent.width; spacing: 14 * win.u
            Row {
                spacing: 12 * win.u
                Text { width: 400 * win.u; text: win.game.name; elide: Text.ElideRight; color: win.ink; font.pixelSize: 24 * win.u; font.bold: true }
                PlainButton {
                    of: "recomendar"; text: "Recomendar perfil"
                    onClicked: { advice.proposal = backend.recommendation(); advice.open() }
                }
                PlainButton { text: "Cerrar"; onClicked: lab.close() }
            }
            Text {
                color: win.accent; font: win.font
                text: lab.dataView.measured ? (lab.current ? "Medido · " : "Última muestra · ") + lab.dataView.measured + " FPS    /    " + lab.dataView.interval + " ms por cuadro    /    Captura a pantalla " + lab.dataView.latency + " ms    /    GPU " + lab.dataView.gpu
                    : "Sin mediciones de KWin para este juego. Abra el modo externo y vuelva a jugar."
            }
            Rectangle {
                width: parent.width; height: 146 * win.u; color: win.raised; radius: 6 * win.u
                Canvas {
                    anchors.fill: parent; anchors.margins: 12 * win.u
                    property var frames: lab.dataView.frames || []
                    onFramesChanged: requestPaint()
                    onWidthChanged: requestPaint()
                    onPaint: {
                        const c = getContext("2d")
                        c.clearRect(0,0,width,height)
                        if (frames.length < 2) return
                        const target = 1000 / lab.dataView.hz
                        const scale = height / Math.max(2 * target, 1.1 * Math.max(...frames))
                        c.strokeStyle = win.soft; c.lineWidth = 1
                        c.beginPath(); c.moveTo(0,height-target*scale); c.lineTo(width,height-target*scale); c.stroke()
                        c.strokeStyle = win.accent; c.lineWidth = 2 * win.u; c.beginPath()
                        for (let i=0; i<frames.length; i++) c.lineTo(i * width / (frames.length-1), height - frames[i]*scale)
                        c.stroke()
                    }
                }
            }
            Text {
                color: win.soft; font: win.font
                text: lab.dataView.measured ? lab.dataView.frames.length + " intervalos · referencia " + (1000/lab.dataView.hz).toFixed(2) + " ms · peor " + Math.max(...lab.dataView.frames).toFixed(2) + " ms · " + lab.dataView.stability + " de muestras a " + lab.dataView.hz + " Hz" : "Intervalos de presentación · ms"
            }
            Row {
                spacing: 8 * win.u
                Repeater {
                    model: ["Calidad", "Equilibrado", "Rendimiento"]
                    PlainButton { required property string modelData; text: modelData; of: "perfil"; strong: backend.preset === modelData; onClicked: backend.choose(modelData) }
                }
                PlainButton { text: "Calibrar automáticamente"; of: "medir"; onClicked: backend.calibrate() }
            }
            ListView {
                width: parent.width; height: 136 * win.u; clip: true
                model: lab.dataView.rows || []
                ScrollBar.vertical: ScrollBar {}
                delegate: Text {
                    required property var modelData
                    width: ListView.view.width; height: 32 * win.u; font: win.font; color: win.ink
                    text: modelData.name + "   ·   " + modelData.n + " muestras   ·   " + modelData.base.toFixed(1) + " → " + modelData.fps.toFixed(1) + " FPS   ·   " + modelData.stable.toFixed(0) + "%   ·   " + modelData.gaps.toFixed(1) + " huecos/s   ·   " + (modelData.latency >= 0 ? modelData.latency.toFixed(2) + " ms" : "—")
                }
            }
            Text {
                width: parent.width; wrapMode: Text.Wrap; color: win.soft; font: win.font
                text: backend.message || "Juegue la misma escena con dos perfiles, 10 muestras por perfil como mínimo. Calibrar aplica el más estable, luego prioriza menos huecos, más FPS y menor latencia. Se conservan hasta 60 muestras por perfil durante la sesión."
            }
        }
    }

    Drawer {
        id: more
        objectName: "more"
        edge: Qt.RightEdge; width: 432 * win.u; height: win.height
        leftPadding: 32 * win.u; rightPadding: leftPadding; topPadding: leftPadding; bottomPadding: leftPadding // «padding» a secas lo pisa el estilo
        background: Rectangle { color: win.base; Rectangle { width: win.u; height: parent.height; color: win.line } }
        Overlay.modal: Rectangle { color: Qt.alpha("black", 0.55) }
        Flickable {
            anchors.fill: parent; clip: true
            contentWidth: width; contentHeight: moreCol.implicitHeight
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
            Column {
                id: moreCol
                width: parent.width; spacing: 24 * win.u
                Item {
                    width: parent.width; height: 40 * win.u
                    Text { anchors.verticalCenter: parent.verticalCenter; text: "Más ajustes"; color: win.ink; font.family: win.display; font.italic: true; font.pixelSize: 30 * win.u }
                    PlainButton { anchors.right: parent.right; text: "Cerrar"; focus: true; onClicked: more.close() }
                }
                Text { text: "Uso de GPU"; color: win.ink; font: win.font }
                Flow {
                    width: parent.width; spacing: 8 * win.u
                    Repeater {
                        model: ["Manual", "Automático", "Ahorro"]
                        PlainButton {
                            required property int index
                            required property string modelData
                            text: modelData; of: "FG_BALANCE:" + index
                            onClicked: backend.set("FG_BALANCE", index)
                            strong: checked; checkable: true; autoExclusive: true
                            checked: (win.p.FG_BALANCE ?? 0) === index
                            Accessible.role: Accessible.RadioButton; Accessible.name: "Uso de GPU: " + modelData
                        }
                    }
                }
                Percent { width: parent.width; key: "FG_FLOW_SCALE"; name: "Detalle del movimiento"; from: 0.25; note: win.p.FG_BALANCE === 2 ? "Ahorro limita el detalle al 37,5 %." : "Más detalle sigue mejor lo fino y gasta más GPU." }
                Percent { width: parent.width; key: "FG_UI_THRESHOLD"; name: "Protección del HUD"; note: "Súbala si los marcadores del juego tiemblan." }
                Percent {
                    width: parent.width; key: "FG_SHARPEN"; name: "Nitidez (RCAS)"
                    note: "También por fuera. Con escalado rápido, 0 conserva la nitidez automática."
                }
                Column {
                    width: parent.width; spacing: 8 * win.u; opacity: win.p.FG_ADAPTIVE ? 1 : 0.45; enabled: win.p.FG_ADAPTIVE > 0
                    Text { text: "Fps que busca Auto"; color: win.ink; font: win.font }
                    Amount { width: parent.width; key: "FG_TARGET_FPS"; name: "Fps que busca Auto" }
                    Toggle { width: parent.width; key: "FG_ADAPTIVE"; of: "FG_ADAPTIVE:2"; on: 2; off: 1; text: "Generar solo los que falten"; note: "El juego va a todo lo que pueda y Auto completa el resto." }
                }
                Column {
                    width: parent.width; spacing: 8 * win.u; opacity: win.p.FG_INSIDE ? 0.45 : 1; enabled: !win.p.FG_INSIDE
                    Text { text: "Agrandar hasta llenar la pantalla"; color: win.ink; font: win.font }
                    Flow {
                        id: scaleFlow
                        objectName: "scaleFlow"
                        width: parent.width; spacing: 8 * win.u
                        Repeater {
                            model: ["No", "Rápido", "Calidad", "Híbrido", "Entero", "Anime"]
                            PlainButton {
                                required property int index
                                required property string modelData
                                readonly property bool chosen: win.p.FG_SCALE === index
                                of: "FG_SCALE:" + index; text: modelData; onClicked: backend.set("FG_SCALE", index)
                                strong: chosen; checkable: true; autoExclusive: true; checked: chosen
                                Accessible.role: Accessible.RadioButton; Accessible.name: "Agrandar: " + modelData
                            }
                        }
                    }
                    Text { width: parent.width; wrapMode: Text.Wrap; color: win.soft; font.family: win.font.family; font.pixelSize: 13 * win.u; text: "Ponga el juego sin bordes y a menos resolución que la pantalla. Calidad (FGNet) y Híbrido gastan más GPU; Entero escala por múltiplos exactos (pixel art) sin coste extra; Anime optimiza líneas y rellenos 2D/cel-shading. Active «Cursor escalado» para alinear el puntero al escalar. Solo por fuera." }
                }
                Column {
                    id: aspectSection
                    objectName: "aspectSection"
                    width: parent.width; spacing: 8 * win.u
                    enabled: !win.p.FG_INSIDE && (win.p.FG_SCALE ?? 0) > 0
                    opacity: enabled ? 1 : 0.45
                    Text { text: "Relación de aspecto"; color: win.ink; font: win.font }
                    Flow {
                        id: aspectFlow
                        objectName: "aspectFlow"
                        width: parent.width; spacing: 8 * win.u
                        Repeater {
                            model: ["Mantener", "Llenar", "Estirar"]
                            PlainButton {
                                required property int index
                                required property string modelData
                                readonly property bool chosen: (win.p.FG_ASPECT ?? 0) === index
                                of: "FG_ASPECT:" + index; text: modelData; onClicked: backend.set("FG_ASPECT", index)
                                strong: chosen; checkable: true; autoExclusive: true; checked: chosen
                                Accessible.role: Accessible.RadioButton; Accessible.name: "Relación de aspecto: " + modelData
                            }
                        }
                    }
                }
                Toggle {
                    id: cursorScaleToggle
                    objectName: "cursorScaleToggle"
                    width: parent.width; key: "FG_CURSOR_SCALE"
                    enabled: !win.p.FG_INSIDE && (win.p.FG_SCALE ?? 0) > 0
                    text: "Cursor escalado"
                    note: "Escala el puntero con FG_Scale para que coincida con la imagen. Solo por fuera."
                }
                Column {
                    id: gpuSection
                    objectName: "gpuSection"
                    width: parent.width; spacing: 8 * win.u; opacity: win.p.FG_INSIDE ? 0.45 : 1
                    Tip { of: win.p.FG_INSIDE ? "FG_GPU:inside" : "FG_GPU" }
                    Text { text: "GPU para interpolar (Dual-GPU)"; color: win.ink; font: win.font }
                    Flow {
                        id: gpuFlow
                        objectName: "gpuFlow"
                        width: parent.width; spacing: 8 * win.u; enabled: !win.p.FG_INSIDE
                        Repeater {
                            model: backend.gpus
                            PlainButton {
                                required property var modelData
                                readonly property bool chosen: (win.p.FG_GPU ?? "auto") === modelData.value
                                width: Math.min(implicitWidth, gpuFlow.width)
                                of: win.p.FG_INSIDE ? "FG_GPU:inside" : "FG_GPU"
                                text: modelData.label
                                onClicked: backend.setGpu(modelData.value)
                                strong: chosen; checkable: true; autoExclusive: true; checked: chosen
                                Accessible.role: Accessible.RadioButton; Accessible.name: "GPU: " + modelData.label
                            }
                        }
                    }
                    Text {
                        width: parent.width; wrapMode: Text.Wrap; color: win.soft; font.family: win.font.family; font.pixelSize: 13 * win.u
                        text: win.p.FG_INSIDE
                            ? "Deshabilitado con «Dentro del juego»: en modo interno siempre interpola la misma GPU del juego."
                            : "Permite descargar los cálculos a una GPU secundaria o iGPU. Vale al volver a abrir el juego. Solo por fuera."
                    }
                }
                Column {
                    width: parent.width; spacing: 8 * win.u; visible: backend.screens.length > 2
                    Text { text: "Pantalla para calcular Hz"; color: win.ink; font: win.font }
                    Flow {
                        width: parent.width; spacing: 10 * win.u
                        Repeater {
                            model: backend.screens
                            PlainButton {
                                required property int index
                                required property var modelData
                                readonly property bool chosen: backend.selectedScreen === index
                                of: "pantalla"; text: modelData.label; onClicked: backend.selectScreen(index)
                                strong: chosen; checkable: true; autoExclusive: true; checked: chosen
                                Accessible.role: Accessible.RadioButton; Accessible.name: "Pantalla: " + modelData.label
                            }
                        }
                    }
                }
                Toggle {
                    width: parent.width; key: "FG_LOW_LATENCY"
                    text: "Baja latencia (VRR)"
                    note: "El mando responde antes. Ideal en pantallas con VRR o FreeSync."
                }
                Toggle {
                    width: parent.width; key: "FG_EXTRAPOLATE"
                    text: "Extrapolación (experimental)"
                    note: "El menor retraso; más fallos en bordes y giros rápidos."
                }
                Toggle {
                    id: videoToggle
                    objectName: "videoToggle"
                    width: parent.width; key: "FG_VIDEO"
                    text: "Modo vídeo / anime 24 fps"
                    note: "Prioriza ritmo constante para películas y anime a 23,976/24/25/30 fps."
                }
                Switch {
                    id: vigiaToggle
                    objectName: "vigiaToggle"
                    width: parent.width
                    checked: backend.vigiaRunning
                    onToggled: backend.toggleVigia()
                    text: "Auto-vigía (freegeneration vigia)"
                    property string note: backend.vigiaRunning
                        ? "Activo: detecta juegos con perfil guardado y arranca por fuera sin tocar Steam."
                        : "Inactivo: enciéndalo para activar el modo externo al abrir juegos con perfil."
                    Tip { of: "vigia" }
                    padding: 0; spacing: 12 * win.u
                    Accessible.name: text; Accessible.description: tips["vigia"] ?? ""
                    indicator: Rectangle {
                        width: 42 * win.u; height: 22 * win.u; radius: height / 2
                        color: vigiaToggle.checked ? win.accent : win.raised; border.width: vigiaToggle.checked ? 0 : win.u; border.color: win.line
                        Rectangle {
                            width: 16 * win.u; height: width; radius: width / 2; y: 3 * win.u
                            x: vigiaToggle.checked ? parent.width - width - 3 * win.u : 3 * win.u
                            color: vigiaToggle.checked ? win.base : win.soft
                            Behavior on x { NumberAnimation { duration: 120 } }
                        }
                        Ring { on: vigiaToggle.visualFocus; radius: height / 2 }
                    }
                    contentItem: Column {
                        leftPadding: 54 * win.u
                        Text { text: vigiaToggle.text; color: win.ink; font: vigiaToggle.font; width: parent.width - parent.leftPadding; wrapMode: Text.Wrap }
                        Text { text: vigiaToggle.note; color: win.soft; font.family: win.font.family; font.pixelSize: 13 * win.u; width: parent.width - parent.leftPadding; wrapMode: Text.Wrap }
                    }
                }
                Toggle { width: parent.width; key: "FG_MANGOHUD"; text: "Abrir con MangoHud" }
                Toggle { width: parent.width; key: "FG_SHOW_FPS"; text: "Mostrar FPS al iniciar"; note: "Shift+F3 cambia la vista o la oculta durante la sesión." }
                Toggle { width: parent.width; key: "FG_FREESYNC"; inverted: true; enabled: !win.p.FG_INSIDE; text: "Apagar FreeSync al interpolar"; note: "Solo por fuera." }
                Toggle { width: parent.width; key: "FG_LOG"; text: "Guardar registro"; note: "Para buscar fallos. Déjelo apagado para jugar." }
                Row {
                    spacing: 10 * win.u
                    PlainButton { of: "steam"; text: "Copiar línea para Steam"; onClicked: backend.copy() }
                    PlainButton { of: "serie"; text: "Valores de serie"; enabled: win.game.saved; onClicked: backend.forget() }
                }
            }
        }
    }
}
