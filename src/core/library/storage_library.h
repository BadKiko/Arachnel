#pragma once

#include <QString>
#include <QVector>

namespace arachnel::core {

struct StorageLibrary {
    QString id;
    QString label;
    QString path;
    bool isDefault = false;
};

QString defaultStorageLibraryPath();
QString autoStorageLibraryLabel(const QString& path);
QString uniqueStorageLibraryLabel(const QVector<StorageLibrary>& existing, const QString& path,
                                  const QString& preferredLabel = {}, const QString& ignoreId = {});
QString normalizedStoragePath(const QString& path);
QString gamesDirForLibrary(const StorageLibrary& library, const QString& gameId = {});
QString downloadsDirForLibrary(const StorageLibrary& library);

} // namespace arachnel::core
