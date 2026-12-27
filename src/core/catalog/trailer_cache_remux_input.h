#pragma once

#include <QByteArray>
#include <QHash>
#include <QString>

namespace arachnel::core {

// Bytes are retained from this download, never loaded by resolving a playlist URI.
struct TrailerRemuxSnapshot {
    QByteArray videoPlaylist;
    QByteArray audioPlaylist;
    QHash<QString, QByteArray> files;
    bool audioExpected = false;
};

struct TrailerRemuxInput {
    QByteArray video;
    QByteArray audio;
    qint64 durationUs = 0;
};

bool assembleTrailerRemuxInput(const TrailerRemuxSnapshot& snapshot, TrailerRemuxInput& result);

} // namespace arachnel::core
