pragma Singleton
import QtQuick
QtObject {
    property bool gameUntracked: false
    property bool canRetryGameTracking: false
    property bool gameRunning: true
    property string untrackedGameToken: ""
    property string attemptedToken: ""
    property int retries: 0
    property int stops: 0
    function dismissUntrackedGame(token) {
        attemptedToken = token
        if (gameUntracked && token === untrackedGameToken) {
            gameRunning = false
            gameUntracked = false
        }
    }
    function retryGameTracking() { if (canRetryGameTracking) retries++ }
    function stopRunningGame() { stops++ }
}
