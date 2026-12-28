#include "settings_store.h"
#include "proton_manager.h"
#include "proton_wined3d.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>
using namespace arachnel::core;
// The resolver for installed Proton versions is outside this settings test.
QString ProtonManager::resolveProtonId(const QString&, const QString&, const QStringList&) const
{
    return {};
}
class WineD3DOptionTest : public QObject {
    Q_OBJECT
private slots:
    void environment();
    void persistence();
};
void WineD3DOptionTest::environment()
{
    QProcessEnvironment env;
    env.insert(QStringLiteral("PROTON_USE_WINED3D"), QStringLiteral("external"));
    env.insert(QStringLiteral("OTHER"), QStringLiteral("unchanged"));
    applyProtonWineD3D(env, false);
    QCOMPARE(env.value(QStringLiteral("PROTON_USE_WINED3D")), QStringLiteral("external"));
    applyProtonWineD3D(env, true);
    QCOMPARE(env.value(QStringLiteral("PROTON_USE_WINED3D")), QStringLiteral("1"));
    QCOMPARE(env.value(QStringLiteral("OTHER")), QStringLiteral("unchanged"));
    QProcessEnvironment absent;
    applyProtonWineD3D(absent, false);
    QVERIFY(!absent.contains(QStringLiteral("PROTON_USE_WINED3D")));
}
void WineD3DOptionTest::persistence()
{
#ifdef Q_OS_WIN
    QSKIP("AppData isolation is not available in this test on Windows");
#else
    const QString base = qEnvironmentVariable("ARACHNEL_TEST_ROOT");
    QVERIFY(!base.isEmpty());
    const QString data = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QVERIFY2(QDir(data).absolutePath().startsWith(QDir(base).absolutePath() + QLatin1Char('/')), qPrintable(data));
    {
        SettingsStore store;
        QVERIFY(!store.gameProtonWineD3D(QStringLiteral("game-a")));
        store.setGameProtonWineD3D(QStringLiteral("game-a"), true);
        QVERIFY(store.gameProtonWineD3D(QStringLiteral("game-a")));
        QVERIFY(!store.gameProtonWineD3D(QStringLiteral("game-b")));
    }
    {
        SettingsStore store; store.load();
        QVERIFY(store.gameProtonWineD3D(QStringLiteral("game-a")));
        QVERIFY(!store.gameProtonWineD3D(QStringLiteral("game-b")));
        store.setGameProtonWineD3D(QStringLiteral("game-a"), false);
        store.setGameProtonWineD3D(QStringLiteral("game-b"), true);
    }
    {
        SettingsStore store; store.load();
        QVERIFY(!store.gameProtonWineD3D(QStringLiteral("game-a")));
        QVERIFY(store.gameProtonWineD3D(QStringLiteral("game-b")));
    }
    QFile file(QDir(data).filePath(QStringLiteral("settings.json")));
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write(QJsonDocument(QJsonObject()).toJson()); file.close();
    SettingsStore legacy; legacy.load();
    QVERIFY(!legacy.gameProtonWineD3D(QStringLiteral("game-a")));
#endif
}
int main(int argc, char** argv)
{
    QTemporaryDir dir;
    if (!dir.isValid())
        return 1;
    qputenv("XDG_DATA_HOME", QFile::encodeName(dir.path()));
    qputenv("ARACHNEL_TEST_ROOT", QFile::encodeName(dir.path()));
    QCoreApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("ArachnelTest"));
    QCoreApplication::setApplicationName(QStringLiteral("WineD3DOptionTest"));
    WineD3DOptionTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "test_proton_wined3d.moc"
