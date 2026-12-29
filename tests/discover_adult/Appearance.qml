pragma Singleton
import QtQuick
QtObject {
    property bool reduceMotion: true
    property bool trailerMuted: true
    function setTrailerMuted(value) { trailerMuted = value }
}
