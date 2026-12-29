import QtQuick
import QtQuick.Window
import QtQuick.Controls
import QtTest
import Arachnel.Core 1.0

TestCase {
    id: tc
    name: "TrackingControls"
    when: windowShown
    visible: true
    width: 900; height: 600
    RunningGameBar { id: bar; width: 850; title: "Synthetic game" }
    Loader {
        id: transientBar
        active: false
        sourceComponent: RunningGameBar { width: 320; title: "Synthetic game" }
    }

    function windowItem() { return tc.Window.window.contentItem }
    function dialogItem() {
        return findChild(bar, "dismissDialog") || findChild(Overlay.overlay, "dismissDialog")
                || findChild(windowItem(), "dismissDialog")
    }
    function insideWindow(item) {
        const win = windowItem()
        const p = item.mapToItem(win, 0, 0)
        return item.width > 0 && item.height > 0 && p.x >= -0.5 && p.y >= -0.5
                && p.x + item.width <= win.width + 0.5 && p.y + item.height <= win.height + 0.5
    }
    function intersects(a, b) {
        const win = windowItem()
        const pa = a.mapToItem(win, 0, 0)
        const pb = b.mapToItem(win, 0, 0)
        return pa.x < pb.x + b.width && pb.x < pa.x + a.width
                && pa.y < pb.y + b.height && pb.y < pa.y + a.height
    }
    function waitForStable(item) {
        tryVerify(function() { return item && item.width > 0 && item.height > 0 }, 3000)
        let last = ""
        let unchanged = 0
        for (let i = 0; i < 40 && unchanged < 3; ++i) {
            wait(50)
            const p = item.mapToItem(windowItem(), 0, 0)
            const now = [p.x, p.y, item.width, item.height].map(function(v) {
                return Math.round(v * 10)
            }).join(",")
            unchanged = now === last ? unchanged + 1 : 0
            last = now
        }
        verify(unchanged >= 3, "layout did not settle")
    }
    function clickButton(button) {
        waitForStable(button)
        verify(insideWindow(button), "button outside window")
        mouseClick(button, button.width / 2, button.height / 2, Qt.LeftButton)
    }
    function openDismiss() {
        const button = findChild(bar, "dismissButton")
        tryVerify(function() { return button.visible && button.enabled }, 3000)
        clickButton(button)
        const dialog = dialogItem()
        verify(dialog, "dismiss dialog not found in bar or overlay")
        tryCompare(dialog, "opened", true, 3000)
        tryVerify(function() { return dialog.opacity > 0.99 }, 3000)
        waitForStable(dialog.contentItem)
        return dialog
    }
    function waitClosed(dialog) {
        tryVerify(function() { return !dialog.visible }, 3000)
    }
    function verifyDialogGeometry(dialog) {
        const title = findChild(dialog, "dismissTitle")
        const content = findChild(dialog, "dismissContent")
        const message = findChild(dialog, "dismissMessage")
        const cancel = findChild(dialog, "dismissCancel")
        const confirm = findChild(dialog, "dismissConfirm")
        verify(title && content && message && cancel && confirm)
        waitForStable(title)
        waitForStable(content)
        waitForStable(cancel)
        waitForStable(confirm)
        verify(dialog.height > 0 && dialog.contentItem.height > 0, "invalid dialog height")
        compare(dialog.parent, Overlay.overlay)
        verify(dialog.x >= -0.5 && dialog.y >= -0.5
               && dialog.x + dialog.width <= windowItem().width + 0.5
               && dialog.y + dialog.height <= windowItem().height + 0.5,
               "dialog outside window")
        for (const item of [title, content, cancel, confirm])
            verify(insideWindow(item), "dialog item outside window")
        verify(!intersects(title, content), "title overlaps content")
        verify(!intersects(title, cancel) && !intersects(title, confirm), "title overlaps buttons")
        verify(!intersects(content, cancel) && !intersects(content, confirm), "content overlaps buttons")
        verify(!intersects(cancel, confirm), "buttons overlap")
        verify(content.clip, "long message must be clipped to the scroll area")
        if (content.contentHeight <= content.height + 0.5) {
            verify(insideWindow(message), "message outside window")
            verify(!intersects(message, cancel) && !intersects(message, confirm), "message overlaps buttons")
        }
    }
    function init() {
        const dialog = dialogItem()
        if (dialog && dialog.visible) {
            dialog.close()
            waitClosed(dialog)
        }
        tc.Window.window.width = 900
        tc.Window.window.height = 600
        bar.width = 850
        Core.gameRunning = true
        Core.gameUntracked = false
        Core.canRetryGameTracking = false
        Core.untrackedGameToken = "one"
        Core.attemptedToken = ""
        Core.retries = 0
        Core.stops = 0
        waitForStable(bar)
    }
    function cleanup() {
        const dialog = dialogItem()
        if (dialog && dialog.visible) {
            dialog.close()
            waitClosed(dialog)
        }
        transientBar.active = false
    }
    function test_normal() {
        const stop = findChild(bar, "stopButton")
        tryVerify(function() { return stop.visible })
        verify(!findChild(bar, "retryButton").visible)
        verify(!findChild(bar, "dismissButton").visible)
        clickButton(stop)
        tryCompare(Core, "stops", 1)
    }
    function test_temporary_uncertainty() {
        Core.gameUntracked = true
        Core.canRetryGameTracking = true
        const retry = findChild(bar, "retryButton")
        tryVerify(function() { return retry.visible && findChild(bar, "stopButton").visible })
        waitForStable(bar)
        clickButton(retry)
        tryCompare(Core, "retries", 1)
    }
    function test_dialog_geometry_and_mouse_data() {
        return [
            { tag: "identity-320", width: 320, retry: false },
            { tag: "identity-850", width: 850, retry: false },
            { tag: "temporary-320", width: 320, retry: true },
            { tag: "temporary-850", width: 850, retry: true }
        ]
    }
    function test_dialog_geometry_and_mouse(data) {
        tc.Window.window.width = data.width
        bar.width = data.width
        Core.gameUntracked = true
        Core.canRetryGameTracking = data.retry
        waitForStable(bar)
        let dialog = openDismiss()
        verifyDialogGeometry(dialog)
        clickButton(findChild(dialog, "dismissCancel"))
        waitClosed(dialog)
        verify(Core.gameRunning)
        compare(Core.attemptedToken, "")
        dialog = openDismiss()
        verifyDialogGeometry(dialog)
        clickButton(findChild(dialog, "dismissConfirm"))
        tryCompare(Core, "attemptedToken", "one")
        verify(!Core.gameRunning)
        verify(!Core.gameUntracked)
    }
    function test_identity_unavailable_cancel_stale_and_confirm_data() {
        return [{ tag: "no_process_identity" }, { tag: "adopted_status_unavailable" }]
    }
    function test_identity_unavailable_cancel_stale_and_confirm(data) {
        Core.gameUntracked = true
        Core.canRetryGameTracking = false
        waitForStable(bar)
        let dialog = openDismiss()
        clickButton(findChild(dialog, "dismissCancel"))
        waitClosed(dialog)
        verify(Core.gameRunning)
        compare(Core.attemptedToken, "")
        dialog = openDismiss()
        Core.untrackedGameToken = "new-session"
        clickButton(findChild(dialog, "dismissConfirm"))
        tryCompare(Core, "attemptedToken", "one")
        verify(Core.gameRunning)
        waitClosed(dialog)
        dialog = openDismiss()
        clickButton(findChild(dialog, "dismissConfirm"))
        tryCompare(Core, "attemptedToken", "new-session")
        verify(!Core.gameRunning)
    }
    function test_narrow_temporary_uncertainty() {
        bar.width = 320
        Core.gameUntracked = true
        Core.canRetryGameTracking = true
        const retry = findChild(bar, "retryButton")
        const dismiss = findChild(bar, "dismissButton")
        const stop = findChild(bar, "stopButton")
        tryVerify(function() { return retry.visible && dismiss.visible && stop.visible }, 3000)
        waitForStable(bar)
        for (const button of [retry, dismiss, stop]) {
            waitForStable(button)
            const pos = button.mapToItem(bar, 0, 0)
            verify(pos.x >= 0 && pos.x + button.width <= bar.width + 0.5)
            verify(pos.y >= 0 && pos.y + button.height <= bar.height + 0.5)
        }
    }
    function test_narrow_and_keyboard() {
        bar.width = 320
        Core.gameUntracked = true
        Core.canRetryGameTracking = false
        const dismiss = findChild(bar, "dismissButton")
        tryVerify(function() { return dismiss.visible && dismiss.width > 0 }, 3000)
        waitForStable(dismiss)
        dismiss.forceActiveFocus()
        tryVerify(function() { return dismiss.activeFocus }, 3000)
        keyClick(Qt.Key_Space)
        const dialog = dialogItem()
        tryCompare(dialog, "opened", true, 3000)
        keyClick(Qt.Key_Escape)
        waitClosed(dialog)
        verify(Core.gameRunning)
        dismiss.forceActiveFocus()
        keyClick(Qt.Key_Space)
        tryCompare(dialog, "opened", true, 3000)
        const confirm = findChild(dialog, "dismissConfirm")
        waitForStable(confirm)
        confirm.forceActiveFocus()
        tryVerify(function() { return confirm.activeFocus }, 3000)
        keyClick(Qt.Key_Space)
        tryCompare(Core, "attemptedToken", "one")
        verify(!Core.gameRunning)
    }
    function test_long_translation() {
        tc.Window.window.width = 320
        bar.width = 320
        Core.gameUntracked = true
        Core.canRetryGameTracking = false
        waitForStable(bar)
        const dialog = openDismiss()
        const message = findChild(dialog, "dismissMessage")
        const cancel = findChild(dialog, "dismissCancel")
        const confirm = findChild(dialog, "dismissConfirm")
        const oldTitle = dialog.title
        const oldMessage = message.text
        const oldCancel = cancel.text
        const oldConfirm = confirm.text
        dialog.title = "A deliberately longer translated confirmation title for a narrow window"
        message.text = "A deliberately long translated explanation. ".repeat(30)
        cancel.text = "A deliberately longer translated cancel action"
        confirm.text = "A deliberately longer translated confirmation action"
        verifyDialogGeometry(dialog)
        verify(dialog.contentItem.contentHeight > dialog.contentItem.height)
        clickButton(cancel)
        waitClosed(dialog)
        verify(Core.gameRunning)
        compare(Core.attemptedToken, "")
        dialog.title = oldTitle
        message.text = oldMessage
        cancel.text = oldCancel
        confirm.text = oldConfirm
    }
    function test_overlay_closed_with_loader() {
        Core.gameUntracked = true
        Core.canRetryGameTracking = false
        transientBar.active = true
        tryVerify(function() { return transientBar.item !== null }, 3000)
        const owner = transientBar.item
        waitForStable(owner)
        const button = findChild(owner, "dismissButton")
        tryVerify(function() { return button && button.visible }, 3000)
        clickButton(button)
        const dialog = findChild(owner, "dismissDialog")
                       || findChild(Overlay.overlay, "dismissDialog")
        verify(dialog)
        tryCompare(dialog, "opened", true, 3000)
        transientBar.active = false
        tryVerify(function() { return !transientBar.item }, 3000)
        tryVerify(function() { return !dialog || !dialog.visible }, 3000)
        verify(Core.gameRunning)
        compare(Core.attemptedToken, "")
    }
}
