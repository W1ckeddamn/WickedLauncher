#include <QTest>
#include <QFile>
#include <QPair>
#include <QTemporaryDir>

#include <algorithm>

#include "archive/ArchiveWriter.h"
#include "minecraft/mod/ModChecker.h"

// The class is declared before the raw string literals below: moc cannot parse
// raw strings and would lose the class body if they came first.
class ModCheckerTest : public QObject {
    Q_OBJECT

   private slots:
    void fabricManifest();
    void fabricMissingDependency();
    void fabricApiSatisfiesModules();
    void quiltManifest();
    void forgeToml();
    void legacyInfo();
    void duplicateIds();
    void knownConflict();
    void declaredConflict();
    void scanDirectory();
    void unreadableJarIsReported();
    void fabricMinecraftPredicates_data();
    void fabricMinecraftPredicates();
    void mavenMinecraftRanges_data();
    void mavenMinecraftRanges();
    void parsersKeepMinecraftVersions();
    void wrongMinecraftVersionIsReported();
};

namespace {
bool makeJar(const QString& path, const QList<QPair<QString, QByteArray>>& files)
{
    MMCZip::ArchiveWriter writer(path);
    if (!writer.open()) {
        return false;
    }
    for (const auto& [name, data] : files) {
        if (!writer.addFile(name, data)) {
            return false;
        }
    }
    return static_cast<bool>(writer.close());
}

bool hasSummary(const QList<ModChecker::Issue>& issues, const QString& needle)
{
    return std::any_of(issues.begin(), issues.end(), [&needle](const auto& issue) { return issue.summary.contains(needle); });
}

bool hasDetails(const QList<ModChecker::Issue>& issues, const QString& needle)
{
    return std::any_of(issues.begin(), issues.end(), [&needle](const auto& issue) { return issue.details.contains(needle); });
}

int countSeverity(const QList<ModChecker::Issue>& issues, ModChecker::Issue::Severity severity)
{
    return static_cast<int>(
        std::count_if(issues.begin(), issues.end(), [severity](const auto& issue) { return issue.severity == severity; }));
}

const QByteArray s_fabricA = R"({
    "schemaVersion": 1,
    "id": "mod_a",
    "name": "Mod A",
    "version": "1.2.3",
    "depends": { "minecraft": ">=1.20", "mod_b": ">=2.0", "fabric-api-base": "*" },
    "provides": [ "mod_a_api" ],
    "breaks": { "bad_mod": "<1.0" }
})";
}  // namespace

void ModCheckerTest::fabricManifest()
{
    const auto info = ModChecker::parseFabric(s_fabricA, QStringLiteral("a.jar"));
    QVERIFY(info.error.isEmpty());
    QCOMPARE(info.id, QStringLiteral("mod_a"));
    QCOMPARE(info.name, QStringLiteral("Mod A"));
    QCOMPARE(info.version, QStringLiteral("1.2.3"));
    QVERIFY(info.required.contains(QStringLiteral("mod_b")));
    QVERIFY(info.required.contains(QStringLiteral("fabric-api-base")));
    QVERIFY(info.provides.contains(QStringLiteral("mod_a_api")));
    QVERIFY(info.conflicts.contains(QStringLiteral("bad_mod")));
    // Platform entries are filtered later; parsing keeps them so callers can decide.
    QVERIFY(info.required.contains(QStringLiteral("minecraft")));
}

void ModCheckerTest::fabricMissingDependency()
{
    const auto a = ModChecker::parseFabric(s_fabricA, QStringLiteral("a.jar"));
    const QByteArray b = R"({ "schemaVersion": 1, "id": "mod_b", "version": "2.1" })";
    auto issues = ModChecker::analyze({ a, ModChecker::parseFabric(b, QStringLiteral("b.jar")) });
    // fabric-api-base is required but no mod provides it: exactly one grouped warning.
    QVERIFY(hasSummary(issues, QStringLiteral("Fabric API")));
    QVERIFY(!hasSummary(issues, QStringLiteral("mod_b")));

    issues = ModChecker::analyze({ a });
    QVERIFY(hasSummary(issues, QStringLiteral("mod_b")));
}

void ModCheckerTest::fabricApiSatisfiesModules()
{
    const auto a = ModChecker::parseFabric(s_fabricA, QStringLiteral("a.jar"));
    const QByteArray b = R"({ "schemaVersion": 1, "id": "mod_b", "version": "2.1" })";
    const QByteArray api = R"({ "schemaVersion": 1, "id": "fabric-api", "version": "0.97.0" })";
    const auto issues = ModChecker::analyze({ a, ModChecker::parseFabric(b, QStringLiteral("b.jar")),
                                              ModChecker::parseFabric(api, QStringLiteral("fabric-api.jar")) });
    // The modules are nested inside the Fabric API jar and never appear as separate mods.
    QVERIFY(!hasSummary(issues, QStringLiteral("Fabric API")));
}

void ModCheckerTest::quiltManifest()
{
    const QByteArray data = R"({
        "schema_version": 1,
        "quilt_loader": {
            "id": "quilt_mod",
            "version": "0.5",
            "metadata": { "name": "Quilt Mod" },
            "provides": [ { "id": "quilt_api" } ],
            "depends": [ { "id": "minecraft" }, { "id": "qdep" } ],
            "breaks": [ { "id": "old_mod" } ]
        }
    })";
    const auto info = ModChecker::parseQuilt(data, QStringLiteral("q.jar"));
    QCOMPARE(info.id, QStringLiteral("quilt_mod"));
    QCOMPARE(info.name, QStringLiteral("Quilt Mod"));
    QVERIFY(info.required.contains(QStringLiteral("qdep")));
    QVERIFY(info.provides.contains(QStringLiteral("quilt_api")));
    QVERIFY(info.conflicts.contains(QStringLiteral("old_mod")));
}

void ModCheckerTest::forgeToml()
{
    const QByteArray data = R"toml(
modLoader = "javafml"
loaderVersion = "[47,)"
license = "MIT"

[[mods]]
modId = "forge_mod"
version = "3.0"
displayName = "Forge Mod"

[[dependencies.forge_mod]]
modId = "minecraft"
mandatory = true

[[dependencies.forge_mod]]
modId = "other_mod"
mandatory = true

[[dependencies.forge_mod]]
modId = "optional_mod"
mandatory = false
type = "optional"

[[dependencies.forge_mod]]
modId = "enemy_mod"
mandatory = false
type = "incompatible"
)toml";
    const auto info = ModChecker::parseForgeToml(data, QStringLiteral("f.jar"));
    QVERIFY2(info.error.isEmpty(), qPrintable(info.error));
    QCOMPARE(info.id, QStringLiteral("forge_mod"));
    QCOMPARE(info.version, QStringLiteral("3.0"));
    QVERIFY(info.required.contains(QStringLiteral("other_mod")));
    QVERIFY(!info.required.contains(QStringLiteral("optional_mod")));
    // Platform ids are kept by the parser; analyze() filters them out.
    QVERIFY(info.required.contains(QStringLiteral("minecraft")));
    QVERIFY(info.conflicts.contains(QStringLiteral("enemy_mod")));
}

void ModCheckerTest::legacyInfo()
{
    const QByteArray data = R"([{
        "modid": "mod_legacy",
        "name": "Legacy",
        "version": "1.0",
        "requiredMods": [ "mod_dep@1.0", "Forge" ]
    }])";
    const auto info = ModChecker::parseLegacyInfo(data, QStringLiteral("l.jar"));
    QCOMPARE(info.id, QStringLiteral("legacy"));
    QVERIFY(info.required.contains(QStringLiteral("dep")));
    // "Forge" is a platform dependency; analyze() ignores it.
    QVERIFY(info.required.contains(QStringLiteral("forge")));
}

void ModCheckerTest::duplicateIds()
{
    const QByteArray first = R"({ "schemaVersion": 1, "id": "dupe", "version": "1.0" })";
    const QByteArray second = R"({ "schemaVersion": 1, "id": "dupe", "version": "2.0" })";
    const auto issues = ModChecker::analyze(
        { ModChecker::parseFabric(first, QStringLiteral("dupe-1.jar")),
          ModChecker::parseFabric(second, QStringLiteral("dupe-2.jar")) });
    QVERIFY(hasSummary(issues, QStringLiteral("Duplicate mod")));
    QCOMPARE(countSeverity(issues, ModChecker::Issue::Severity::Error), 1);
}

void ModCheckerTest::knownConflict()
{
    const QByteArray optifine = R"({ "schemaVersion": 1, "id": "optifine", "version": "1.0" })";
    const QByteArray sodium = R"({ "schemaVersion": 1, "id": "sodium", "version": "0.5" })";
    const auto issues = ModChecker::analyze(
        { ModChecker::parseFabric(optifine, QStringLiteral("optifine.jar")),
          ModChecker::parseFabric(sodium, QStringLiteral("sodium.jar")) });
    QVERIFY(hasSummary(issues, QStringLiteral("Incompatible mods")));
    QCOMPARE(countSeverity(issues, ModChecker::Issue::Severity::Error), 1);
}

void ModCheckerTest::declaredConflict()
{
    const auto a = ModChecker::parseFabric(s_fabricA, QStringLiteral("a.jar"));
    const QByteArray bad = R"({ "schemaVersion": 1, "id": "bad_mod", "version": "0.5" })";
    const auto issues = ModChecker::analyze({ a, ModChecker::parseFabric(bad, QStringLiteral("bad.jar")) });
    // The summary groups the pair; the reason is in details.
    QVERIFY(hasDetails(issues, QStringLiteral("declares a conflict")));
}

void ModCheckerTest::scanDirectory()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    QVERIFY(makeJar(dir.filePath(QStringLiteral("mod-a.jar")), { { QStringLiteral("fabric.mod.json"), s_fabricA } }));
    QVERIFY(makeJar(dir.filePath(QStringLiteral("mod-c.jar")),
                    { { QStringLiteral("META-INF/mods.toml"),
                        QByteArray("[[mods]]\nmodId=\"mod_c\"\nversion=\"1\"\n") } }));
    // Disabled resources must not take part in the check.
    QVERIFY(makeJar(dir.filePath(QStringLiteral("mod-d.jar.disabled")), { { QStringLiteral("fabric.mod.json"), s_fabricA } }));

    const auto mods = ModChecker::scan(dir.path());
    QCOMPARE(mods.size(), 2);
    QCOMPARE(mods.at(0).id, QStringLiteral("mod_a"));
    QCOMPARE(mods.at(1).id, QStringLiteral("mod_c"));
}

void ModCheckerTest::unreadableJarIsReported()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QFile broken(dir.filePath(QStringLiteral("broken.jar")));
    QVERIFY(broken.open(QIODevice::WriteOnly));
    broken.write("this is not a zip archive");
    broken.close();

    const auto issues = ModChecker::check(dir.path());
    QVERIFY(hasSummary(issues, QStringLiteral("Could not read mod metadata")));
}

void ModCheckerTest::fabricMinecraftPredicates_data()
{
    QTest::addColumn<QString>("predicate");
    QTest::addColumn<QString>("game");
    QTest::addColumn<int>("expected");  // 1 = matches, 0 = does not, -1 = undecidable

    // Real predicates from mods built for 26.3 running on 26.4.
    QTest::newRow("exact other") << QStringLiteral("26.3") << QStringLiteral("26.4") << 0;
    QTest::newRow("exact same") << QStringLiteral("26.4") << QStringLiteral("26.4") << 1;
    QTest::newRow("exact padded") << QStringLiteral("26.4.0") << QStringLiteral("26.4") << 1;
    QTest::newRow("tilde other") << QStringLiteral("~26.3") << QStringLiteral("26.4") << 0;
    QTest::newRow("tilde prerelease") << QStringLiteral("~26.3-") << QStringLiteral("26.4") << 0;
    QTest::newRow("tilde patch") << QStringLiteral("~26.3") << QStringLiteral("26.3.2") << 1;
    QTest::newRow("range excludes") << QStringLiteral(">=26.3.0 <26.4.0-0") << QStringLiteral("26.4") << 0;
    QTest::newRow("range includes") << QStringLiteral(">=26.3 <26.5") << QStringLiteral("26.4") << 1;
    QTest::newRow("old range") << QStringLiteral(">=1.21.10 <1.22") << QStringLiteral("26.4") << 0;
    QTest::newRow("lower bound") << QStringLiteral(">=1.20") << QStringLiteral("26.4") << 1;
    QTest::newRow("caret") << QStringLiteral("^1.21") << QStringLiteral("1.21.4") << 1;
    QTest::newRow("caret next major") << QStringLiteral("^1.21") << QStringLiteral("26.4") << 0;
    QTest::newRow("wildcard match") << QStringLiteral("26.4.x") << QStringLiteral("26.4.1") << 1;
    QTest::newRow("wildcard miss") << QStringLiteral("1.21.x") << QStringLiteral("26.4") << 0;
    QTest::newRow("any") << QStringLiteral("*") << QStringLiteral("26.4") << 1;
    QTest::newRow("or") << QStringLiteral("26.3 || 26.4") << QStringLiteral("26.4") << 1;
    QTest::newRow("newer than rc") << QStringLiteral(">26.4-rc.1") << QStringLiteral("26.4") << 1;
    QTest::newRow("exact rc is undecidable") << QStringLiteral("26.4-rc.1") << QStringLiteral("26.4") << -1;
    QTest::newRow("snapshot game is undecidable") << QStringLiteral("~26.3") << QStringLiteral("26w14a") << -1;
    QTest::newRow("prerelease game is undecidable") << QStringLiteral("~26.3") << QStringLiteral("26.4-rc-1") << -1;
}

void ModCheckerTest::fabricMinecraftPredicates()
{
    QFETCH(QString, predicate);
    QFETCH(QString, game);
    QFETCH(int, expected);
    const auto result = ModChecker::fabricPredicateMatches(predicate, game);
    QCOMPARE(result.has_value() ? (*result ? 1 : 0) : -1, expected);
}

void ModCheckerTest::mavenMinecraftRanges_data()
{
    QTest::addColumn<QString>("range");
    QTest::addColumn<QString>("game");
    QTest::addColumn<int>("expected");

    QTest::newRow("inside") << QStringLiteral("[1.20.1,1.21)") << QStringLiteral("1.20.4") << 1;
    QTest::newRow("upper exclusive") << QStringLiteral("[1.20.1,1.21)") << QStringLiteral("1.21") << 0;
    QTest::newRow("lower inclusive") << QStringLiteral("[1.20.1,1.21)") << QStringLiteral("1.20.1") << 1;
    QTest::newRow("lower exclusive") << QStringLiteral("(1.20.1,1.21)") << QStringLiteral("1.20.1") << 0;
    QTest::newRow("open upper") << QStringLiteral("[1.20,)") << QStringLiteral("26.4") << 1;
    QTest::newRow("exact") << QStringLiteral("[1.20.1]") << QStringLiteral("1.20.1") << 1;
    QTest::newRow("exact miss") << QStringLiteral("[1.20.1]") << QStringLiteral("1.20.2") << 0;
    QTest::newRow("union") << QStringLiteral("[1.19,1.19.4],[1.20.1,1.20.4]") << QStringLiteral("1.20.2") << 1;
    QTest::newRow("bare version is a hint") << QStringLiteral("1.20.1") << QStringLiteral("26.4") << 1;
}

void ModCheckerTest::mavenMinecraftRanges()
{
    QFETCH(QString, range);
    QFETCH(QString, game);
    QFETCH(int, expected);
    const auto result = ModChecker::mavenRangeMatches(range, game);
    QCOMPARE(result.has_value() ? (*result ? 1 : 0) : -1, expected);
}

void ModCheckerTest::parsersKeepMinecraftVersions()
{
    auto fabric = ModChecker::parseFabric(R"({"id":"a","depends":{"minecraft":[">=26.3 <26.4","26.5"]}})");
    QCOMPARE(fabric.minecraftVersions, (QStringList{ ">=26.3 <26.4", "26.5" }));
    QVERIFY(!fabric.mavenRange);

    auto quilt = ModChecker::parseQuilt(
        R"({"quilt_loader":{"id":"q","depends":[{"id":"minecraft","versions":{"any":["1.20.1","1.20.2"]}}]}})");
    QCOMPARE(quilt.minecraftVersions, (QStringList{ "1.20.1", "1.20.2" }));

    auto forge = ModChecker::parseForgeToml(R"toml(
modLoader="javafml"
loaderVersion="[47,)"
[[mods]]
modId="f"
[[dependencies.f]]
modId="minecraft"
mandatory=true
versionRange="[1.20.1,1.21)"
)toml");
    QVERIFY2(forge.error.isEmpty(), qPrintable(forge.error));
    QCOMPARE(forge.minecraftVersions, QStringList{ "[1.20.1,1.21)" });
    QVERIFY(forge.mavenRange);
}

void ModCheckerTest::wrongMinecraftVersionIsReported()
{
    const auto old = ModChecker::parseFabric(R"({"id":"lighty","name":"Lighty","version":"4.0.1","depends":{"minecraft":"~26.3"}})",
                                             QStringLiteral("lighty-26.3.jar"));
    const auto current =
        ModChecker::parseFabric(R"({"id":"sodium","version":"0.9.4","depends":{"minecraft":">=26.4 <26.5"}})", QStringLiteral("sodium.jar"));
    const auto unknown = ModChecker::parseFabric(R"({"id":"odd","depends":{"minecraft":"26.4-rc.1"}})", QStringLiteral("odd.jar"));

    auto issues = ModChecker::analyze({ old, current, unknown }, QStringLiteral("26.4"));
    QCOMPARE(countSeverity(issues, ModChecker::Issue::Severity::Error), 1);
    QVERIFY(hasSummary(issues, QStringLiteral("another Minecraft version")));
    QVERIFY(hasDetails(issues, QStringLiteral("lighty-26.3.jar")));
    QVERIFY(!hasDetails(issues, QStringLiteral("sodium.jar")));
    QVERIFY(!hasDetails(issues, QStringLiteral("odd.jar")));
    QCOMPARE(issues.first().files, QStringList{ "lighty-26.3.jar" });

    // Without a game version (or with a snapshot) nothing is guessed.
    QVERIFY(ModChecker::analyze({ old }).isEmpty());
    QVERIFY(ModChecker::analyze({ old }, QStringLiteral("26w14a")).isEmpty());
}

QTEST_GUILESS_MAIN(ModCheckerTest)

#include "ModChecker_test.moc"
