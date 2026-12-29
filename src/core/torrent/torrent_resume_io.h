#pragma once

#include <QByteArray>
#include <QIODevice>
#include <QSaveFile>
#include <QString>

namespace arachnel::core {

template <typename Writer>
bool writeResumeAtomically(const QString& path, const QByteArray& data, Writer writer)
{
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    if (writer(file, data) != data.size())
        return false;
    return file.commit();
}

inline bool writeResumeAtomically(const QString& path, const QByteArray& data)
{
    return writeResumeAtomically(path, data, [](QIODevice& file, const QByteArray& bytes) {
        return file.write(bytes);
    });
}

} // namespace arachnel::core
