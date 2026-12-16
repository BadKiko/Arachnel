import QtQuick
import QtQuick.Layouts
import QtQuick.Controls

import Arachnel.Core 1.0
import Qcm.Material as MD

MD.BottomSheet {
    id: root

    sheetType: MD.Enum.BottomSheetModal

    property int draftSize: 0
    property int draftRecency: 0
    property bool draftHasAddons: false
    // Steam tag ids; a game must carry all of them.
    property var draftTags: []
    property int draftPlayMode: 0
    property var draftHiddenSources: []
    property string genreSearch: ""

    readonly property var playModeOptions: [
        { value: 0, label: qsTr("Any") },
        { value: 1, label: qsTr("Single-player") },
        { value: 2, label: qsTr("Multiplayer") }
    ]

    readonly property var sizeOptions: [
        { value: 0, label: qsTr("Any") },
        { value: 1, label: qsTr("< 1 GB") },
        { value: 2, label: qsTr("1-5 GB") },
        { value: 3, label: qsTr("5-20 GB") },
        { value: 4, label: qsTr("20+ GB") }
    ]

    readonly property var recencyOptions: [
        { value: 0, label: qsTr("Any") },
        { value: 1, label: qsTr("7 days") },
        { value: 2, label: qsTr("30 days") },
        { value: 3, label: qsTr("90 days") },
        { value: 4, label: qsTr("1 year") }
    ]

    readonly property bool draftActive: draftSize > 0 || draftRecency > 0 || draftHasAddons
                                        || draftTags.length > 0 || draftPlayMode > 0
                                        || draftHiddenSources.length > 0

    function labelsOf(options) {
        return options.map(function (o) { return o.label })
    }

    // Main genres as tiles; every other Steam tag is reachable through search.
    readonly property var defaultTags: [
        { id: "quality", icon: MD.Token.icon.workspace_premium }, // Quality pick
        { id: "19", icon: MD.Token.icon.sports_esports },      // Action
        { id: "21", icon: MD.Token.icon.explore },             // Adventure
        { id: "122", icon: MD.Token.icon.swords },             // RPG
        { id: "9", icon: MD.Token.icon.psychology },           // Strategy
        { id: "599", icon: MD.Token.icon.precision_manufacturing }, // Simulation
        { id: "1774", icon: MD.Token.icon.ads_click },         // Shooter
        { id: "1667", icon: MD.Token.icon.dark_mode },         // Horror
        { id: "1664", icon: MD.Token.icon.grid_4x4 },          // Puzzle
        { id: "1625", icon: MD.Token.icon.stairs },            // Platformer
        { id: "699", icon: MD.Token.icon.directions_car },     // Racing
        { id: "701", icon: MD.Token.icon.sports },             // Sports
        { id: "1662", icon: MD.Token.icon.forest },            // Survival
        { id: "1695", icon: MD.Token.icon.landscape },         // Open World
        { id: "1716", icon: MD.Token.icon.replay },            // Roguelike
        { id: "597", icon: MD.Token.icon.mood },               // Casual
        { id: "492", icon: MD.Token.icon.extension }           // Indie
    ]

    readonly property var tagSearchResults: {
        const needle = root.genreSearch.trim().toLowerCase()
        if (!needle.length)
            return []
        const all = Core.availableCatalogGenres
        const out = []
        for (let i = 0; i < all.length && out.length < 60; ++i) {
            const id = String(all[i])
            if (String(Core.catalogGenreLabel(id)).toLowerCase().indexOf(needle) >= 0)
                out.push(id)
        }
        return out
    }

    function toggleTag(tagId) {
        const next = root.draftTags.slice()
        const at = next.indexOf(tagId)
        if (at >= 0)
            next.splice(at, 1)
        else
            next.push(tagId)
        root.draftTags = next
    }

    function toggleSource(sourceId) {
        const next = root.draftHiddenSources.slice()
        const at = next.indexOf(sourceId)
        if (at >= 0)
            next.splice(at, 1)
        else
            next.push(sourceId)
        root.draftHiddenSources = next
    }

    function openSheet() {
        draftSize = Core.catalogSizeFilter
        draftRecency = Core.catalogRecencyFilter
        draftHasAddons = Core.catalogHasAddonsFilter
        draftTags = Core.catalogGenreFilter.length ? Core.catalogGenreFilter.split(",") : []
        draftPlayMode = Core.catalogPlayModeFilter
        draftHiddenSources = Core.hiddenCatalogSourceIds.slice()
        genreSearch = ""
        open()
    }

    function applyAndClose() {
        Core.setHiddenCatalogSourceIds(root.draftHiddenSources)
        Core.applyCatalogPresentation(Core.catalog.sortMode, -1, draftSize, draftRecency,
                                      draftHasAddons, draftTags.join(","), draftPlayMode)
        close()
    }

    function clearDraft() {
        draftSize = 0
        draftRecency = 0
        draftHasAddons = false
        draftTags = []
        draftPlayMode = 0
        draftHiddenSources = []
        genreSearch = ""
    }

    ColumnLayout {
        width: root.sheetWidth
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: MD.Token.spacing.large
            Layout.rightMargin: MD.Token.spacing.medium
            Layout.topMargin: MD.Token.spacing.small
            Layout.bottomMargin: MD.Token.spacing.small

            MD.Label {
                Layout.fillWidth: true
                text: qsTr("Filters")
                typescale: MD.Token.typescale.headline_small
            }

            MD.Button {
                mdState.type: MD.Enum.BtText
                text: qsTr("Clear all")
                enabled: root.draftActive
                onClicked: root.clearDraft()
            }
        }

        Flickable {
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(contentCol.implicitHeight, 560)
            contentWidth: width
            contentHeight: contentCol.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds

            ColumnLayout {
                id: contentCol
                width: parent.width
                spacing: MD.Token.spacing.large

                CatalogFilterSection {
                    title: qsTr("Players")
                    iconName: MD.Token.icon.group
                    modified: root.draftPlayMode > 0

                    ConnectedTextToggle {
                        labels: root.labelsOf(root.playModeOptions)
                        currentIndex: root.draftPlayMode
                        onPicked: function (index) { root.draftPlayMode = index }
                    }
                }

                CatalogFilterSection {
                    title: qsTr("Genres and tags")
                    iconName: MD.Token.icon.category
                    modified: root.draftTags.length > 0

                    Flow {
                        Layout.fillWidth: true
                        visible: root.draftTags.length > 0
                        spacing: MD.Token.spacing.small

                        Repeater {
                            model: root.draftTags

                            CatalogActiveChip {
                                required property string modelData
                                text: { void Core.availableCatalogGenres; return Core.catalogGenreLabel(modelData) }
                                onClicked: root.toggleTag(modelData)
                            }
                        }
                    }

                    AppTextField {
                        Layout.fillWidth: true
                        placeholderText: qsTr("Search all tags")
                        text: root.genreSearch
                        leadingIcon: MD.Token.icon.search
                        onTextEdited: root.genreSearch = text
                    }

                    Flow {
                        Layout.fillWidth: true
                        spacing: MD.Token.spacing.small

                        CatalogGenreTile {
                            visible: root.genreSearch.trim().length === 0
                            genreKey: ""
                            selected: root.draftTags.length === 0
                            iconName: MD.Token.icon.apps
                            onClicked: root.draftTags = []
                        }

                        Repeater {
                            model: root.genreSearch.trim().length ? [] : root.defaultTags

                            CatalogGenreTile {
                                required property var modelData
                                genreKey: modelData.id
                                selected: root.draftTags.indexOf(modelData.id) >= 0
                                iconName: modelData.icon
                                onClicked: root.toggleTag(modelData.id)
                            }
                        }

                        Repeater {
                            model: root.tagSearchResults

                            CatalogGenreTile {
                                required property string modelData
                                genreKey: modelData
                                selected: root.draftTags.indexOf(modelData) >= 0
                                iconName: MD.Token.icon.label
                                onClicked: root.toggleTag(modelData)
                            }
                        }

                        MD.Label {
                            visible: root.genreSearch.trim().length > 0 && root.tagSearchResults.length === 0
                            text: qsTr("No tags match")
                            color: MD.Token.color.on_surface_variant
                        }
                    }
                }

                CatalogFilterSection {
                    title: qsTr("Size")
                    iconName: MD.Token.icon.hard_drive
                    modified: root.draftSize > 0

                    ConnectedTextToggle {
                        labels: root.labelsOf(root.sizeOptions)
                        currentIndex: root.draftSize
                        onPicked: function (index) { root.draftSize = index }
                    }
                }

                CatalogFilterSection {
                    title: qsTr("Added")
                    iconName: MD.Token.icon.schedule
                    modified: root.draftRecency > 0

                    ConnectedTextToggle {
                        labels: root.labelsOf(root.recencyOptions)
                        currentIndex: root.draftRecency
                        onPicked: function (index) { root.draftRecency = index }
                    }
                }

                CatalogFilterSection {
                    visible: Core.sources.enabledCount > 0
                    title: qsTr("Source")
                    iconName: MD.Token.icon.storefront
                    modified: root.draftHiddenSources.length > 0

                    CatalogSourceChips {
                        Layout.fillWidth: true
                        hiddenIds: root.draftHiddenSources
                        onSourceToggled: function (sourceId) {
                            root.toggleSource(sourceId)
                        }
                    }
                }

                CatalogFilterSection {
                    title: qsTr("Add-ons")
                    iconName: MD.Token.icon.extension
                    modified: root.draftHasAddons

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: MD.Token.spacing.small

                        MD.Label {
                            Layout.fillWidth: true
                            text: qsTr("Only games with add-ons")
                            typescale: MD.Token.typescale.body_large
                            color: MD.Token.color.on_surface_variant
                            wrapMode: Text.WordWrap
                        }

                        MD.Switch {
                            checked: root.draftHasAddons
                            onToggled: root.draftHasAddons = checked
                        }
                    }
                }

                Item {
                    Layout.preferredHeight: MD.Token.spacing.small
                }
            }
        }

        MD.Button {
            Layout.fillWidth: true
            Layout.leftMargin: MD.Token.spacing.large
            Layout.rightMargin: MD.Token.spacing.large
            Layout.topMargin: MD.Token.spacing.medium
            Layout.bottomMargin: MD.Token.spacing.medium
            mdState.type: MD.Enum.BtFilled
            text: qsTr("Apply")
            onClicked: root.applyAndClose()
        }
    }
}
