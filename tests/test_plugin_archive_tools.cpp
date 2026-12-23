#include "plugin_archive_tools.h"

#include <QTest>

using namespace arachnel::core;

class TestPluginArchiveTools : public QObject
{
    Q_OBJECT

private slots:
    void picksFirstInstalledTool()
    {
        QStringList installed{QStringLiteral("unzip"), QStringLiteral("bsdtar"),
                              QStringLiteral("python3"), QStringLiteral("7z")};
        const auto find = [&](const QString& name) {
            return installed.contains(name) ? QStringLiteral("/usr/bin/") + name : QString();
        };
        while (!installed.isEmpty()) {
            const auto command =
                unixExtractorCommand(QStringLiteral("a.arach"), QStringLiteral("out"), find);
            QCOMPARE(command.program, QStringLiteral("/usr/bin/") + installed.takeFirst());
        }
        QVERIFY(unixExtractorCommand(QStringLiteral("a.arach"), QStringLiteral("out"), find)
                    .program.isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestPluginArchiveTools)
#include "test_plugin_archive_tools.moc"
