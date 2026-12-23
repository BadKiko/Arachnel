#pragma once

#include <QString>
#include <QStringList>
#include <functional>

namespace arachnel::core {

struct ExtractorCommand {
    QString program; // empty when no tool is installed
    QStringList arguments;
};

// zipfile drops the Unix mode, and plugins ship helper binaries that need the executable bit.
inline QString pythonExtractScript()
{
    return QStringLiteral(
        "import os, sys, zipfile\n"
        "with zipfile.ZipFile(sys.argv[1]) as archive:\n"
        "    for info in archive.infolist():\n"
        "        path = archive.extract(info, sys.argv[2])\n"
        "        bits = (info.external_attr >> 16) & 0o111\n"
        "        if bits and not info.is_dir():\n"
        "            os.chmod(path, os.stat(path).st_mode | bits)\n");
}

/** First installed extractor; `find` returns the full path of a program, or an empty string. */
inline ExtractorCommand unixExtractorCommand(
    const QString& archivePath, const QString& destDir,
    const std::function<QString(const QString&)>& find)
{
    QString program = find(QStringLiteral("unzip"));
    if (!program.isEmpty())
        return {program, {QStringLiteral("-q"), archivePath, QStringLiteral("-d"), destDir}};

    program = find(QStringLiteral("bsdtar"));
    if (!program.isEmpty())
        return {program, {QStringLiteral("-xf"), archivePath, QStringLiteral("-C"), destDir}};

    program = find(QStringLiteral("python3"));
    if (!program.isEmpty()) {
        return {program, {QStringLiteral("-I"), QStringLiteral("-c"), pythonExtractScript(),
                          archivePath, destDir}};
    }

    program = find(QStringLiteral("7z"));
    if (!program.isEmpty()) {
        return {program, {QStringLiteral("x"), QStringLiteral("-y"),
                          QStringLiteral("-o") + destDir, archivePath}};
    }
    return {};
}

} // namespace arachnel::core
