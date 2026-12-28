#pragma once

#include <QByteArray>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QString>
#include <QtEndian>

#if defined(Q_OS_UNIX)
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace arachnel::core {
namespace vc_prefix_probe {

struct Entry {
    QString path;
    bool ambiguous = false;
    bool expectedType = false;

    void consider(const QFileInfo& info, bool directory)
    {
        if (!path.isEmpty()) {
            ambiguous = true;
        } else {
            path = info.absoluteFilePath();
            expectedType = directory ? info.isDir() : info.isFile();
        }
    }
    QString uniquePath() const { return ambiguous || !expectedType ? QString() : path; }
};

inline bool openRegularFile(QFile& file, const QString& path)
{
    if (path.isEmpty() || !QFileInfo(path).isFile())
        return false;
    file.setFileName(path);
#if defined(Q_OS_UNIX)
    // Nonblocking open and fstat prevent a swapped FIFO or device from being read.
    const int fd = ::open(QFile::encodeName(path).constData(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0)
        return false;
    struct stat status {};
    if (::fstat(fd, &status) != 0 || !S_ISREG(status.st_mode)) {
        ::close(fd);
        return false;
    }
    if (!file.open(fd, QIODevice::ReadOnly, QFileDevice::AutoCloseHandle)) {
        ::close(fd);
        return false;
    }
    return true;
#else
    return file.open(QIODevice::ReadOnly);
#endif
}

inline QString windowsDirectory(const QString& prefix)
{
    Entry windows;
    QDirIterator it(QDir(prefix).filePath(QStringLiteral("drive_c")),
                    QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
    while (it.hasNext()) {
        it.next();
        const QFileInfo info = it.fileInfo();
        if (info.fileName().compare(QStringLiteral("windows"), Qt::CaseInsensitive) == 0)
            windows.consider(info, true);
    }
    return windows.uniquePath();
}

struct SystemDirectories {
    Entry x64;
    Entry x86;
};

inline SystemDirectories systemDirectories(const QString& windows)
{
    SystemDirectories result;
    if (windows.isEmpty())
        return result;
    QDirIterator it(windows, QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
    while (it.hasNext()) {
        it.next();
        const QFileInfo info = it.fileInfo();
        if (info.fileName().compare(QStringLiteral("system32"), Qt::CaseInsensitive) == 0)
            result.x64.consider(info, true);
        else if (info.fileName().compare(QStringLiteral("syswow64"), Qt::CaseInsensitive) == 0)
            result.x86.consider(info, true);
    }
    return result;
}

struct CrtFiles {
    Entry runtime;
    Entry cpp;
    Entry runtimeExtended;
    Entry cppExtended;
};

inline CrtFiles crtFiles(const QString& directory)
{
    CrtFiles result;
    if (directory.isEmpty())
        return result;
    QDirIterator it(directory, QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
    while (it.hasNext()) {
        it.next();
        const QFileInfo info = it.fileInfo();
        const QString name = info.fileName();
        if (name.compare(QStringLiteral("vcruntime140.dll"), Qt::CaseInsensitive) == 0)
            result.runtime.consider(info, false);
        else if (name.compare(QStringLiteral("msvcp140.dll"), Qt::CaseInsensitive) == 0)
            result.cpp.consider(info, false);
        else if (name.compare(QStringLiteral("vcruntime140_1.dll"), Qt::CaseInsensitive) == 0)
            result.runtimeExtended.consider(info, false);
        else if (name.compare(QStringLiteral("msvcp140_1.dll"), Qt::CaseInsensitive) == 0)
            result.cppExtended.consider(info, false);
    }
    return result;
}

inline bool realCrtDll(const Entry& entry, quint16 machine)
{
    const QString path = entry.uniquePath();
    QFile file;
    if (!openRegularFile(file, path) || file.size() < 40 * 1024)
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

struct RegistryEvidence {
    bool x64 = false;
    bool x86 = false;
};

inline RegistryEvidence registryEvidence(const QString& prefix)
{
    const QByteArray x64Names[] = {
        QByteArrayLiteral("Microsoft Visual C++ 2015-2022 Redistributable (x64)"),
        QByteArrayLiteral("Visual C++ 2022 X64 Minimum Runtime"),
        QByteArrayLiteral("Visual C++ 2019 X64 Minimum Runtime")};
    const QByteArray x86Names[] = {
        QByteArrayLiteral("Microsoft Visual C++ 2015-2022 Redistributable (x86)"),
        QByteArrayLiteral("Visual C++ 2022 X86 Minimum Runtime"),
        QByteArrayLiteral("Visual C++ 2019 X86 Minimum Runtime")};
    // Every needle is shorter than this overlap, including across chunk boundaries.
    constexpr int overlap = 127;
    RegistryEvidence result;
    for (const QString& name : {QStringLiteral("user.reg"), QStringLiteral("system.reg")}) {
        QFile file;
        if (!openRegularFile(file, QDir(prefix).filePath(name)))
            continue;
        QByteArray tail;
        while (!result.x64 || !result.x86) {
            const QByteArray chunk = file.read(8192);
            if (chunk.isEmpty())
                break;
            const QByteArray text = tail + chunk;
            if (!result.x64) {
                for (const QByteArray& needle : x64Names)
                    result.x64 = result.x64 || text.contains(needle);
            }
            if (!result.x86) {
                for (const QByteArray& needle : x86Names)
                    result.x86 = result.x86 || text.contains(needle);
            }
            tail = text.right(overlap);
        }
        if (result.x64 && result.x86)
            break;
    }
    return result;
}

inline bool allowsHasRunKey(bool modernVc)
{
    return !modernVc;
}

// Enumerate each relevant directory once; never search another architecture
// or an application's private DLLs. The unified installer runs both packages.
inline bool modernVcSatisfied(const QString& prefix)
{
    const SystemDirectories dirs = systemDirectories(windowsDirectory(prefix));
    const QString x64Dir = dirs.x64.uniquePath();
    const QString x86Dir = dirs.x86.uniquePath();
    if (x64Dir.isEmpty() || x86Dir.isEmpty())
        return false;
    const CrtFiles x64 = crtFiles(x64Dir);
    const CrtFiles x86 = crtFiles(x86Dir);
    if (!realCrtDll(x64.runtime, 0x8664) || !realCrtDll(x64.cpp, 0x8664)
        || !realCrtDll(x86.runtime, 0x014c) || !realCrtDll(x86.cpp, 0x014c))
        return false;
    const bool extended64 = realCrtDll(x64.runtimeExtended, 0x8664)
                            || realCrtDll(x64.cppExtended, 0x8664);
    const bool extended86 = realCrtDll(x86.runtimeExtended, 0x014c)
                            || realCrtDll(x86.cppExtended, 0x014c);
    if (extended64 && extended86)
        return true;
    const RegistryEvidence registry = registryEvidence(prefix);
    return (extended64 || registry.x64) && (extended86 || registry.x86);
}

} // namespace vc_prefix_probe
} // namespace arachnel::core
