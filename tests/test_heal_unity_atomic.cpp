#include "file_utils.h"
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QtTest>
using namespace arachnel::core;
static bool put(const QString& path, const QByteArray& data) {
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) return false;
    QFile f(path); return f.open(QIODevice::WriteOnly) && f.write(data) == data.size();
}
static QByteArray get(const QString& path) {
    QFile f(path); return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}
class UnitySafety : public QObject {
    Q_OBJECT
private slots:
    void repairPreservesData();
    void invalidAndClean();
    void symlinkIsNotModified();
};
void UnitySafety::repairPreservesData()
{
    QTemporaryDir dir; QVERIFY(dir.isValid());
    const QString m = dir.filePath(QStringLiteral("Example_Data/Managed"));
    const QString json = m + QStringLiteral("/ScriptingAssemblies.json");
    const QString dll = m + QStringLiteral("/Facepunch.Steamworks.Win64.dll");
    const QString so = m + QStringLiteral("/nested/.keep.so");
    QVERIFY(put(json, R"({"names":["Facepunch.Steamworks.Posix.dll","Game.dll"],"types":[16,16],"extra":"keep"}trailing)"));
    QVERIFY(put(dll, "win-data")); QVERIFY(put(so, "linux-data"));
    QCOMPARE(healUnityScriptingAssemblies(dir.path()), 1);
    const QJsonObject root = QJsonDocument::fromJson(get(json)).object();
    QCOMPARE(root.value(QStringLiteral("extra")).toString(), QStringLiteral("keep"));
    QCOMPARE(root.value(QStringLiteral("names")).toArray().at(0).toString(),
             QStringLiteral("Facepunch.Steamworks.Win64.dll"));
    QCOMPARE(get(dll), QByteArray("win-data")); QCOMPARE(get(so), QByteArray("linux-data"));
    QCOMPARE(healUnityScriptingAssemblies(dir.path()), 0);
}
void UnitySafety::invalidAndClean()
{
    QTemporaryDir dir; QVERIFY(dir.isValid());
    const QString invalid = dir.filePath(QStringLiteral("bad/ScriptingAssemblies.json"));
    const QString clean = dir.filePath(QStringLiteral("clean/ScriptingAssemblies.json"));
    const QByteArray good = R"({"names":["Game.dll"],"types":[16]})";
    QVERIFY(put(invalid, "not-json")); QVERIFY(put(clean, good));
    QCOMPARE(healUnityScriptingAssemblies(dir.path()), 0);
    QCOMPARE(get(invalid), QByteArray("not-json")); QCOMPARE(get(clean), good);
}
void UnitySafety::symlinkIsNotModified()
{
#ifdef Q_OS_WIN
    QSKIP("Synthetic POSIX symlink case");
#else
    QTemporaryDir dir; QVERIFY(dir.isValid());
    const QString root = dir.filePath(QStringLiteral("game"));
    const QString managed = root + QStringLiteral("/Example_Data/Managed");
    const QString outside = dir.filePath(QStringLiteral("outside.json"));
    const QString link = managed + QStringLiteral("/ScriptingAssemblies.json");
    const QByteArray old = R"({"names":["Facepunch.Steamworks.Posix.dll"],"types":[16]})";
    QVERIFY(put(outside, old));
    QVERIFY(put(managed + QStringLiteral("/Facepunch.Steamworks.Win64.dll"), "dll"));
    QVERIFY(QFile::link(outside, link)); QVERIFY(QFileInfo(link).isSymLink());
    QCOMPARE(healUnityScriptingAssemblies(root), 0);
    QCOMPARE(get(outside), old); QVERIFY(QFileInfo(link).isSymLink());
#endif
}
QTEST_GUILESS_MAIN(UnitySafety)
#include "test_heal_unity_atomic.moc"
