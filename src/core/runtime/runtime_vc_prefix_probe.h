#pragma once

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QString>
#include <QStringList>
#include <QtEndian>

namespace arachnel::core {
namespace vc_prefix_probe {

// Wine prefixes live on case-sensitive filesystems. Refuse ambiguous variants
// rather than searching another architecture or an application's private DLLs.
inline QString uniqueChild(const QString& parent, const QString& name, bool directory)
{
    const QDir dir(parent);
    const auto flags = QDir::NoDotAndDotDot | QDir::Hidden | QDir::System
                       | (directory ? QDir::Dirs : QDir::Files);
    QString found;
    for (const QFileInfo& entry : dir.entryInfoList(flags)) {
        if (entry.fileName().compare(name, Qt::CaseInsensitive) != 0)
            continue;
        if (!found.isEmpty())
            return {};
        found = entry.absoluteFilePath();
    }
    return found;
}

inline bool realCrtDll(const QString& directory, const QString& name, quint16 machine)
{
    const QString path = uniqueChild(directory, name, false);
    QFile file(path);
    if (path.isEmpty() || QFileInfo(path).size() < 40 * 1024 || !file.open(QIODevice::ReadOnly))
        return false;
    const QByteArray dos = file.read(64);
    if (dos.size() != 64 || dos.left(2) != QByteArrayLiteral("MZ"))
        return false;
    const quint32 peOffset = qFromLittleEndian<quint32>(
        reinterpret_cast<const uchar*>(dos.constData() + 0x3c));
    if (peOffset < 64 || quint64(peOffset) + 6 > quint64(file.size()) || !file.seek(peOffset))
        return false;
    const QByteArray pe = file.read(6);
    return pe.size() == 6 && pe.left(4) == QByteArray("PE\0\0", 4)
           && qFromLittleEndian<quint16>(reinterpret_cast<const uchar*>(pe.constData() + 4))
                  == machine;
}

inline bool registryHasRuntime(const QString& prefix, bool x64)
{
    const QStringList names = x64
        ? QStringList{QStringLiteral("Microsoft Visual C++ 2015-2022 Redistributable (x64)"),
                      QStringLiteral("Visual C++ 2022 X64 Minimum Runtime"),
                      QStringLiteral("Visual C++ 2019 X64 Minimum Runtime")}
        : QStringList{QStringLiteral("Microsoft Visual C++ 2015-2022 Redistributable (x86)"),
                      QStringLiteral("Visual C++ 2022 X86 Minimum Runtime"),
                      QStringLiteral("Visual C++ 2019 X86 Minimum Runtime")};
    for (const QString& name : {QStringLiteral("user.reg"), QStringLiteral("system.reg")}) {
        QFile file(QDir(prefix).filePath(name));
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString content = QString::fromUtf8(file.readAll());
        for (const QString& needle : names) {
            if (content.contains(needle))
                return true;
        }
    }
    return false;
}

inline bool architectureSatisfied(const QString& prefix, bool x64)
{
    const QString windows = uniqueChild(QDir(prefix).filePath(QStringLiteral("drive_c")),
                                        QStringLiteral("windows"), true);
    if (windows.isEmpty())
        return false;
    const QString system = uniqueChild(windows, x64 ? QStringLiteral("system32")
                                                   : QStringLiteral("syswow64"), true);
    if (system.isEmpty())
        return false;
    const quint16 machine = x64 ? 0x8664 : 0x014c;
    if (!realCrtDll(system, QStringLiteral("vcruntime140.dll"), machine)
        || !realCrtDll(system, QStringLiteral("msvcp140.dll"), machine))
        return false;
    return registryHasRuntime(prefix, x64)
           || realCrtDll(system, QStringLiteral("vcruntime140_1.dll"), machine)
           || realCrtDll(system, QStringLiteral("msvcp140_1.dll"), machine);
}

inline bool allowsHasRunKey(bool modernVc)
{
    return !modernVc;
}

// The current modern VC install path always runs both x64 and x86 packages.
inline bool modernVcSatisfied(const QString& prefix)
{
    return architectureSatisfied(prefix, true) && architectureSatisfied(prefix, false);
}

} // namespace vc_prefix_probe
} // namespace arachnel::core
