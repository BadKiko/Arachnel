#include "file_utils.h"
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QtTest>
#if defined(Q_OS_LINUX)
#include <unistd.h>
#endif
using namespace arachnel::core;

static bool put(const QString& path, const QByteArray& data)
{
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) return false;
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(data) == data.size();
}
static QByteArray get(const QString& path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}
static QByteArray marker(const QString& path)
{
    QJsonObject launch; launch.insert(QStringLiteral("path"), path);
    QJsonObject root; root.insert(QStringLiteral("launch"), launch);
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}
class LayoutSafety : public QObject {
    Q_OBJECT
private slots:
    void fileConflict();
    void directoryConflict();
    void normalAndIdempotent();
    void malformedMarker();
    void unsafeAndSymlinks();
    void windowsNoOp();
};
void LayoutSafety::fileConflict()
{
#ifdef Q_OS_WIN
    QSKIP("Backslash is a separator on Windows");
#else
    QTemporaryDir dir; QVERIFY(dir.isValid());
    const QString src = dir.filePath(QStringLiteral("Bin\\game.exe"));
    const QString dst = dir.filePath(QStringLiteral("Bin/game.exe"));
    const QString mark = dir.filePath(QStringLiteral(".arachnel-steamidra"));
    const QByteArray original = marker(QStringLiteral("Bin\\game.exe"));
    QVERIFY(put(src, "source")); QVERIFY(put(dst, "destination")); QVERIFY(put(mark, original));
    const int moved = healWindowsInstallLayout(dir.path());
    QCOMPARE(get(src), QByteArray("source")); QCOMPARE(get(dst), QByteArray("destination"));
    QCOMPARE(moved, 0);
    QCOMPARE(get(mark), original);
#endif
}
void LayoutSafety::directoryConflict()
{
#ifdef Q_OS_WIN
    QSKIP("Backslash is a separator on Windows");
#else
    QTemporaryDir dir; QVERIFY(dir.isValid());
    const QString src = dir.filePath(QStringLiteral("Data\\managed"));
    const QString dst = dir.filePath(QStringLiteral("Data/managed"));
    QVERIFY(put(src + QStringLiteral("/.hidden"), "hidden"));
    QVERIFY(put(src + QStringLiteral("/nested/valuable.so"), "valuable"));
    QVERIFY(put(src + QStringLiteral("/nested\\other.so"), "nested-broken"));
    QVERIFY(put(dst + QStringLiteral("/keep.dll"), "destination"));
    const int moved = healWindowsInstallLayout(dir.path());
    QCOMPARE(get(src + QStringLiteral("/.hidden")), QByteArray("hidden"));
    QCOMPARE(get(src + QStringLiteral("/nested/valuable.so")), QByteArray("valuable"));
    QCOMPARE(get(src + QStringLiteral("/nested\\other.so")), QByteArray("nested-broken"));
    QCOMPARE(get(dst + QStringLiteral("/keep.dll")), QByteArray("destination"));
    QCOMPARE(moved, 0);
#endif
}
void LayoutSafety::normalAndIdempotent()
{
#ifdef Q_OS_WIN
    QSKIP("Backslash is a separator on Windows");
#else
    QTemporaryDir dir; QVERIFY(dir.isValid());
    const QString src = dir.filePath(QStringLiteral("Bin\\game.exe"));
    const QString dst = dir.filePath(QStringLiteral("Bin/game.exe"));
    const QString mark = dir.filePath(QStringLiteral(".arachnel-steamidra"));
    QVERIFY(put(src, "game")); QVERIFY(put(mark, marker(QStringLiteral("Bin\\game.exe"))));
    QCOMPARE(healWindowsInstallLayout(dir.path()), 1);
    QVERIFY(!QFileInfo::exists(src)); QCOMPARE(get(dst), QByteArray("game"));
    const QByteArray after = get(mark);
    QCOMPARE(QJsonDocument::fromJson(after).object().value(QStringLiteral("launch")).toObject()
                 .value(QStringLiteral("path")).toString(), QStringLiteral("Bin/game.exe"));
    QCOMPARE(healWindowsInstallLayout(dir.path()), 0); QCOMPARE(get(mark), after);
#endif
}
void LayoutSafety::malformedMarker()
{
    QTemporaryDir dir; QVERIFY(dir.isValid());
    const QString mark = dir.filePath(QStringLiteral(".arachnel-steamidra"));
    const QByteArray invalid = "invalid\\path not json";
    QVERIFY(put(mark, invalid));
    QCOMPARE(healWindowsInstallLayout(dir.path()), 0);
    QCOMPARE(get(mark), invalid);
}
void LayoutSafety::unsafeAndSymlinks()
{
#ifdef Q_OS_WIN
    QSKIP("Linux path normalization only");
#else
    QTemporaryDir dir; QVERIFY(dir.isValid());
    const QString root = dir.filePath(QStringLiteral("game")); QVERIFY(QDir().mkpath(root));
    const QString outside = dir.filePath(QStringLiteral("outside")); QVERIFY(QDir().mkpath(outside));
    QVERIFY(put(outside + QStringLiteral("/sentinel"), "outside"));
    const QString traversal = root + QStringLiteral("/..\\escape");
    QVERIFY(put(traversal, "inside"));
    const QString link = root + QStringLiteral("/link");
    QVERIFY(QFile::link(outside, link));
    const QString src = root + QStringLiteral("/link\\newfile");
    QVERIFY(put(src, "source"));
    QCOMPARE(healWindowsInstallLayout(root), 0);
    QCOMPARE(get(traversal), QByteArray("inside")); QCOMPARE(get(src), QByteArray("source"));
    QCOMPARE(get(outside + QStringLiteral("/sentinel")), QByteArray("outside"));
    QVERIFY(!QFileInfo::exists(outside + QStringLiteral("/newfile")));
    QVERIFY(!QFileInfo::exists(dir.filePath(QStringLiteral("escape"))));
    const QString actual = root + QStringLiteral("/Bin\\game.exe");
    const QString destination = root + QStringLiteral("/Bin/game.exe");
    QVERIFY(put(actual, "another-source"));
    QVERIFY(QDir().mkpath(root + QStringLiteral("/Bin")));
    QVERIFY(QFile::link(outside + QStringLiteral("/sentinel"), destination));
    QCOMPARE(healWindowsInstallLayout(root), 0);
    QCOMPARE(get(actual), QByteArray("another-source"));
    QCOMPARE(get(outside + QStringLiteral("/sentinel")), QByteArray("outside"));
    QVERIFY(QFileInfo(destination).isSymLink());
    const QString fileParent = root + QStringLiteral("/Blocked");
    const QString blockedSource = root + QStringLiteral("/Blocked\\run.exe");
    QVERIFY(put(fileParent, "parent-file"));
    QVERIFY(put(blockedSource, "blocked-source"));
    const QString danglingSource = root + QStringLiteral("/Dangling\\game.exe");
    const QString danglingDestination = root + QStringLiteral("/Dangling/game.exe");
    QVERIFY(put(danglingSource, "dangling-source"));
    QVERIFY(QDir().mkpath(root + QStringLiteral("/Dangling")));
    const QByteArray targetName = QFile::encodeName(outside + QStringLiteral("/missing"));
    const QByteArray linkName = QFile::encodeName(danglingDestination);
    QCOMPARE(::symlink(targetName.constData(), linkName.constData()), 0);
    QVERIFY(QFileInfo(danglingDestination).isSymLink());
    QCOMPARE(healWindowsInstallLayout(root), 0);
    QCOMPARE(get(fileParent), QByteArray("parent-file"));
    QCOMPARE(get(blockedSource), QByteArray("blocked-source"));
    QCOMPARE(get(danglingSource), QByteArray("dangling-source"));
    QVERIFY(QFileInfo(danglingDestination).isSymLink());
#endif
}
void LayoutSafety::windowsNoOp()
{
#ifndef Q_OS_WIN
    QSKIP("Windows no-op only");
#else
    QTemporaryDir dir; QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("keep.txt"));
    const QString mark = dir.filePath(QStringLiteral(".arachnel-steamidra"));
    const QByteArray old = marker(QStringLiteral("Bin\\game.exe"));
    QVERIFY(put(file, "data")); QVERIFY(put(mark, old));
    QCOMPARE(healWindowsInstallLayout(dir.path()), 0);
    QCOMPARE(get(file), QByteArray("data")); QCOMPARE(get(mark), old);
#endif
}
QTEST_GUILESS_MAIN(LayoutSafety)
#include "test_heal_windows_install_layout.moc"
