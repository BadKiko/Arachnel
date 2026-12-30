pragma Singleton
import QtQuick
QtObject {
    property bool reduceMotion: true
    property bool trailerMuted: true
    property int pageMargin: 24
    function setTrailerMuted(value) { trailerMuted = value }
}
