#include "trailer_cache_remux_input.h"

#include <QRegularExpression>
#include <QSet>
#include <QStringList>

#include <cmath>
#include <utility>

namespace arachnel::core {
namespace {
constexpr qsizetype kMaxInputBytes = 16 * 1024 * 1024;
constexpr int kMaxSegments = 256;

bool assemble(const QByteArray& playlist, const QHash<QString, QByteArray>& files,
              QByteArray& output, qint64& duration)
{
    if (playlist.size() > 64 * 1024)
        return false;
    const QStringList lines = QString::fromUtf8(playlist).split(QLatin1Char('\n'));
    static const QRegularExpression name(QStringLiteral("^[A-Za-z0-9_][A-Za-z0-9_.-]*$"));
    static const QRegularExpression map(QStringLiteral("^#EXT-X-MAP:URI=\"([A-Za-z0-9_][A-Za-z0-9_.-]*)\"$"));
    static const QRegularExpression extinf(QStringLiteral("^#EXTINF:([0-9]+(?:\\.[0-9]+)?),$"));
    QSet<QString> used;
    bool header = false, init = false, end = false, vod = false, sequence = false;
    bool version = false, targetDuration = false;
    bool waitingSegment = false;
    int segments = 0;
    double seconds = 0;
    for (const QString& raw : lines) {
        const QString line = raw.trimmed();
        if (line.isEmpty())
            continue;
        if (!header) {
            if (line != QStringLiteral("#EXTM3U"))
                return false;
            header = true;
            continue;
        }
        if (end)
            return false;
        const auto initMatch = map.match(line);
        const auto durationMatch = extinf.match(line);
        QString fileName;
        if (initMatch.hasMatch()) {
            if (init || waitingSegment || segments)
                return false;
            init = true;
            fileName = initMatch.captured(1);
        } else if (durationMatch.hasMatch()) {
            if (!init || waitingSegment)
                return false;
            bool ok = false;
            const double value = durationMatch.captured(1).toDouble(&ok);
            if (!ok || !std::isfinite(value) || value <= 0 || value > 30 || seconds + value > 600)
                return false;
            seconds += value;
            waitingSegment = true;
        } else if (name.match(line).hasMatch()) {
            if (!waitingSegment || ++segments > kMaxSegments)
                return false;
            waitingSegment = false;
            fileName = line;
        } else if (line == QStringLiteral("#EXT-X-ENDLIST")) {
            if (waitingSegment || !segments)
                return false;
            end = true;
        } else if (line == QStringLiteral("#EXT-X-PLAYLIST-TYPE:VOD") && !vod && !init) {
            vod = true;
        } else if (line == QStringLiteral("#EXT-X-MEDIA-SEQUENCE:0") && !sequence && !init) {
            sequence = true;
        } else if (line == QStringLiteral("#EXT-X-VERSION:7") && !version && !init) {
            version = true;
        } else if (line.startsWith(QStringLiteral("#EXT-X-TARGETDURATION:")) && !targetDuration && !init) {
            bool ok = false;
            const int target = line.mid(22).toInt(&ok);
            if (!ok || target < 1 || target > 30)
                return false;
            targetDuration = true;
        } else {
            return false;
        }
        if (!fileName.isEmpty()) {
            const auto it = files.constFind(fileName);
            if (used.contains(fileName) || it == files.cend() || it->isEmpty()
                || it->size() > kMaxInputBytes - output.size())
                return false;
            used.insert(fileName);
            output.append(*it);
        }
    }
    duration = qRound64(seconds * 1000000.0);
    return header && init && end && vod && sequence && version && targetDuration && duration > 0;
}
} // namespace

bool assembleTrailerRemuxInput(const TrailerRemuxSnapshot& snapshot, TrailerRemuxInput& result)
{
    TrailerRemuxInput input;
    qint64 audioDuration = 0;
    if (!assemble(snapshot.videoPlaylist, snapshot.files, input.video, input.durationUs))
        return false;
    if (snapshot.audioExpected != !snapshot.audioPlaylist.isEmpty())
        return false;
    if (snapshot.audioExpected
        && (!assemble(snapshot.audioPlaylist, snapshot.files, input.audio, audioDuration)
            || qAbs(audioDuration - input.durationUs) > 100000
            || input.audio.size() > kMaxInputBytes - input.video.size()))
        return false;
    result = std::move(input);
    return true;
}

} // namespace arachnel::core
