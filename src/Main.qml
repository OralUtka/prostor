import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import Prostor

ApplicationWindow {
    id: win
    width: 1200
    height: 760
    minimumWidth: 800
    minimumHeight: 500
    visible: true
    title: qsTr("Prostor")
    color: "#0e0e10"

    Material.theme: Material.Dark
    Material.accent: theme.accent
    Material.roundedScale: theme.radius

    property bool helpVisible: false
    property string opened: ""
    property string target: ""
    property var details: ({})
    property int page: 0
    property var picked: ({})
    readonly property var chosen: backend.suggestions.filter(s => picked[s.id] && !s.review && !backend.blocked[s.id])
    readonly property real chosenBytes: chosen.reduce((sum, s) => sum + s.bytes, 0)
    readonly property var healthColors: ["#81c784", "#ffb74d", "#e57373", "#9e9e9e"]

    Shortcut { sequence: "?"; context: Qt.ApplicationShortcut; onActivated: win.helpVisible = !win.helpVisible }
    Shortcut { sequence: "Q"; context: Qt.ApplicationShortcut; onActivated: Qt.quit() }
    Shortcut { sequence: "Space"; context: Qt.ApplicationShortcut; onActivated: backend.rescan() }
    Shortcut { sequences: ["+", "="]; context: Qt.ApplicationShortcut; onActivated: map.levels++ }
    Shortcut { sequence: "-"; context: Qt.ApplicationShortcut; onActivated: map.levels-- }
    Shortcut { sequence: "Backspace"; context: Qt.ApplicationShortcut; onActivated: backend.up() }
    Shortcut { sequence: "Escape"; context: Qt.ApplicationShortcut
        onActivated: { if (win.helpVisible) win.helpVisible = false; else backend.stop() } }

    function showProperties(path) {
        win.details = backend.properties(path)
        if (win.details.path) sheet.open()
    }

    function askTrash(path) {
        confirm.ids = []
        confirm.path = path
        confirm.title = qsTr("Move to the trash?")
        confirm.body = path
        confirm.open()
    }

    function pick(id, on) {
        const next = Object.assign({}, win.picked)
        next[id] = on
        win.picked = next
    }

    // Package names are all shown: that is what has to be looked at.
    function listing(s) {
        const names = s.items.map(i => i.path)
        const shown = s.caution ? names.join(", ") : names.slice(0, 12).join("\n")
        return shown
    }

    function askClean(list) {
        confirm.ids = list.map(s => s.id)
        if (list.length === 1) {
            const s = list[0]
            confirm.title = qsTr("Delete permanently: %1 (%2)?").arg(s.title).arg(s.size)
            confirm.body = s.explanation + "\n\n" + win.listing(s)
        } else {
            confirm.title = qsTr("Delete permanently: selected items (%1)?").arg(backend.formatSize(win.chosenBytes))
            confirm.body = list.map(s => "• " + s.title + " — " + s.size + (s.caution ? "\n" + win.listing(s) : "")).join("\n")
        }
        confirm.open()
    }

    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: Qt.application.layoutDirection === Qt.RightToLeft
        LayoutMirroring.childrenInherit: true

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 12
            spacing: 10

            // Places to look at: one tile each, disks with how full they are.
            RowLayout {
                spacing: 8
                Repeater {
                    model: backend.disks
                    Rectangle {
                        id: tile
                        required property var modelData
                        Layout.fillWidth: true
                        Layout.preferredWidth: 1
                        implicitHeight: 54
                        radius: theme.radius
                        color: tileMouse.containsMouse ? "#26262c" : "#1a1a1e"
                        opacity: backend.busy ? 0.5 : 1

                        Column {
                            anchors.verticalCenter: parent.verticalCenter
                            x: 10
                            width: parent.width - 20
                            spacing: 5
                            Label {
                                width: parent.width
                                readonly property int level: tile.modelData.disk ? (health.levels[tile.modelData.path] || 0) : 0
                                text: (level === 1 || level === 2 ? "⚠ " : "") + tile.modelData.label
                                color: level === 1 || level === 2 ? win.healthColors[level] : "white"
                                font.bold: true
                                elide: Text.ElideRight
                            }
                            Rectangle {
                                visible: !!tile.modelData.disk
                                width: parent.width; height: 4
                                color: "#3a3a42"
                                Rectangle {
                                    width: parent.width * (tile.modelData.used || 0)
                                    height: parent.height
                                    color: (tile.modelData.used || 0) > 0.9 ? "#e57373" : theme.accent
                                }
                            }
                            Label { visible: !!tile.modelData.disk; text: tile.modelData.free || ""; font.pixelSize: 11; opacity: 0.7 }
                        }
                        MouseArea {
                            id: tileMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            enabled: !backend.busy
                            cursorShape: Qt.PointingHandCursor
                            onClicked: backend.open(tile.modelData.path)
                        }
                    }
                }
            }

            RowLayout {
                spacing: 4
                ToolButton {
                    text: "←  " + qsTr("Up")
                    enabled: backend.canGoUp
                    onClicked: backend.up()
                }
                ListView {
                    Layout.fillWidth: true
                    implicitHeight: 36
                    orientation: ListView.Horizontal
                    clip: true
                    model: backend.crumbs
                    onCountChanged: Qt.callLater(positionViewAtEnd)
                    delegate: Row {
                        required property var modelData
                        required property int index
                        Label { visible: index > 0; text: "›"; opacity: 0.5; anchors.verticalCenter: parent.verticalCenter }
                        ToolButton { text: modelData.label; height: 36; onClicked: backend.zoom(modelData.path) }
                    }
                }
                Label { text: backend.busy ? backend.progress : backend.summary; elide: Text.ElideRight; Layout.maximumWidth: 420; opacity: 0.8 }
                Item { implicitWidth: 12 }
                Label { text: qsTr("Detail"); opacity: 0.7 }
                ToolButton { text: "−"; enabled: map.levels > 1; onClicked: map.levels-- }
                Label { text: map.levels }
                ToolButton { text: "+"; enabled: map.levels < 6; onClicked: map.levels++ }
                ToolButton { text: backend.busy ? qsTr("Stop") : qsTr("Rescan"); onClicked: backend.busy ? backend.stop() : backend.rescan() }
                ToolButton {
                    visible: updates.latest !== ""
                    text: "⬆ " + qsTr("Version %1 is out").arg(updates.latest)
                    Material.foreground: theme.accent
                    onClicked: updates.open()
                }
                ToolButton {
                    text: "🌐 " + translator.language.toUpperCase()
                    enabled: !backend.busy
                    onClicked: languages.popup()
                    Menu {
                        id: languages
                        background: Rectangle { implicitWidth: 260; color: "#1a1a1e"; radius: theme.radius; border.color: "#55555f" }
                        Repeater {
                            model: [["", qsTr("System default")], ["en", "English"], ["ru", "Русский"], ["uk", "Українська"],
                                    ["de", "Deutsch"], ["es", "Español"], ["fr", "Français"], ["pt-BR", "Português (Brasil)"],
                                    ["zh-CN", "简体中文"]]
                            MenuItem {
                                required property var modelData
                                text: modelData[1]
                                checkable: true
                                checked: translator.choice === modelData[0]
                                onTriggered: translator.choice = modelData[0]
                            }
                        }
                        MenuSeparator {}
                        MenuItem {
                            text: qsTr("Check for updates")
                            checkable: true
                            checked: updates.enabled
                            onTriggered: updates.enabled = checked
                        }
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 12

                Item {
                    Layout.fillWidth: true
                    Layout.fillHeight: true

                    Treemap {
                        id: map
                        anchors.fill: parent
                        source: backend
                        onWidthChanged: update()
                        onHeightChanged: update()

                        // Outline of what a click would act on.
                        Rectangle {
                            visible: map.hovered !== ""
                            x: map.hoveredRect.x; y: map.hoveredRect.y
                            width: map.hoveredRect.width; height: map.hoveredRect.height
                            color: "#22ffffff"
                            border.color: "white"
                            border.width: 2
                        }

                        MouseArea {
                            id: mapMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            acceptedButtons: Qt.LeftButton | Qt.RightButton | Qt.BackButton
                            cursorShape: map.hovered ? Qt.PointingHandCursor : Qt.ArrowCursor
                            onPositionChanged: mouse => map.hover(mouse.x, mouse.y)
                            onExited: map.unhover()
                            // Wheel: forward opens what is under the pointer, back goes up.
                            property real turned: 0
                            onWheel: wheel => {
                                turned += wheel.angleDelta.y
                                if (Math.abs(turned) < 120) return
                                if (turned > 0) { const path = map.pathAt(wheel.x, wheel.y); if (path) backend.zoom(path) }
                                else backend.up()
                                turned = 0
                            }
                            onClicked: mouse => {
                                if (mouse.button === Qt.BackButton) { backend.up(); return }
                                const path = map.pathAt(mouse.x, mouse.y)
                                if (!path) return
                                if (mouse.button === Qt.RightButton) { win.target = path; menu.popup(mapMouse, mouse.x, mouse.y) }
                                else backend.zoom(path)
                            }
                        }

                        Rectangle {
                            visible: map.hovered !== "" && !menu.visible
                            x: Math.max(0, Math.min(mapMouse.mouseX + 16, map.width - width))
                            y: mapMouse.mouseY + 20 + height > map.height ? mapMouse.mouseY - height - 8 : mapMouse.mouseY + 20
                            width: Math.min(tip.implicitWidth + 20, map.width)
                            height: tip.implicitHeight + 14
                            radius: theme.radius
                            color: "#f0101014"
                            border.color: "#55555f"
                            Column {
                                id: tip
                                x: 10; y: 7
                                Label {
                                    width: Math.min(implicitWidth, map.width - 20)
                                    text: map.hovered
                                    elide: Text.ElideMiddle
                                }
                                Label { text: map.hoveredInfo; font.bold: true; color: theme.accent }
                            }
                        }
                    }
                    BusyIndicator { anchors.centerIn: parent; running: backend.busy }
                }

                ColumnLayout {
                    Layout.preferredWidth: 360
                    Layout.maximumWidth: 360
                    Layout.fillHeight: true

                    TabBar {
                        Layout.fillWidth: true
                        currentIndex: win.page
                        onCurrentIndexChanged: win.page = currentIndex
                        background: null
                        TabButton { text: qsTr("Cleanup") }
                        TabButton { text: qsTr("Games") }
                        TabButton { text: (health.worst > 0 ? "⚠ " : "") + qsTr("Health") }
                    }
                    Label {
                        visible: win.page === 0 && backend.safeTotal !== ""
                        text: qsTr("Safe to free: %1").arg(backend.safeTotal)
                        color: "#81c784"
                    }
                    Button {
                        Layout.fillWidth: true
                        visible: win.page === 0 && win.chosen.length > 0
                        enabled: !backend.busy
                        highlighted: true
                        text: qsTr("Clean selected (%1)").arg(backend.formatSize(win.chosenBytes))
                        onClicked: win.askClean(win.chosen)
                    }
                    Label {
                        visible: win.page === 0 && !backend.busy && backend.suggestions.length === 0
                        text: qsTr("Nothing worth cleaning was found.")
                        opacity: 0.6
                    }

                    ListView {
                        id: cards
                        visible: win.page === 0
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        spacing: 6
                        model: backend.suggestions
                        ScrollBar.vertical: ScrollBar {}

                        delegate: Rectangle {
                            id: card
                            required property var modelData
                            readonly property bool expanded: win.opened === modelData.id
                            width: ListView.view.width - 10
                            height: content.implicitHeight + 20
                            radius: theme.radius
                            color: cardMouse.containsMouse ? "#222228" : "#1a1a1e"

                            // The whole card opens and closes; buttons sit above this.
                            MouseArea {
                                id: cardMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: win.opened = card.expanded ? "" : card.modelData.id
                            }

                            ColumnLayout {
                                id: content
                                x: 10; y: 10
                                width: parent.width - 20
                                spacing: 4

                                RowLayout {
                                    Rectangle { implicitWidth: 8; implicitHeight: 8; radius: 4
                                        color: card.modelData.review || card.modelData.caution ? "#ffb74d" : "#81c784" }
                                    CheckBox {
                                        visible: !card.modelData.review
                                        enabled: !backend.busy && !backend.blocked[card.modelData.id]
                                        padding: 0
                                        checked: !!win.picked[card.modelData.id]
                                        onToggled: win.pick(card.modelData.id, checked)
                                    }
                                    Label { Layout.fillWidth: true; text: card.modelData.title; font.bold: true; wrapMode: Text.Wrap }
                                    Label { text: card.modelData.size; font.bold: true }
                                    Button {
                                        visible: !card.modelData.review
                                        flat: true
                                        enabled: !backend.busy && !backend.blocked[card.modelData.id]
                                        text: qsTr("Clean")
                                        onClicked: win.askClean([card.modelData])
                                    }
                                }
                                Label {
                                    Layout.fillWidth: true
                                    visible: !!backend.blocked[card.modelData.id]
                                    text: qsTr("Running now: %1. Close it to clean.").arg(backend.blocked[card.modelData.id] || "")
                                    color: "#ffb74d"
                                    wrapMode: Text.Wrap
                                    font.pixelSize: 12
                                }
                                Label {
                                    Layout.fillWidth: true
                                    visible: card.expanded
                                    text: (card.modelData.review || card.modelData.caution ? qsTr("Look first") : qsTr("Safe to remove"))
                                          + ". " + card.modelData.explanation
                                    wrapMode: Text.Wrap
                                    font.pixelSize: 12
                                    opacity: 0.7
                                }
                                Repeater {
                                    model: card.expanded ? card.modelData.items.slice(0, 40) : []
                                    RowLayout {
                                        Label {
                                            Layout.fillWidth: true
                                            text: modelData.path.split("/").slice(-2).join("/")
                                            elide: Text.ElideMiddle
                                            font.pixelSize: 12
                                            HoverHandler { id: over }
                                            ToolTip.visible: over.hovered
                                            ToolTip.text: modelData.path
                                        }
                                        Label { text: modelData.size; font.pixelSize: 12 }
                                        ToolButton { visible: modelData.path.startsWith("/"); text: qsTr("Open"); font.pixelSize: 12; onClicked: backend.reveal(modelData.path) }
                                        ToolButton {
                                            visible: card.modelData.review
                                            text: qsTr("Trash")
                                            font.pixelSize: 12
                                            onClicked: win.askTrash(modelData.path)
                                        }
                                    }
                                }
                            }
                        }
                    }

                    RowLayout {
                        visible: win.page === 1
                        Label { Layout.fillWidth: true; text: qsTr("Installed: %1").arg(backend.gamesTotal); opacity: 0.8 }
                        ToolButton {
                            text: backend.gamesByAge ? qsTr("Long unplayed first") : qsTr("Largest first")
                            onClicked: backend.gamesByAge = !backend.gamesByAge
                        }
                    }
                    ListView {
                        visible: win.page === 1
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        spacing: 6
                        model: backend.games
                        ScrollBar.vertical: ScrollBar {}

                        delegate: Rectangle {
                            id: game
                            required property var modelData
                            width: ListView.view.width - 10
                            height: info.implicitHeight + 16
                            radius: theme.radius
                            color: "#1a1a1e"

                            ColumnLayout {
                                id: info
                                x: 10; y: 8
                                width: parent.width - 20
                                spacing: 0
                                RowLayout {
                                    Label { Layout.fillWidth: true; text: game.modelData.name; font.bold: true; elide: Text.ElideRight }
                                    Label { text: game.modelData.size; font.bold: true }
                                }
                                RowLayout {
                                    Label {
                                        Layout.fillWidth: true
                                        text: game.modelData.disk + " · " + game.modelData.played
                                        font.pixelSize: 12
                                        opacity: 0.7
                                        elide: Text.ElideRight
                                    }
                                    ToolButton { text: qsTr("On map"); font.pixelSize: 12; enabled: !backend.busy; onClicked: backend.open(game.modelData.path) }
                                    ToolButton { text: qsTr("Uninstall"); font.pixelSize: 12; onClicked: backend.uninstall(game.modelData.id) }
                                }
                            }
                        }
                    }

                    ListView {
                        visible: win.page === 2
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        spacing: 6
                        model: health.disks
                        ScrollBar.vertical: ScrollBar {}

                        delegate: Rectangle {
                            id: drive
                            required property var modelData
                            width: ListView.view.width - 10
                            height: state.implicitHeight + 20
                            radius: theme.radius
                            color: "#1a1a1e"

                            ColumnLayout {
                                id: state
                                x: 10; y: 10
                                width: parent.width - 20
                                spacing: 4
                                RowLayout {
                                    Label { Layout.fillWidth: true; text: drive.modelData.name; font.bold: true; elide: Text.ElideRight }
                                    Label {
                                        text: [qsTr("Healthy"), qsTr("Attention"), qsTr("Danger"), qsTr("Unknown")][drive.modelData.level]
                                        color: win.healthColors[drive.modelData.level]
                                        font.bold: true
                                    }
                                }
                                Label { Layout.fillWidth: true; text: drive.modelData.model; font.pixelSize: 12; opacity: 0.7; elide: Text.ElideRight }
                                Label { Layout.fillWidth: true; text: drive.modelData.facts; font.pixelSize: 12; opacity: 0.7; wrapMode: Text.Wrap }
                                Repeater {
                                    model: drive.modelData.notes
                                    Label { Layout.fillWidth: true; text: modelData; font.pixelSize: 12; wrapMode: Text.Wrap }
                                }
                            }
                        }
                    }
                }
            }

            Label {
                Layout.fillWidth: true
                elide: Text.ElideMiddle
                text: backend.message || qsTr("Click or wheel: open folder · Right click: actions · ?: keys")
                font.pixelSize: 12
                opacity: 0.7
            }
        }

        Menu {
            id: menu
            background: Rectangle { implicitWidth: 260; color: "#1a1a1e"; radius: theme.radius; border.color: "#55555f" }
            MenuItem { text: qsTr("Properties"); onTriggered: win.showProperties(win.target) }
            MenuItem { text: qsTr("Open in file manager"); onTriggered: backend.reveal(win.target) }
            MenuItem { text: qsTr("Copy path"); onTriggered: backend.copy(win.target) }
            MenuItem { text: qsTr("Move to trash"); enabled: backend.removable(win.target); onTriggered: win.askTrash(win.target) }
        }

        Dialog {
            id: sheet
            anchors.centerIn: parent
            background: Rectangle { color: "#1a1a1e"; radius: theme.radius; border.color: "#55555f" }
            Overlay.modal: Rectangle { color: "#b0000000" }
            width: 600
            modal: true
            title: win.details.name || ""

            contentItem: ColumnLayout {
                spacing: 8
                Image {
                    visible: !!win.details.picture
                    source: win.details.picture || ""
                    Layout.fillWidth: true
                    Layout.preferredHeight: 180
                    sourceSize.height: 360
                    fillMode: Image.PreserveAspectFit
                    asynchronous: true
                }
                TextEdit {
                    Layout.fillWidth: true
                    text: win.details.path || ""
                    readOnly: true
                    selectByMouse: true
                    wrapMode: TextEdit.WrapAnywhere
                    color: "#b0b0b8"
                    font.pixelSize: 12
                }
                GridLayout {
                    columns: 2
                    columnSpacing: 16
                    Repeater {
                        model: win.details.rows || []
                        Label {
                            required property var modelData
                            required property int index
                            Layout.row: index; Layout.column: 0
                            Layout.alignment: Qt.AlignTop
                            text: modelData.label
                            opacity: 0.6
                        }
                    }
                    Repeater {
                        model: win.details.rows || []
                        Label {
                            required property var modelData
                            required property int index
                            Layout.row: index; Layout.column: 1
                            Layout.fillWidth: true
                            text: modelData.value
                            wrapMode: Text.Wrap
                        }
                    }
                }
            }

            footer: RowLayout {
                spacing: 4
                Item { Layout.fillWidth: true }
                Button { flat: true; text: qsTr("Open in file manager"); onClicked: backend.reveal(win.details.path) }
                Button { flat: true; text: qsTr("Copy path"); onClicked: backend.copy(win.details.path) }
                Button {
                    flat: true
                    text: qsTr("Move to trash")
                    enabled: sheet.opened && backend.removable(win.details.path)
                    onClicked: { sheet.close(); win.askTrash(win.details.path) }
                }
                Button { flat: true; text: qsTr("Close"); onClicked: sheet.close() }
                Item { implicitWidth: 8; implicitHeight: 56 }
            }
        }

        Dialog {
            id: confirm
            background: Rectangle { color: "#1a1a1e"; radius: theme.radius; border.color: "#55555f" }
            Overlay.modal: Rectangle { color: "#b0000000" }
            property var ids: []
            property string path
            property string body
            anchors.centerIn: parent
            width: 560
            modal: true
            standardButtons: Dialog.Ok | Dialog.Cancel
            Label { width: parent.width; text: confirm.body; wrapMode: Text.Wrap }
            onAccepted: confirm.ids.length ? backend.clean(confirm.ids) : backend.trash(confirm.path)
        }

        Rectangle {
            visible: win.helpVisible
            anchors.centerIn: parent
            width: 360
            height: keys.implicitHeight + 40
            radius: theme.radius
            color: "#1a1a1e"
            border.color: theme.accent
            Label {
                id: keys
                anchors.centerIn: parent
                lineHeight: 1.5
                text: [qsTr("Space — rescan"), qsTr("Backspace — up one folder"), qsTr("+ and - — more or fewer levels"), qsTr("Escape — stop scanning"),
                       qsTr("? — this help"), qsTr("Q — quit")].join("\n")
            }
        }
    }
}
