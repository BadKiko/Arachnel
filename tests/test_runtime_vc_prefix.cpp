#include "runtime_vc_prefix_probe.h"
#include "runtime_manifest_probe.h"
#include "runtime_depot_catalog.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QtEndian>
#include <QtTest>

#if defined(Q_OS_UNIX)
#include <sys/stat.h>
#endif

// Test target links only this file and runtime_manifest_probe.cpp. Avoid the
// production label resolver, which can inspect the host Steam installation.
QString arachnel::core::RuntimeDepotCatalog::labelForDepotId(const QString& depotId)
{
    return depotId;
}

using namespace arachnel::core;

namespace {

bool writeFile(const QString& path, const QByteArray& data)
{
    if (!QDir().mkpath(QFileInfo(path).absolutePath()))
        return false;
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
}

QByteArray fakePe(quint16 machine, int size = 48 * 1024)
{
    QByteArray data(size, '\0');
    if (size < 134)
        return data;
    data[0] = 'M';
    data[1] = 'Z';
    qToLittleEndian<quint32>(128, reinterpret_cast<uchar*>(data.data() + 0x3c));
    data[128] = 'P';
    data[129] = 'E';
    qToLittleEndian<quint16>(machine, reinterpret_cast<uchar*>(data.data() + 132));
    return data;
}

bool writeArch(const QString& root, bool x64, quint16 machine, int size = 48 * 1024)
{
    const QString dir = root + (x64 ? QStringLiteral("/drive_c/windows/system32/")
                                    : QStringLiteral("/drive_c/windows/syswow64/"));
    return writeFile(dir + QStringLiteral("vcruntime140.dll"), fakePe(machine, size))
           && writeFile(dir + QStringLiteral("msvcp140.dll"), fakePe(machine, size));
}

QByteArray registrations()
{
    return "Microsoft Visual C++ 2015-2022 Redistributable (x64)\n"
           "Microsoft Visual C++ 2015-2022 Redistributable (x86)\n";
}

} // namespace

class RuntimeVcPrefixTest : public QObject
{
    Q_OBJECT
private slots:
    void staleKeyAndBothArchitectures();
    void wrongDirectoryOrMachine();
    void prefixesAreIndependent();
    void manifestUsesUnifiedDepot();
    void x86WithoutX64();
    void caseAmbiguousFile();
    void caseAmbiguousDirectory();
    void registryChunkBoundary();
    void specialRegistryFile();
    void specialCrtFile();
};

void RuntimeVcPrefixTest::staleKeyAndBothArchitectures()
{
    QTemporaryDir prefix;
    QVERIFY(prefix.isValid());
    QVERIFY(writeFile(prefix.filePath(QStringLiteral("system.reg")),
                      registrations() + "HasRunKey=1\n"));
    QVERIFY(!vc_prefix_probe::modernVcSatisfied(prefix.path()));
    QVERIFY(writeArch(prefix.path(), true, 0x8664));
    QVERIFY(!vc_prefix_probe::modernVcSatisfied(prefix.path()));
    QVERIFY(writeArch(prefix.path(), false, 0x014c));
    QVERIFY(vc_prefix_probe::modernVcSatisfied(prefix.path()));
    QVERIFY(!vc_prefix_probe::allowsHasRunKey(true));
    QVERIFY(vc_prefix_probe::allowsHasRunKey(false));
}

void RuntimeVcPrefixTest::wrongDirectoryOrMachine()
{
    QTemporaryDir prefix;
    QVERIFY(prefix.isValid());
    QVERIFY(writeFile(prefix.filePath(QStringLiteral("system.reg")), registrations()));
    QVERIFY(writeArch(prefix.path(), false, 0x014c));
    // An x86 copy in System32 must never count as an x64 CRT.
    QVERIFY(writeArch(prefix.path(), true, 0x014c));
    QVERIFY(!vc_prefix_probe::modernVcSatisfied(prefix.path()));
    QVERIFY(writeArch(prefix.path(), true, 0x8664));
    QVERIFY(vc_prefix_probe::modernVcSatisfied(prefix.path()));
    // A small stub in SysWOW64 must not be rescued by matching files elsewhere.
    QVERIFY(writeArch(prefix.path(), false, 0x014c, 1024));
    QVERIFY(!vc_prefix_probe::modernVcSatisfied(prefix.path()));
}

void RuntimeVcPrefixTest::prefixesAreIndependent()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString first = root.filePath(QStringLiteral("one"));
    const QString second = root.filePath(QStringLiteral("two"));
    QVERIFY(writeFile(first + QStringLiteral("/system.reg"), registrations()));
    QVERIFY(writeFile(second + QStringLiteral("/system.reg"), registrations()));
    QVERIFY(writeArch(first, true, 0x8664));
    QVERIFY(writeArch(second, false, 0x014c));
    QVERIFY(!vc_prefix_probe::modernVcSatisfied(first));
    QVERIFY(!vc_prefix_probe::modernVcSatisfied(second));
}

void RuntimeVcPrefixTest::manifestUsesUnifiedDepot()
{
    ManifestRuntimeNeeds needs;
    needs.needsVc2015x86 = true;
    const auto x86 = depotsFromManifestNeeds(needs);
    QCOMPARE(x86.size(), 1);
    QCOMPARE(x86.first().depotId, QStringLiteral("228986"));
    needs.needsVc2015x64 = true;
    const auto both = depotsFromManifestNeeds(needs);
    QCOMPARE(both.size(), 1);
    QCOMPARE(both.first().depotId, QStringLiteral("228986"));
}

void RuntimeVcPrefixTest::x86WithoutX64()
{
    QTemporaryDir prefix;
    QVERIFY(prefix.isValid());
    QVERIFY(writeFile(prefix.filePath(QStringLiteral("system.reg")), registrations()));
    QVERIFY(writeArch(prefix.path(), false, 0x014c));
    QVERIFY(!vc_prefix_probe::modernVcSatisfied(prefix.path()));
}

void RuntimeVcPrefixTest::caseAmbiguousFile()
{
    QTemporaryDir prefix;
    QVERIFY(prefix.isValid());
    QVERIFY(writeFile(prefix.filePath(QStringLiteral("system.reg")), registrations()));
    QVERIFY(writeArch(prefix.path(), true, 0x8664));
    QVERIFY(writeArch(prefix.path(), false, 0x014c));
    const QString other = prefix.filePath(QStringLiteral("drive_c/windows/system32/VCRUNTIME140.DLL"));
    if (QFileInfo::exists(other))
        QSKIP("Case-insensitive filesystem");
    QVERIFY(writeFile(other, fakePe(0x8664)));
    QVERIFY(!vc_prefix_probe::modernVcSatisfied(prefix.path()));
}

void RuntimeVcPrefixTest::caseAmbiguousDirectory()
{
    QTemporaryDir prefix;
    QVERIFY(prefix.isValid());
    QVERIFY(writeFile(prefix.filePath(QStringLiteral("system.reg")), registrations()));
    QVERIFY(writeArch(prefix.path(), true, 0x8664));
    QVERIFY(writeArch(prefix.path(), false, 0x014c));
    const QString other = prefix.filePath(QStringLiteral("drive_c/Windows"));
    if (QFileInfo::exists(other))
        QSKIP("Case-insensitive filesystem");
    QVERIFY(QDir().mkpath(other));
    QVERIFY(!vc_prefix_probe::modernVcSatisfied(prefix.path()));
}

void RuntimeVcPrefixTest::registryChunkBoundary()
{
    QTemporaryDir prefix;
    QVERIFY(prefix.isValid());
    QVERIFY(writeArch(prefix.path(), true, 0x8664));
    QVERIFY(writeArch(prefix.path(), false, 0x014c));
    // The first registration straddles the 8192-byte read boundary.
    QVERIFY(writeFile(prefix.filePath(QStringLiteral("system.reg")),
                      QByteArray(8190, 'x') + registrations()));
    QVERIFY(vc_prefix_probe::modernVcSatisfied(prefix.path()));
}

void RuntimeVcPrefixTest::specialRegistryFile()
{
#if defined(Q_OS_UNIX)
    QTemporaryDir prefix;
    QVERIFY(prefix.isValid());
    QVERIFY(writeArch(prefix.path(), true, 0x8664));
    QVERIFY(writeArch(prefix.path(), false, 0x014c));
    const QByteArray path = QFile::encodeName(prefix.filePath(QStringLiteral("system.reg")));
    QCOMPARE(::mkfifo(path.constData(), 0600), 0);
    QVERIFY(!vc_prefix_probe::modernVcSatisfied(prefix.path()));
#else
    QSKIP("POSIX special file fixture");
#endif
}

void RuntimeVcPrefixTest::specialCrtFile()
{
#if defined(Q_OS_UNIX)
    QTemporaryDir prefix;
    QVERIFY(prefix.isValid());
    QVERIFY(writeFile(prefix.filePath(QStringLiteral("system.reg")), registrations()));
    QVERIFY(writeArch(prefix.path(), true, 0x8664));
    QVERIFY(writeArch(prefix.path(), false, 0x014c));
    const QString file = prefix.filePath(QStringLiteral("drive_c/windows/system32/vcruntime140.dll"));
    QVERIFY(QFile::remove(file));
    const QByteArray path = QFile::encodeName(file);
    QCOMPARE(::mkfifo(path.constData(), 0600), 0);
    QVERIFY(!vc_prefix_probe::modernVcSatisfied(prefix.path()));
#else
    QSKIP("POSIX special file fixture");
#endif
}

QTEST_GUILESS_MAIN(RuntimeVcPrefixTest)
#include "test_runtime_vc_prefix.moc"
