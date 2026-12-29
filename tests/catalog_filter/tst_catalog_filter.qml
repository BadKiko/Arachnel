import QtQuick
import QtQuick.Window
import QtQuick.Controls
import QtTest
import Arachnel.Core 1.0
import "components" as C

TestCase {
    id: testCase
    name: "CatalogFilterAccessibility"
    visible: true
    width: 1450
    height: 900
    when: windowShown

    Button {
        id: behind
        text: "background"
        activeFocusOnTab: true
    }
    C.CatalogFilterSheet {
        id: sheet
        parent: testCase.Window.window ? testCase.Window.window.contentItem : null
        animationDuration: 0
    }

    function initTestCase() {
        verify(testCase.Window.window !== null)
        compare(sheet.parent, testCase.Window.window.contentItem)
        console.log("Screen DPR:", testCase.Screen.devicePixelRatio)
    }

    function cases() {
        return [
            {
                tag: "fresh-window",
                w: 1450,
                h: 900,
                genres: [],
                filter: 0
            },
            {
                tag: "proton",
                w: 1450,
                h: 900,
                genres: ["Simulation", "Indie", "Casual"],
                filter: 0
            },
            {
                tag: "fresh-max",
                w: 1853,
                h: 1012,
                genres: [],
                filter: 0
            },
            {
                tag: "small",
                w: 640,
                h: 480,
                genres: [],
                filter: 0
            },
            {
                tag: "physical-640-at-125",
                w: 512,
                h: 384,
                genres: [],
                filter: 0
            },
            {
                tag: "narrow",
                w: 360,
                h: 480,
                genres: [],
                filter: 0
            },
            {
                tag: "many-genres",
                w: 400,
                h: 650,
                genres: ["Action", "Adventure", "RPG", "Strategy", "Simulation", "Shooter", "Horror", "Indie", "Casual", "Sports", "Racing", "Puzzle", "Platformer", "Fighting", "Survival", "Open World", "Roguelike", "Visual Novel", "Card", "VR"],
                filter: 1
            }
        ];
    }
    function test_keyboard_data() {
        return cases();
    }
    function test_wheel_data() {
        return cases();
    }
    function test_drag_data() {
        return cases();
    }
    function test_tabCycle_data() {
        return cases();
    }

    function start(data) {
        const win = testCase.Window.window;
        win.width = data.w;
        win.height = data.h;
        Core.availableCatalogGenres = data.genres;
        Core.catalogSizeFilter = data.filter;
        Core.settings.showAdultContent = false;
        compare(Core.sources.enabledCount, 1);
        sheet.openSheet();
        tryCompare(sheet, "opened", true);
        wait(50);
        const scroll = findChild(sheet, "catalogFilterScroll");
        const adult = findChild(sheet, "catalogAdultSwitch");
        const apply = findChild(sheet, "catalogFilterApply");
        verify(scroll && adult && apply);
        scroll.contentY = 0;
        verify(apply.mapToItem(win.contentItem, 0, apply.height).y <= win.height + 1);
        return {
            win: win,
            scroll: scroll,
            adult: adult,
            apply: apply
        };
    }
    function inViewport(scroll, item) {
        const pos = item.mapToItem(scroll, 0, 0);
        return pos.y >= -1 && pos.y + item.height <= scroll.height + 1;
    }
    function test_keyboard(data) {
        const c = start(data);
        let reached = false;
        for (let i = 0; i < 30; ++i) {
            keyClick(Qt.Key_Tab);
            verify(!behind.activeFocus, "focus escaped modal");
            if (c.adult.activeFocus) {
                reached = true;
                break;
            }
        }
        verify(reached, "Tab did not reach adult switch");
        verify(inViewport(c.scroll, c.adult), "focused switch is clipped");
        keyClick(Qt.Key_Space);
        compare(sheet.draftShowAdult, true);
        let applyReached = false;
        for (let i = 0; i < 30; ++i) {
            keyClick(Qt.Key_Tab);
            verify(!behind.activeFocus, "focus escaped modal before Apply");
            if (c.apply.activeFocus) {
                applyReached = true;
                break;
            }
        }
        verify(applyReached, "Tab did not reach Apply");
        keyClick(Qt.Key_Space);
        compare(Core.settings.showAdultContent, true);
        tryCompare(sheet, "opened", false);
    }
    function test_adultExplanationFocus_data() {
        return [
            { tag: "tab", key: Qt.Key_Tab, modifiers: Qt.NoModifier },
            { tag: "backtab", key: Qt.Key_Backtab, modifiers: Qt.ShiftModifier }
        ];
    }
    function test_adultExplanationFocus(data) {
        const c = start({ w: 930, h: 648, genres: [], filter: 0 });
        const row = findChild(sheet, "catalogAdultRow");
        verify(row);
        verify(row.height <= c.scroll.height, "adult row does not fit in viewport");
        let reached = false;
        for (let i = 0; i < 30; ++i) {
            keyClick(data.key, data.modifiers);
            verify(!behind.activeFocus, "focus escaped modal");
            if (c.adult.activeFocus) {
                reached = true;
                break;
            }
        }
        verify(reached, "keyboard did not reach adult switch");
        tryVerify(function() { return inViewport(c.scroll, row); }, 2000,
                  "adult label and explanation are clipped");
        verify(inViewport(c.scroll, c.adult), "focused switch is clipped");
        sheet.close();
        tryCompare(sheet, "opened", false);
    }
    function test_adultExplanationTallerThanViewport() {
        const c = start({ w: 512, h: 384, genres: [], filter: 0 });
        const row = findChild(sheet, "catalogAdultRow");
        const explanation = findChild(sheet, "catalogAdultExplanation");
        verify(row && explanation);
        const original = explanation.text;
        explanation.text = "A long synthetic explanation for this content setting. ".repeat(20);
        tryVerify(function() { return row.height > c.scroll.height; }, 2000);
        for (let i = 0; i < 30 && !c.adult.activeFocus; ++i)
            keyClick(Qt.Key_Tab);
        verify(c.adult.activeFocus, "keyboard did not reach adult switch");
        tryVerify(function() { return inViewport(c.scroll, c.adult); }, 2000,
                  "focused switch is clipped when its row is taller than the viewport");
        explanation.text = original;
        sheet.close();
        tryCompare(sheet, "opened", false);
    }
    function test_wheel(data) {
        const c = start(data);
        c.scroll.contentY = 0;
        const initialY = c.scroll.contentY;
        for (let i = 0; i < 30 && !inViewport(c.scroll, c.adult); ++i)
            mouseWheel(c.scroll, Math.min(100, c.scroll.width / 2), c.scroll.height / 2, 0, -120);
        wait(50);
        if (c.scroll.contentHeight > c.scroll.height + 1)
            verify(c.scroll.contentY > initialY, "wheel did not scroll");
        verify(inViewport(c.scroll, c.adult), "wheel did not expose switch");
        mouseClick(c.adult, c.adult.width / 2, c.adult.height / 2);
        compare(sheet.draftShowAdult, true);
        mouseClick(c.apply, c.apply.width / 2, c.apply.height / 2);
        compare(Core.settings.showAdultContent, true);
        tryCompare(sheet, "opened", false);
    }
    function cleanup() {
        if (sheet.opened) {
            sheet.close();
            tryCompare(sheet, "opened", false);
        }
    }
    function test_drag(data) {
        const c = start(data);
        c.scroll.contentY = 0;
        for (let i = 0; i < 48 && !inViewport(c.scroll, c.adult); ++i) {
            mouseDrag(c.scroll, c.scroll.width - 80, c.scroll.height * 0.8, 0, -c.scroll.height * 0.6, Qt.LeftButton);
            tryCompare(c.scroll, "moving", false, 3000);
        }
        verify(inViewport(c.scroll, c.adult), "drag did not expose switch");
        mouseClick(c.adult, c.adult.width / 2, c.adult.height / 2);
        compare(sheet.draftShowAdult, true);
        mouseClick(c.apply, c.apply.width / 2, c.apply.height / 2);
        compare(Core.settings.showAdultContent, true);
        tryCompare(sheet, "opened", false);
    }
    function test_tabCycle(data) {
        const c = start(data);
        let seenAdult = false;
        let seenApply = false;
        let seenClear = false;
        for (let i = 0; i < 30; ++i) {
            keyClick(Qt.Key_Tab);
            verify(!behind.activeFocus, "focus escaped modal");
            seenAdult = seenAdult || c.adult.activeFocus;
            seenApply = seenApply || c.apply.activeFocus;
            seenClear = seenClear || (c.win.activeFocusItem && c.win.activeFocusItem.text === "Clear all");
        }
        verify(seenAdult && seenApply, "forward cycle missed a control");
        if (data.filter > 0)
            verify(seenClear, "forward cycle missed Clear all");
        seenAdult = false;
        seenApply = false;
        for (let i = 0; i < 30; ++i) {
            keyClick(Qt.Key_Backtab, Qt.ShiftModifier);
            verify(!behind.activeFocus, "reverse focus escaped modal");
            seenAdult = seenAdult || c.adult.activeFocus;
            seenApply = seenApply || c.apply.activeFocus;
        }
        verify(seenAdult && seenApply, "reverse cycle missed a control");
        sheet.close();
        tryCompare(sheet, "opened", false);
    }
    function test_genreSearch() {
        const c = start({
            w: 400,
            h: 650,
            genres: ["Action", "Adventure", "RPG"],
            filter: 0
        });
        const field = findChild(sheet, "catalogGenreSearch");
        verify(field);
        for (let i = 0; i < 15 && !field.activeFocus; ++i)
            keyClick(Qt.Key_Tab);
        verify(field.activeFocus, "Tab did not reach genre search");
        keyClick(Qt.Key_A);
        keyClick(Qt.Key_C);
        keyClick(Qt.Key_T);
        compare(field.text.toLowerCase(), "act");
        compare(sheet.visibleGenres.length, 1);
        compare(sheet.visibleGenres[0], "Action");
        sheet.close();
        tryCompare(sheet, "opened", false);
    }
}
