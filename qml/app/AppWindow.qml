import QtQuick
import QtQml
import QtQuick.Layouts
import QtQuick.Controls
import QtQuick.Shapes
import QtQuick.Window

import Arachnel.Core 1.0
import Qcm.Material as MD

MD.ApplicationWindow {
    id: root

    visible: true
    width: 1450
    height: 900
    // Small enough for half-screen Win+Arrow snapping on a 1920 px display (960 px wide).
    minimumWidth: 900
    minimumHeight: 680
    title: qsTr("Arachnel")
    color: MD.Token.color.surface_container
    flags: customTitleBar ? (Qt.Window | Qt.FramelessWindowHint) : Qt.Window

    readonly property bool customTitleBar: Qt.platform.os === "windows"

    MD.MProp.textColor: MD.MProp.color.on_surface
    MD.MProp.backgroundColor: MD.MProp.color.surface_container

    property int windowClass: MD.Token.window_class.select_type(width)
    MD.MProp.size.windowClass: windowClass
    property bool wasMaximized: false

    onVisibilityChanged: function (v) {
        if (v === Window.Maximized)
            root.wasMaximized = true
        else if (v === Window.Windowed)
            root.wasMaximized = false
    }

    Timer {
        id: windowClassTimer
        interval: 200
        onTriggered: {
            const next = MD.Token.window_class.select_type(root.width)
            if (next !== root.windowClass)
                root.windowClass = next
        }
    }
    onWidthChanged: windowClassTimer.restart()

    property int pageIndex: 0
    property bool detailsOpen: pageStack.depth > 1
    property string detailsGameId: ""
    property bool detailsFromCatalog: false
    readonly property int downloadBadge: Core.jobs.activeCount

    function goToPage(index) {
        if (pageStack.depth > 1)
            pageStack.navigateToRoot()

        root.detailsGameId = ""
        root.pageIndex = index
        // Tab opacity crossfade can leave Discover/Catalog scrolled under the clip.
        Qt.callLater(function () {
            if (pageStack.currentItem && pageStack.currentItem.fixCatalogViewports)
                pageStack.currentItem.fixCatalogViewports()
        })
    }

    function openCatalogWithQuery(query) {
        // Discover "All games" / search / filters → Catalog tab in the rail.
        root.goToPage(2)
        const q = query || ""
        function tryShow(attempt) {
            const pages = pageStack.currentItem
            const page = pages && pages.catalogBrowsePage
            if (page) {
                page.showBrowseAll(q)
                return
            }
            if (attempt < 30)
                Qt.callLater(function () { tryShow(attempt + 1) })
        }
        Qt.callLater(function () { tryShow(0) })
    }

    function openSettingsSection(sectionId, createSource) {
        root.goToPage(6)
        function tryOpen(attempt) {
            const pages = pageStack.currentItem
            const screen = pages && pages.settingsScreen
            if (screen) {
                screen.open(sectionId, createSource)
                return
            }
            if (attempt < 30)
                Qt.callLater(function () { tryOpen(attempt + 1) })
        }
        Qt.callLater(function () { tryOpen(0) })
    }

    // The rail's search pill and Ctrl+K: open the catalog with the search field focused.
    function openCatalogSearch() {
        root.goToPage(2)
        function tryFocus(attempt) {
            const pages = pageStack.currentItem
            const page = pages && pages.catalogBrowsePage
            if (page && page.focusSearch) {
                page.focusSearch()
                return
            }
            if (attempt < 30)
                Qt.callLater(function () { tryFocus(attempt + 1) })
        }
        Qt.callLater(function () { tryFocus(0) })
    }

    function openGameDetails(gameId, fromCatalog) {
        // Capture before push - StackView hide can zero catalog contentY.
        if (fromCatalog && pageStack.currentItem
                && pageStack.currentItem.captureActiveCatalogScroll)
            pageStack.currentItem.captureActiveCatalogScroll(gameId)
        root.detailsGameId = gameId
        root.detailsFromCatalog = !!fromCatalog
        pageStack.navigatePush(detailsPageComponent, {
                                   "gameId": gameId,
                                   "fromCatalog": !!fromCatalog
                               })
    }

    function raiseMainWindow() {
        if (root.visibility === Window.Minimized || root.visibility === Window.Hidden) {
            if (root.wasMaximized)
                root.showMaximized()
            else
                root.showNormal()
        }
        root.raise()
        root.requestActivate()
        // Windows often blocks Qt raise when focus came from a second instance;
        // Core retries with native SetForegroundWindow.
        Core.forceActivateMainWindow()
    }

    function handleDeepLink(gameId) {
        const id = (gameId || "").trim()
        if (!id.length)
            return
        root.raiseMainWindow()
        root.openGameDetails(id, true)
        Core.consumePendingDeepLink()
    }

    function closeGameDetails() {
        if (pageStack.canPop)
            pageStack.navigatePop()
        root.detailsGameId = ""
        Qt.callLater(function () {
            if (pageStack.currentItem && pageStack.currentItem.fixCatalogViewports)
                pageStack.currentItem.fixCatalogViewports()
            if (pageStack.currentItem && pageStack.currentItem.restoreActiveCatalogScroll)
                pageStack.currentItem.restoreActiveCatalogScroll()
        })
    }

    function addonIdsForInstall(addonIds) {
        const out = []
        if (!addonIds)
            return out
        const len = addonIds.length !== undefined ? addonIds.length : 0
        for (let i = 0; i < len; ++i) {
            const id = String(addonIds[i] || "").trim()
            if (id.length)
                out.push(id)
        }
        return out
    }

    function beginCatalogInstall(entryId, libraryId, addonIds, sourceId) {
        const sid = sourceId || ""
        if (sid.length)
            Core.installCatalogEntryFromSource(entryId, sid, libraryId || "",
                                               root.addonIdsForInstall(addonIds))
        else
            Core.installCatalogEntry(entryId, libraryId || "", root.addonIdsForInstall(addonIds))
    }

    Component.onCompleted: {
        Appearance.apply()
        if (Qt.platform.os === "linux")
            Core.refreshProtonLatestRelease()
        if (!Core.settings.onboardingCompleted)
            Qt.callLater(function () { onboardingSheet.openWizard() })
        else if (Core.hasPendingCrashReport())
            Qt.callLater(function () { crashReportDialog.open() })
        // After first paint, warm Discover/Catalog so the first rail click isn't a cold create.
        catalogWarmTimer.start()
        if ((Core.pendingDeepLinkGameId || "").length > 0) {
            const id = Core.pendingDeepLinkGameId
            Qt.callLater(function () { root.handleDeepLink(id) })
        }
        Qt.callLater(function () {
            updateSuggestionOverlay()
        })
    }

    Timer {
        id: catalogWarmTimer
        interval: 600
        repeat: false
        onTriggered: {
            // Don't instantiate Catalog/GridView while a huge merge is about to land.
            if (Core.catalogLoading) {
                catalogWarmTimer.interval = 800
                catalogWarmTimer.start()
                return
            }
            if (pageStack.currentItem && pageStack.currentItem.warmCatalogLoaders)
                pageStack.currentItem.warmCatalogLoaders()
        }
    }

    // Hang watchdog writes a pending report while the app is still alive.
    Timer {
        interval: 4000
        running: root.active
        repeat: true
        onTriggered: {
            if (!Core.hasPendingCrashReport())
                return
            if (crashReportDialog.opened || crashReportDialog.visible)
                return
            if (onboardingSheet.item && onboardingSheet.item.visible)
                return
            crashReportDialog.open()
        }
    }

    onClosing: function (close) {
        close.accepted = true
        Qt.quit()
    }

    Connections {
        target: Core
        function onUserNoticeChanged() {
            if (Core.userNotice.length > 0)
                snackbar.show(Core.userNotice)
        }
        function onDeepLinkRequested(gameId) {
            root.handleDeepLink(gameId)
        }
        function onActivationRequested() {
            root.raiseMainWindow()
        }
        function onRunningGameChanged() {
            // In Steam Gaming Mode the launcher is a fullscreen surface that
            // otherwise keeps focus over a freshly booted game. Step aside so
            // the game window takes focus; restore when the game exits.
            if (Core.gameRunning && Core.gamingMode)
                root.hide()
            else if (!Core.gameRunning)
                root.raiseMainWindow()
        }
        function onLaunchOptionSelectionRequested(gameId, options) {
            selectLaunchOptionDialog.openForGame(gameId, options)
        }
    }

    Connections {
        target: Core.appUpdater
        function onUpdateCheckFinished(available, latestVersion) {
            if (available && !Core.appUpdater.downloading)
                appUpdateSheet.openForVersion(latestVersion)
        }
    }

    readonly property var navModel: [
        {
            name: qsTr("Library"),
            icon: MD.Token.icon.sports_esports
        },
        {
            name: qsTr("Discover"),
            icon: MD.Token.icon.auto_awesome
        },
        {
            name: qsTr("Catalog"),
            icon: MD.Token.icon.storefront
        },
        {
            name: qsTr("Friends"),
            icon: MD.Token.icon.groups
        },
        {
            name: qsTr("Favorites"),
            icon: MD.Token.icon.favorite
        },
        {
            name: qsTr("Downloads"),
            icon: MD.Token.icon.downloading,
            showDownloadBadge: true
        }
    ]

    // Main rail tabs stay mounted after first open; keep the crossfade snappy.
    readonly property int mainTabDuration: AppMotion.fast

    Component {
        id: mainPagesComponent
        Item {
            id: mainPages

            // Always follow the window rail index. Writing this property used to
            // break the binding and leave Discover visible while Catalog was selected.
            readonly property int pageIndex: root.pageIndex
            // Loader.item — null until Catalog tab is opened once.
            readonly property var catalogBrowsePage: catalogBrowseLoader.item
            readonly property var settingsScreen: settingsLoader.item
            readonly property var discoverPage: discoverLoader.item

            transformOrigin: Item.Center

            function activeCatalogPage() {
                if (mainPages.pageIndex === 1)
                    return discoverLoader.item
                if (mainPages.pageIndex === 2)
                    return catalogBrowseLoader.item
                return null
            }

            function captureActiveCatalogScroll(entryId) {
                const page = mainPages.activeCatalogPage()
                if (page && page.captureBrowseScroll)
                    page.captureBrowseScroll(entryId || "")
            }

            function restoreActiveCatalogScroll() {
                const page = mainPages.activeCatalogPage()
                if (page && page.restoreBrowseScroll)
                    page.restoreBrowseScroll()
            }

            function fixCatalogViewports() {
                // Discover + Catalog tabs both host scrollable headers.
                for (let i = 0; i < children.length; ++i) {
                    const child = children[i]
                    if (child && child.fixViewport)
                        child.fixViewport()
                    // Loader hosts CatalogPage as item.
                    if (child && child.item && child.item.fixViewport)
                        child.item.fixViewport()
                }
            }

            function warmCatalogLoaders() {
                // Create Discover/Catalog off-tab (enabled=false → catalog model stays null).
                if (!discoverLoader.keepAlive) {
                    discoverLoader.keepAlive = true
                    discoverLoader.active = true
                }
                if (!catalogBrowseLoader.keepAlive) {
                    catalogBrowseLoader.keepAlive = true
                    catalogBrowseLoader.active = true
                }
            }

            StackView.onStatusChanged: {
                if (StackView.status === StackView.Active) {
                    opacity = 1
                    scale = 1
                    Qt.callLater(function () {
                        mainPages.fixCatalogViewports()
                        mainPages.restoreActiveCatalogScroll()
                    })
                }
            }

            // Soft opacity crossfade only. Scale on mounted Flickables (Discover
            // shelves) throws contentY under the pane clip after tab switches.
            LibraryPage {
                anchors.fill: parent
                opacity: mainPages.pageIndex === 0 ? 1 : 0
                // Fully faded-out tabs stop painting (they stay mounted for instant switches).
                visible: opacity > 0
                enabled: mainPages.pageIndex === 0 && opacity > 0.99
                onOpenGame: function (id) { root.openGameDetails(id, false) }
                onOpenCatalog: root.goToPage(2)
                onOpenDownloads: root.goToPage(5)
                onOpenSettings: settingsSheet.openSettings()
                onAddSourceRequested: settingsSheet.openPlugins()

                Behavior on opacity {
                    NumberAnimation {
                        duration: root.mainTabDuration
                        easing: AppMotion.emphasizedDecelerate
                    }
                }
            }

            Loader {
                id: discoverLoader
                anchors.fill: parent
                // Keep alive after first open so tab switches aren't a cold CatalogPage create.
                property bool keepAlive: false
                active: mainPages.pageIndex === 1 || keepAlive
                asynchronous: true
                // A faded-out page must not stay visible: its shimmer animations would keep the
                // scene graph rendering ~140 frames/s while the app is idle.
                visible: status === Loader.Ready && opacity > 0
                opacity: mainPages.pageIndex === 1 ? 1 : 0
                onLoaded: keepAlive = true
                sourceComponent: Component {
                    CatalogPage {
                        anchors.fill: parent
                        browseOnly: false
                        peekLeftEdge: navRail.width
                        enabled: mainPages.pageIndex === 1
                        onOpenGame: function (id) { root.openGameDetails(id, true) }
                        onOpenSettings: settingsSheet.openSettings()
                        onAddSourceRequested: settingsSheet.openPlugins()
                        onOpenFullCatalog: function (query) {
                            browseAllMode = false
                            root.openCatalogWithQuery(query)
                        }
                    }
                }

                Behavior on opacity {
                    NumberAnimation {
                        duration: root.mainTabDuration
                        easing: AppMotion.emphasizedDecelerate
                    }
                }
            }

            Loader {
                id: catalogBrowseLoader
                anchors.fill: parent
                property bool keepAlive: false
                active: mainPages.pageIndex === 2 || keepAlive
                asynchronous: true
                // A faded-out page must not stay visible: its shimmer animations would keep the
                // scene graph rendering ~140 frames/s while the app is idle.
                visible: status === Loader.Ready && opacity > 0
                opacity: mainPages.pageIndex === 2 ? 1 : 0
                onLoaded: keepAlive = true
                sourceComponent: Component {
                    CatalogPage {
                        anchors.fill: parent
                        browseOnly: true
                        peekLeftEdge: navRail.width
                        enabled: mainPages.pageIndex === 2
                        onOpenGame: function (id) { root.openGameDetails(id, true) }
                        onOpenSettings: settingsSheet.openSettings()
                        onAddSourceRequested: settingsSheet.openPlugins()
                    }
                }

                Behavior on opacity {
                    NumberAnimation {
                        duration: root.mainTabDuration
                        easing: AppMotion.emphasizedDecelerate
                    }
                }
            }

            // Building a CatalogPage takes over a second (async, time-sliced), so a first click on
            // the Catalog tab used to show an empty page for that long. Build that page in the
            // background shortly after startup instead; it only binds the model once enabled.
            // Discover stays lazy: its shelves load covers, which costs ~25 MB nobody asked for.
            Timer {
                id: catalogPreloadTimer
                interval: 1500
                running: true
                onTriggered: catalogBrowseLoader.keepAlive = true
            }

            Loader {
                id: settingsLoader
                anchors.fill: parent
                property bool keepAlive: false
                active: mainPages.pageIndex === 6 || keepAlive
                visible: status === Loader.Ready && opacity > 0
                opacity: mainPages.pageIndex === 6 ? 1 : 0
                onLoaded: keepAlive = true
                sourceComponent: Component {
                    SettingsScreen {
                        enabled: mainPages.pageIndex === 6
                    }
                }

                Behavior on opacity {
                    NumberAnimation {
                        duration: root.mainTabDuration
                        easing: AppMotion.emphasizedDecelerate
                    }
                }
            }

            BookmarksPage {
                anchors.fill: parent
                opacity: mainPages.pageIndex === 4 ? 1 : 0
                // Fully faded-out tabs stop painting (they stay mounted for instant switches).
                visible: opacity > 0
                enabled: mainPages.pageIndex === 4 && opacity > 0.99
                onOpenGame: function (id) { root.openGameDetails(id, true) }
                onOpenCatalog: root.goToPage(2)

                Behavior on opacity {
                    NumberAnimation {
                        duration: root.mainTabDuration
                        easing: AppMotion.emphasizedDecelerate
                    }
                }
            }

            DownloadsPage {
                anchors.fill: parent
                opacity: mainPages.pageIndex === 5 ? 1 : 0
                // Fully faded-out tabs stop painting (they stay mounted for instant switches).
                visible: opacity > 0
                enabled: mainPages.pageIndex === 5 && opacity > 0.99
                onOpenGame: function (id) { root.openGameDetails(id, false) }
                onOpenCatalog: root.goToPage(2)

                Behavior on opacity {
                    NumberAnimation {
                        duration: root.mainTabDuration
                        easing: AppMotion.emphasizedDecelerate
                    }
                }
            }

            FriendsPage {
                anchors.fill: parent
                opacity: mainPages.pageIndex === 3 ? 1 : 0
                // Fully faded-out tabs stop painting (they stay mounted for instant switches).
                visible: opacity > 0
                enabled: mainPages.pageIndex === 3 && opacity > 0.99
                onOpenGame: function (id) { root.openGameDetails(id, true) }
                onOpenSettings: settingsSheet.openFriends()

                Behavior on opacity {
                    NumberAnimation {
                        duration: root.mainTabDuration
                        easing: AppMotion.emphasizedDecelerate
                    }
                }
            }
        }
    }

    Component {
        id: detailsPageComponent
        GameDetailsPage {
            transformOrigin: Item.Center
            onBackRequested: root.closeGameDetails()
            onOpenSourcePicker: function (entryId, title) {
                installSourceSheet.openForEntry(entryId, title)
            }
            onOpenAddonPicker: function (entryId, title) {
                installAddonSheet.openForEntry(entryId, title)
            }
            onOpenInstallPicker: function (entryId, title, selectedAddonIds, sourceId) {
                const catalogAddons = Core.catalog.addonsFor(entryId)
                const fromPicker = (selectedAddonIds && selectedAddonIds.length > 0)
                                   || (catalogAddons && catalogAddons.length > 0)
                installLocationSheet.openForEntry(entryId, title, selectedAddonIds, fromPicker,
                                                  sourceId || "")
            }
            onOpenSteamidraTrust: steamidraTrustSheet.openTrust()
            onOpenSourcesRequested: settingsSheet.openSources()
            onProtonRequired: protonRequiredDialog.open()
        }
    }

    // Ctrl+1..6 jump between the rail tabs, Ctrl+, opens settings.
    Instantiator {
        model: root.navModel.length
        delegate: Shortcut {
            required property int index
            sequence: "Ctrl+" + (index + 1)
            onActivated: root.goToPage(index)
        }
    }

    Shortcut {
        sequence: "Ctrl+,"
        onActivated: settingsSheet.openSettings()
    }

    Shortcut {
        sequence: "Ctrl+K"
        onActivated: root.openCatalogSearch()
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        focus: true

        // Esc closes game details. Popups take the key first, so a dialog never also
        // navigates back.
        Keys.onEscapePressed: function (event) {
            if (root.detailsOpen) {
                root.closeGameDetails()
                event.accepted = true
            }
        }

        AppTitleBar {
            visible: root.customTitleBar
            Layout.fillWidth: true
            window: root
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            AppNavDrawer {
                id: navRail
                Layout.fillHeight: true
                model: root.navModel
                currentIndex: root.pageIndex
                downloadBadge: root.downloadBadge
                narrowWindow: root.width < 1100
                onActivated: function (index) { root.goToPage(index) }
                onSettingsRequested: settingsSheet.openSettings()
                onSearchRequested: root.openCatalogSearch()
            }

            ColumnLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.topMargin: MD.Token.spacing.small
                Layout.leftMargin: MD.Token.spacing.small
                Layout.rightMargin: MD.Token.spacing.small
                Layout.bottomMargin: MD.Token.spacing.small
                spacing: 0

                MD.Pane {
                    id: mainPane
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    padding: 0
                    radius: MD.Token.shape.corner.extra_large
                    corners: MD.Util.corners(radius)
                    backgroundColor: MD.Token.color.surface

                    Item {
                        id: mainPaneClip
                        anchors.fill: parent
                        clip: true

                        // Rounded corners without an offscreen layer. A layer + RoundClip over the
                        // whole pane re-rendered every page into a texture on every frame (each
                        // scrolled pixel). Instead the four corner gaps are covered with the window
                        // colour: a frame-shaped path (outer rect minus rounded rect, odd-even fill).
                        Shape {
                            id: cornerMask
                            anchors.fill: parent
                            z: 1000
                            preferredRendererType: Shape.CurveRenderer
                            readonly property real r: Math.min(mainPane.radius, width / 2, height / 2)

                            ShapePath {
                                fillRule: ShapePath.OddEvenFill
                                fillColor: root.color
                                strokeColor: "transparent"
                                strokeWidth: 0

                                // outer rectangle
                                startX: 0
                                startY: 0
                                PathLine { x: cornerMask.width; y: 0 }
                                PathLine { x: cornerMask.width; y: cornerMask.height }
                                PathLine { x: 0; y: cornerMask.height }
                                PathLine { x: 0; y: 0 }

                                // inner rounded rectangle
                                PathMove { x: cornerMask.r; y: 0 }
                                PathLine { x: cornerMask.width - cornerMask.r; y: 0 }
                                PathArc {
                                    x: cornerMask.width; y: cornerMask.r
                                    radiusX: cornerMask.r; radiusY: cornerMask.r
                                    direction: PathArc.Clockwise
                                }
                                PathLine { x: cornerMask.width; y: cornerMask.height - cornerMask.r }
                                PathArc {
                                    x: cornerMask.width - cornerMask.r; y: cornerMask.height
                                    radiusX: cornerMask.r; radiusY: cornerMask.r
                                    direction: PathArc.Clockwise
                                }
                                PathLine { x: cornerMask.r; y: cornerMask.height }
                                PathArc {
                                    x: 0; y: cornerMask.height - cornerMask.r
                                    radiusX: cornerMask.r; radiusY: cornerMask.r
                                    direction: PathArc.Clockwise
                                }
                                PathLine { x: 0; y: cornerMask.r }
                                PathArc {
                                    x: cornerMask.r; y: 0
                                    radiusX: cornerMask.r; radiusY: cornerMask.r
                                    direction: PathArc.Clockwise
                                }
                            }
                        }

                        ColumnLayout {
                            anchors.fill: parent
                            spacing: 0

                            Loader {
                                id: runningGameBarLoader
                                Layout.fillWidth: true
                                Layout.fillHeight: false
                                // ColumnLayout otherwise stretches the Loader and leaves a huge
                                // empty gap under the running-game chip.
                                readonly property real barHeight: active && item ? item.implicitHeight : 0
                                Layout.preferredHeight: barHeight
                                Layout.maximumHeight: barHeight
                                Layout.leftMargin: MD.Token.spacing.medium
                                Layout.rightMargin: MD.Token.spacing.medium
                                Layout.topMargin: active ? MD.Token.spacing.medium : 0
                                Layout.bottomMargin: active ? MD.Token.spacing.small : 0
                                // Library home hero already shows "Playing now" + Stop.
                                active: Core.gameRunning
                                        && (Core.gameUntracked || !(root.pageIndex === 0 && !root.detailsOpen))
                                visible: active
                                sourceComponent: RunningGameBar {
                                    gameId: Core.runningGameId
                                    title: Core.runningGameTitle
                                    coverUrl: Core.runningGameCoverUrl
                                }
                            }

                            PageNavigator {
                                id: pageStack
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                clip: true
                                initialItem: mainPagesComponent
                            }
                        }
                    }
                }
            }
        }
    }

    WindowResizeEdges {
        anchors.fill: parent
        visible: root.customTitleBar
        window: root
        z: 1000
    }

    // Heavy, rarely used sheets are created on first use. Each Loader exposes the same open*()
    // functions as the sheet it wraps, so call sites stay unchanged.
    // v2: settings are a page of the shell (index 6). Same open*() API as the old sheet.
    QtObject {
        id: settingsSheet
        function openSettings() { root.openSettingsSection("", false) }
        function openPlugins() { root.openSettingsSection("plugins", false) }
        function openSources(createSource) { root.openSettingsSection("sources", !!createSource) }
        function openFriends() { root.openSettingsSection("friends", false) }
        function openLaunch() {
            if (Qt.platform.os === "linux")
                root.openSettingsSection("launch", false)
        }
    }

    Loader {
        id: onboardingSheet
        anchors.fill: parent
        active: false
        sourceComponent: Component {
            OnboardingSheet {
                anchors.fill: parent
                onFinished: {
                    if (Core.hasPendingCrashReport())
                        Qt.callLater(function () { crashReportDialog.open() })
                }
            }
        }
        function openWizard() { active = true; item.openWizard() }
    }

    Loader {
        id: installLocationSheet
        anchors.fill: parent
        active: false
        sourceComponent: Component {
            InstallLocationSheet {
                anchors.fill: parent
                installEntry: function (entryId, libraryId, addonIds, sourceId) {
                    root.beginCatalogInstall(entryId, libraryId, addonIds, sourceId)
                }
                onBackToAddons: function (entryId, title, selectedAddonIds) {
                    installAddonSheet.openForEntry(entryId, title)
                }
            }
        }
        function openForEntry(entryId, title, selectedAddonIds, fromPicker, sourceId) {
            active = true
            item.openForEntry(entryId, title, selectedAddonIds, fromPicker, sourceId)
        }
    }

    InstallSourceSheet {
        id: installSourceSheet
        anchors.fill: parent
        onSourceChosen: function (entryId, offerEntryId, sourceId, title) {
            const page = pageStack.currentItem
            if (page && typeof page.afterSourceSelected === "function") {
                page.afterSourceSelected(offerEntryId, sourceId)
                return
            }
            // Fallback when details page is not current (should be rare).
            if (Core.needsInstallLocationChoice())
                installLocationSheet.openForEntry(offerEntryId || entryId, title, [], false,
                                                  sourceId || "")
            else
                Core.installCatalogEntryFromSource(entryId, sourceId, "", [])
        }
    }

    Loader {
        id: installAddonSheet
        anchors.fill: parent
        active: false
        sourceComponent: Component {
            InstallAddonSelectionSheet {
                anchors.fill: parent
                onConfirmed: function (entryId, title, selectedAddonIds) {
                    const page = pageStack.currentItem
                    if (page && typeof page.afterAddonsSelected === "function")
                        page.afterAddonsSelected(selectedAddonIds)
                    else if (Core.needsInstallLocationChoice()) {
                        const catalogAddons = Core.catalog.addonsFor(entryId)
                        const fromPicker = (selectedAddonIds && selectedAddonIds.length > 0)
                                           || (catalogAddons && catalogAddons.length > 0)
                        const details = Core.entryDetails(entryId)
                        installLocationSheet.openForEntry(entryId, title, selectedAddonIds, fromPicker,
                                                          details.sourceId || "")
                    } else
                        root.beginCatalogInstall(entryId, "", selectedAddonIds)
                }
            }
        }
        function openForEntry(entryId, title) {
            active = true
            item.openForEntry(entryId, title)
        }
    }

    SteamidraTrustSheet {
        id: steamidraTrustSheet
        anchors.fill: parent
    }

    ProtonRequiredDialog {
        id: protonRequiredDialog
        onOpenLaunchSettings: settingsSheet.openLaunch()
    }

    SelectLaunchOptionDialog {
        id: selectLaunchOptionDialog
    }

    CrashReportDialog {
        id: crashReportDialog
    }

    AppUpdateSheet {
        id: appUpdateSheet
        anchors.fill: parent
        z: 1900
    }

    AppUpdateProgressOverlay {
        anchors.fill: parent
    }

    PluginInstallOverlay {
        anchors.fill: parent
    }

    AppSnackbar {
        id: snackbar
        anchors.fill: parent
        anchors.leftMargin: navRail.width
        z: 3200
    }

    // Global incoming suggestions: card overlay, works regardless of which tab/page is open.
    // Driven purely from FriendsModel roles (suggestedGameId/title/suggestedAt), so it doesn't
    // depend on C++ Q_PROPERTY changes being reflected in the running binary.
    property string suggestionOverlayFriend: ""
    property string suggestionOverlayGameId: ""
    property string suggestionOverlayGameTitle: ""
    property string suggestionOverlayCoverUrl: ""
    property string suggestionOverlaySuggestedAt: ""
    property string suggestionOverlayConsumedAt: ""
    property string suggestionOverlayConsumedKey: ""
    property bool suggestionOverlayPrimed: false

    function suggestionOverlayKey(friendName, gameId, gameTitle, suggestedAt) {
        return [friendName || "", gameId || "", gameTitle || "", suggestedAt || ""].join("|")
    }

    function clearSuggestionOverlay() {
        suggestionOverlayFriend = ""
        suggestionOverlayGameId = ""
        suggestionOverlayGameTitle = ""
        suggestionOverlayCoverUrl = ""
        suggestionOverlaySuggestedAt = ""
    }

    function consumeCurrentSuggestion() {
        suggestionOverlayConsumedAt = suggestionOverlaySuggestedAt
        suggestionOverlayConsumedKey = suggestionOverlayKey(suggestionOverlayFriend,
                                                            suggestionOverlayGameId,
                                                            suggestionOverlayGameTitle,
                                                            suggestionOverlaySuggestedAt)
        clearSuggestionOverlay()
    }

    function updateSuggestionOverlay() {
        const model = Core.social && Core.social.friends
        const count = model ? model.count : 0
        if (!count || count <= 0) {
            clearSuggestionOverlay()
            return
        }

        let chosen = null
        for (let i = 0; i < count; ++i) {
            const row = model.get ? model.get(i)
                                   : (model.friendInfo ? model.friendInfo(i) : null)
            if (!row)
                continue
            const gid = (row.suggestedGameId || "").toString()
            if (gid.length) {
                chosen = row
                break
            }
        }
        if (!chosen) {
            clearSuggestionOverlay()
            return
        }

        const nextSuggestedAt = (chosen.suggestedAt || "").toString()
        const nextKey = suggestionOverlayKey((chosen.friendId || chosen.publicKey || chosen.nickname || "").toString(),
                                             (chosen.suggestedGameId || "").toString(),
                                             (chosen.suggestedGameTitle || "").toString(),
                                             nextSuggestedAt)

        if (!suggestionOverlayPrimed) {
            suggestionOverlayPrimed = true
            // Stale suggestions from a previous session stay silent. Fresh ones
            // (e.g. friend suggested while you were offline) still show once.
            if (nextSuggestedAt.length) {
                const ageMs = Date.now() - Date.parse(nextSuggestedAt)
                if (Number.isNaN(ageMs) || ageMs > 15 * 60 * 1000) {
                    suggestionOverlayConsumedAt = nextSuggestedAt
                    suggestionOverlayConsumedKey = nextKey
                    clearSuggestionOverlay()
                    return
                }
            }
        }

        if ((nextSuggestedAt.length && nextSuggestedAt === suggestionOverlayConsumedAt)
            || (nextKey.length && nextKey === suggestionOverlayConsumedKey)) {
            // User dismissed this exact suggestion already.
            return
        }

        suggestionOverlayFriend = (chosen.nickname || "").toString()
        suggestionOverlayGameId = (chosen.suggestedGameId || "").toString()
        suggestionOverlayGameTitle = (chosen.suggestedGameTitle || chosen.suggestedGameId || "").toString()
        suggestionOverlayCoverUrl = (chosen.suggestedCoverUrl || chosen.currentGameCoverUrl || "").toString()
        suggestionOverlaySuggestedAt = nextSuggestedAt

        if ((suggestionOverlayGameId || "").length)
            suggestionDismissTimer.restart()
    }

    Connections {
        target: Core.social
        function onFriendsChanged() { updateSuggestionOverlay() }
    }

    Connections {
        target: Core.social && Core.social.friends
        function onCountChanged() { updateSuggestionOverlay() }
    }

    Timer {
        id: suggestionDismissTimer
        interval: 9000
        repeat: false
        onTriggered: {
            consumeCurrentSuggestion()
        }
    }

    SuggestionOverlayCard {
        id: suggestionOverlay
        z: 3300
        anchors.right: parent.right
        anchors.rightMargin: 20
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 20
        friendName: suggestionOverlayFriend
        gameId: suggestionOverlayGameId
        gameTitle: suggestionOverlayGameTitle
        fallbackCoverUrl: suggestionOverlayCoverUrl
        onOpenRequested: function (gameId) {
            suggestionDismissTimer.stop()
            consumeCurrentSuggestion()
            root.openGameDetails(gameId, true)
        }
        onDismissed: {
            suggestionDismissTimer.stop()
            consumeCurrentSuggestion()
        }
    }

}
