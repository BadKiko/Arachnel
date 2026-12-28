import QtQuick
import QtQuick.Window
import QtTest
import Arachnel.Core 1.0

TestCase {
    name: "TrackingControls"
    when: windowShown
    visible: true
    width: 900; height: 600
    RunningGameBar { id: bar; width: 850; title: "Synthetic game" }

    function init() {
        bar.width = 850
        Core.gameRunning = true
        Core.gameUntracked = false
        Core.canRetryGameTracking = false
        Core.untrackedGameToken = "one"
        Core.attemptedToken = ""
        Core.retries = 0
        Core.stops = 0
    }
    function test_normal() {
        verify(findChild(bar, "stopButton").visible)
        verify(!findChild(bar, "retryButton").visible)
        verify(!findChild(bar, "dismissButton").visible)
        mouseClick(findChild(bar, "stopButton"))
        compare(Core.stops, 1)
    }
    function test_temporary_uncertainty() {
        Core.gameUntracked = true
        Core.canRetryGameTracking = true
        tryVerify(function() { return findChild(bar, "retryButton").visible })
        verify(findChild(bar, "stopButton").visible)
        mouseClick(findChild(bar, "retryButton"))
        compare(Core.retries, 1)
    }
    function test_identity_unavailable_cancel_stale_and_confirm_data() {
        return [{ tag: "no_process_identity" }, { tag: "adopted_status_unavailable" }]
    }
    function test_identity_unavailable_cancel_stale_and_confirm(data) {
        Core.gameUntracked = true
        Core.canRetryGameTracking = false
        tryVerify(function() { return findChild(bar, "dismissButton").visible })
        verify(!findChild(bar, "retryButton").visible)
        verify(!findChild(bar, "stopButton").visible)
        mouseClick(findChild(bar, "dismissButton"))
        const dialog = findChild(bar, "dismissDialog")
        tryVerify(function() { return dialog.visible })
        mouseClick(findChild(dialog, "dismissCancel"))
        verify(Core.gameRunning)
        compare(Core.attemptedToken, "")
        mouseClick(findChild(bar, "dismissButton"))
        tryVerify(function() { return dialog.visible })
        Core.untrackedGameToken = "new-session"
        mouseClick(findChild(dialog, "dismissConfirm"))
        compare(Core.attemptedToken, "one")
        verify(Core.gameRunning)
        mouseClick(findChild(bar, "dismissButton"))
        tryVerify(function() { return dialog.visible })
        mouseClick(findChild(dialog, "dismissConfirm"))
        compare(Core.attemptedToken, "new-session")
        verify(!Core.gameRunning)
    }
    function test_narrow_temporary_uncertainty() {
        bar.width = 320
        Core.gameUntracked = true
        Core.canRetryGameTracking = true
        const retry = findChild(bar, "retryButton")
        const dismiss = findChild(bar, "dismissButton")
        const stop = findChild(bar, "stopButton")
        tryVerify(function() { return retry.visible && dismiss.visible && stop.visible })
        for (const button of [retry, dismiss, stop]) {
            const pos = button.mapToItem(bar, 0, 0)
            verify(pos.x >= 0 && pos.x + button.width <= bar.width)
            verify(pos.y >= 0 && pos.y + button.height <= bar.height)
        }
    }
    function test_narrow_and_keyboard() {
        bar.width = 320
        Core.gameUntracked = true
        Core.canRetryGameTracking = false
        const dismiss = findChild(bar, "dismissButton")
        tryVerify(function() { return dismiss.visible && dismiss.width > 0 })
        const pos = dismiss.mapToItem(bar, 0, 0)
        verify(pos.x >= 0 && pos.x + dismiss.width <= bar.width)
        dismiss.forceActiveFocus()
        verify(dismiss.activeFocus)
        keyClick(Qt.Key_Space)
        const dialog = findChild(bar, "dismissDialog")
        tryVerify(function() { return dialog.visible })
        keyClick(Qt.Key_Escape)
        tryVerify(function() { return !dialog.visible })
        verify(Core.gameRunning)
    }
}
