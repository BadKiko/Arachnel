#pragma once

#include <QByteArray>
#include <QIODevice>

namespace arachnel::core {

// QIODevice may accept only part of a chunk; never hash data that was not written.
inline bool writeHttpChunk(QIODevice& device, const QByteArray& chunk)
{
    qint64 written = 0;
    while (written < chunk.size()) {
        const qint64 count = device.write(chunk.constData() + written, chunk.size() - written);
        if (count <= 0)
            return false;
        written += count;
    }
    return true;
}

} // namespace arachnel::core
