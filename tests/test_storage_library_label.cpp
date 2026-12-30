#include "storage_library.h"

#include <QtTest>

using namespace arachnel::core;

class StorageLibraryLabelTest : public QObject
{
    Q_OBJECT

private slots:
    void keepsBaseWhenUnique()
    {
        const QVector<StorageLibrary> existing;
        QCOMPARE(uniqueStorageLibraryLabel(existing, QStringLiteral("C:/Games/Arachnel"),
                                           QStringLiteral("Windows (C:)")),
                 QStringLiteral("Windows (C:)"));
    }

    void disambiguatesWithFolderAndNumber()
    {
        QVector<StorageLibrary> existing;
        existing.append({QStringLiteral("1"), QStringLiteral("Windows (C:)"),
                         QStringLiteral("C:/Games/Arachnel"), true});

        const QString second = uniqueStorageLibraryLabel(
            existing, QStringLiteral("C:/Other/Arachnel"), QStringLiteral("Windows (C:)"));
        QCOMPARE(second, QStringLiteral("Windows (C:) - Arachnel"));
        existing.append({QStringLiteral("2"), second, QStringLiteral("C:/Other/Arachnel"), false});

        const QString third = uniqueStorageLibraryLabel(
            existing, QStringLiteral("C:/Third/Arachnel"), QStringLiteral("Windows (C:)"));
        QCOMPARE(third, QStringLiteral("Windows (C:) - Arachnel (2)"));
    }

    void ignoreIdSkipsSelf()
    {
        const QVector<StorageLibrary> existing = {
            {QStringLiteral("self"), QStringLiteral("Windows (C:)"),
             QStringLiteral("C:/Games/Arachnel"), true},
        };

        QCOMPARE(uniqueStorageLibraryLabel(existing, QStringLiteral("C:/Moved/Arachnel"),
                                           QStringLiteral("Windows (C:)"),
                                           QStringLiteral("self")),
                 QStringLiteral("Windows (C:)"));
    }
};

QTEST_GUILESS_MAIN(StorageLibraryLabelTest)
#include "test_storage_library_label.moc"
