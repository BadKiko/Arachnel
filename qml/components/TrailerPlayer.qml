import QtQuick
import QtMultimedia

// Loops a downloaded trailer and gives up on the first playback error.
MediaPlayer {
    id: root

    property string clip: ""
    // Whether a newly set or restarted clip starts playing.
    property bool autoStart: true

    property bool failed: false
    property bool restarting: false
    // True across the reload between two rounds, so the owner keeps showing the video.
    readonly property bool running: playbackState === MediaPlayer.PlayingState || restarting
                                    || mediaStatus === MediaPlayer.EndOfMedia
    // Survives the reload, unlike duration.
    property int clipDuration: 0

    signal gaveUp(string reason)

    // Local HLS starts before zero: FFmpeg rejects the seek there, and Qt's own loop retries it forever.
    readonly property bool hls: clip.endsWith(".m3u8")
    property bool reloading: false
    // Outlives the reload, so a paused clip stays paused.
    property bool held: false
    property bool seeked: false
    property bool errorSeen: false
    property double startedAt: 0

    source: reloading || failed ? "" : clip
    loops: hls ? 1 : MediaPlayer.Infinite

    function start() {
        if (!source.toString().length)
            return
        startedAt = Date.now()
        seeked = false
        if (restarting && held) {
            restarting = false
            pause()
        } else if (autoStart) {
            play()
        }
    }

    function restart() {
        if (restarting || failed)
            return
        restarting = true
        reloading = true
        reloading = false
    }

    function replay() {
        if (mediaStatus !== MediaPlayer.EndOfMedia || !autoStart)
            return
        // A round this short means the clip is broken (unless a seek ended it); reloading it would spin.
        if (!seeked && Date.now() - startedAt < 1000)
            giveUp("Clip ended right after it started")
        else
            restart()
    }

    function resume() {
        held = false
        if (hls && mediaStatus === MediaPlayer.EndOfMedia)
            restart()
        else
            play()
    }

    // pause() on a finished clip rewinds it to 0, which is the rejected seek again.
    function hold() {
        if (!hls || mediaStatus !== MediaPlayer.EndOfMedia)
            pause()
    }

    function seekTo(ms) {
        // Position 0 of a local HLS clip is that rejected seek.
        if (hls && ms < 100)
            restart()
        else {
            seeked = true
            position = ms
        }
    }

    function giveUp(reason) {
        if (failed)
            return
        restarting = false
        failed = true
        gaveUp(reason)
    }

    onClipChanged: {
        errorSeen = false
        restarting = false
        held = false
        clipDuration = 0
        failed = false
    }
    onSourceChanged: start()
    Component.onCompleted: start()

    onPlaybackStateChanged: {
        if (playbackState !== MediaPlayer.StoppedState)
            held = playbackState === MediaPlayer.PausedState
    }
    onDurationChanged: if (root.duration > 0) clipDuration = root.duration

    onMediaStatusChanged: {
        if (mediaStatus === MediaPlayer.BufferedMedia)
            restarting = false
        else if (mediaStatus === MediaPlayer.EndOfMedia)
            Qt.callLater(root.replay)
    }

    onErrorOccurred: (error, errorString) => {
        if (errorSeen)
            return
        errorSeen = true
        // Dropping the source tears the backend down, which is what stops a retry loop.
        Qt.callLater(root.giveUp, errorString)
    }

    // VideoOutput.endOfStreamPolicy exists from Qt 6.9; it hides the black gap of a reload.
    onVideoOutputChanged: keepLastFrame()
    function keepLastFrame() {
        if (videoOutput && "endOfStreamPolicy" in videoOutput)
            videoOutput.endOfStreamPolicy = VideoOutput.KeepLastFrame
    }
}
