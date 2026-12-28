#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QProcess>
#include <QTemporaryDir>
#include <QtTest>

#include "health.h"
#include "rules.h"
#include "treemap.h"
#include "updates.h"

class ProstorTests : public QObject {
    Q_OBJECT

    static void write(const QString &path, int bytes) {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(QByteArray(bytes, 'x'));
    }

private slots:
    void scanAddsUpAndIgnoresLinks() {
        QTemporaryDir dir, outside;
        write(outside.filePath("big"), 4 << 20);
        write(dir.filePath("a/one"), 1 << 20);
        QVERIFY(QFile::link(outside.path(), dir.filePath("link")));
        ScanStats stats;
        auto tree = scanTree(dir.path(), stats);
        QVERIFY(tree->size >= (1u << 20));
        QVERIFY(tree->size < (2u << 20));
        QCOMPARE(tree->children.front()->path(), dir.filePath("a"));
        const quint64 before = tree->size, part = tree->children.front()->size;
        tree->children.front()->detach();
        QCOMPARE(tree->size, before - part);
    }

    void otherDisksAreSkippedButSubvolumesKept() {
        const QList<Mount> mounts{{"/", "/dev/a", "btrfs"}, {"/home", "/dev/a", "btrfs"},
                                  {"/mnt/D", "/dev/b", "ext4"}, {"/opt/x", "/dev/b", "ext4"}};
        QCOMPARE(foreignMounts("/", mounts), (QSet<QString>{"/mnt/D", "/opt/x"}));
        QVERIFY(!foreignMounts("/mnt/D", mounts).contains("/mnt/D"));
    }

    void deletionIsFenced() {
        QTemporaryDir home, outside;
        const QString h = QFileInfo(home.path()).canonicalFilePath();
        write(h + "/.cache/app/file", 10);
        write(outside.filePath("keep/file"), 10);
        QVERIFY(canRemove(h + "/.cache/app", h, {}));
        for (const QString &path : {h, h + "/.cache", h + "/.config", h + "/.ssh/id", QString("/"), QString("/etc"),
                                    h + "/.cache/../..", outside.filePath("keep")})
            QVERIFY2(!canRemove(path, h, {}), qPrintable(path));
        QVERIFY(QFile::link(outside.path(), h + "/escape"));
        QVERIFY(!canRemove(h + "/escape/keep", h, {}));
        QVERIFY(!canRemove("/mnt", h, {"/mnt"}));
    }

    void purgeKeepsTheFolderAndLinkTargets() {
        QTemporaryDir dir, outside;
        write(outside.filePath("file"), 10);
        write(dir.filePath("sub/file"), 10);
        QVERIFY(QFile::link(outside.path(), dir.filePath("link")));
        QCOMPARE(purgeContents(dir.path()), 0);
        QVERIFY(QDir(dir.path()).isEmpty());
        QVERIFY(QFile::exists(outside.filePath("file")));
    }

    void installedGamesAreNotLeftovers() {
        QTemporaryDir home;
        const QString steam = home.filePath(".local/share/Steam/steamapps");
        write(steam + "/libraryfolders.vdf", 0);
        write(steam + "/appmanifest_10.acf", 1);
        write(steam + "/compatdata/10/f", 60 << 20);
        write(steam + "/compatdata/20/f", 60 << 20);
        write(steam + "/compatdata/3000000000/f", 60 << 20);
        ScanStats stats;
        const auto list = Rules::fixed({home.path(), {}, false, 0}, stats);
        QCOMPARE(list.size(), 1);
        QCOMPARE(list[0].items.size(), 1);
        QVERIFY(list[0].items[0].path.endsWith("/20"));
    }

    void gamesAreListedWithoutTools() {
        QTemporaryDir home;
        const QString steam = home.filePath(".local/share/Steam/steamapps");
        write(steam + "/libraryfolders.vdf", 0);
        auto manifest = [&](const QString &id, const QByteArray &name) {
            QFile file(steam + "/appmanifest_" + id + ".acf");
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("\"appid\" \"" + id.toUtf8() + "\"\n\"name\" \"" + name
                       + "\"\n\"installdir\" \"x\"\n\"SizeOnDisk\" \"5\"\n\"LastPlayed\" \"7\"\n");
        };
        manifest("1", "Protonaut");
        manifest("2", "Proton 11.0");
        manifest("3", "Steam Linux Runtime 4.0");
        const auto games = steamGames(home.path());
        QCOMPARE(games.size(), 1);
        QCOMPARE(games[0].name, QString("Protonaut"));
        QCOMPARE(games[0].lastPlayed, qint64(7));
    }

    void runningProgramsBlockTheirOwnCache() {
        QTemporaryDir proc;
        write(proc.filePath("12/comm"), 0);
        QFile comm(proc.filePath("12/comm"));
        QVERIFY(comm.open(QIODevice::WriteOnly));
        comm.write("chromium\n");
        comm.close();
        const auto running = runningPrograms(proc.path());
        QCOMPARE(blocker("browser", {"/h/.cache/chromium"}, running), QString("Chromium"));
        QVERIFY(blocker("browser", {"/h/.cache/mozilla"}, running).isEmpty());
        QVERIFY(blocker("steam-shaders", {}, running).isEmpty());
        QCOMPARE(blocker("steam-shaders", {}, {"steam"}), QString("Steam"));
    }

    void disksAreJudged() {
        const qint64 now = 10000000;
        DiskFacts disk;
        disk.smart = true;
        disk.kind = "HDD";
        QCOMPARE(assess(disk, now).level, Verdict::Fine);
        disk.uncorrected = 22;
        disk.lastLinkError = now - 8 * 86400;
        QCOMPARE(assess(disk, now).level, Verdict::Fine);
        QCOMPARE(assess(disk, now).notes.size(), 2);
        disk.lastLinkError = now - 3600;
        QCOMPARE(assess(disk, now).level, Verdict::Attention);
        disk.pending = 1;
        QCOMPARE(assess(disk, now).level, Verdict::Bad);
        DiskFacts silent;
        QCOMPARE(assess(silent, now).level, Verdict::Unknown);
    }

    void kernelErrorsFollowTheDiskNotItsName() {
        const auto last = linkErrors(
            "1.0 h kernel: ata2.00: ATA-8: ST1000DM010-2EP102, CC43, max UDMA/133\n"
            "2.0 h kernel: scsi 1:0:0:0: Direct-Access     ATA      ST1000DM010-2EP1 CC43\n"
            "3.0 h kernel: sd 1:0:0:0: [sdb] Attached SCSI disk\n"
            "100.5 h kernel: I/O error, dev sdb, sector 1\n"
            "-- Boot abc --\n"
            "150.0 h kernel: ata2.00: ATA-9: Samsung SSD 850 EVO 250GB, EMT02B6Q, max UDMA/133\n"
            "200.1 h kernel: ata2: hard resetting link\n"
            "300.1 h kernel: I/O error, dev sdb, sector 1\n");
        QCOMPARE(last.value("ST1000DM010-2EP102"), qint64(100));
        QCOMPARE(last.value("Samsung SSD 850 EVO 250GB"), qint64(200));
        QCOMPARE(last.size(), 2);
    }

    void knownPlacesAreExplained() {
        const QList<Game> games{{"10", "Elden", "/l/steamapps/common/Elden", 1, 0}};
        QVERIFY(describePlace("/l/steamapps/compatdata/10/pfx", "/h", games).contains("Elden"));
        QVERIFY(describePlace("/l/steamapps/common/Elden/data", "/h", games).contains("Elden"));
        QVERIFY(describePlace("/h/Documents/a.txt", "/h", games).isEmpty());
        QVERIFY(!describePlace("/usr/lib", "/h", games).isEmpty());
    }

    void everyCatalogIsComplete() {
        const QDir catalogs(QFINDTESTDATA("../src/i18n"));
        auto read = [&](const QString &name) {
            QFile file(catalogs.filePath(name));
            return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
        };
        const QJsonObject reference = read("ru.json");
        QVERIFY(!reference.isEmpty());
        for (const QString &name : catalogs.entryList({"*.json"})) {
            if (name == "en.json") continue;
            QCOMPARE(read(name).keys(), reference.keys());
        }
    }

    void steamIsFoundInFlatpakAndOnlyOnce() {
        QTemporaryDir home;
        const QString flatpak = home.filePath(".var/app/com.valvesoftware.Steam/.local/share/Steam");
        QDir().mkpath(flatpak + "/steamapps");
        QDir().mkpath(home.filePath(".steam"));
        QVERIFY(QFile::link(flatpak, home.filePath(".steam/steam")));
        QCOMPARE(steamRoots(home.path()).size(), 1);
    }

    void packageCachesFollowTheInstalledManager() {
        QTemporaryDir root;
        write(root.filePath("var/cache/apt/archives/a.deb"), 60 << 20);
        ScanStats stats;
        QVERIFY(packageCaches(root.path(), stats).isEmpty());
        write(root.filePath("usr/bin/apt-get"), 1);
        const auto list = packageCaches(root.path(), stats);
        QCOMPARE(list.size(), 1);
        QCOMPARE(list[0].command, (QStringList{"pkexec", "apt-get", "clean"}));
    }

    void packageSizesAreRead() {
        const auto items = packageSizes("Name            : abc\nVersion : 1\nInstalled Size  : 1.50 MiB\n\n"
                                        "Name            : def\nInstalled Size  : 2.00 KiB\n");
        QCOMPARE(items.size(), 2);
        QCOMPARE(items[0].path, QString("abc"));
        QCOMPARE(items[0].size, quint64(3 << 19));
        QCOMPARE(items[1].size, quint64(2048));
    }

    void passwordCommandsAreJoined() {
        const QStringList one{"pkexec", "paccache", "-rk2"}, plain{"flatpak", "uninstall"};
        QCOMPARE(batch({plain, one}), (QList<QStringList>{one, plain}));
        const auto joined = batch({one, plain, {"pkexec", "echo", "it's"}});
        QCOMPARE(joined.size(), 2);
        QCOMPARE(joined[0].mid(0, 3), (QStringList{"pkexec", "sh", "-c"}));
        // The script itself, run without privileges, must keep words whole.
        QProcess shell;
        shell.start("sh", {"-c", batch({{"pkexec", "printf", "[%s]", "it's $HOME"}, {"pkexec", "false"}})[0][3]});
        QVERIFY(shell.waitForFinished());
        QCOMPARE(shell.readAllStandardOutput(), QByteArray("[it's $HOME]"));
        QCOMPARE(shell.exitCode(), 1);
    }

    void unknownCachesAreOnlyOfferedForReview() {
        QTemporaryDir home;
        write(home.filePath(".cache/strange/f"), 60 << 20);
        write(home.filePath(".cache/ms-playwright/f"), 60 << 20);
        ScanStats stats;
        const auto list = Rules::fixed({home.path(), {}, false, 0}, stats);
        QCOMPARE(list.size(), 2);
        for (const auto &s : list) {
            QCOMPARE(s.items.size(), 1);
            QCOMPARE(s.kind, s.id == "other-caches" ? Suggestion::Review : Suggestion::Purge);
        }
    }

    void flatpakRowsAreRead() {
        const QString table = "        ID                                Branch   Op\n"
                              " 1. [-] org.freedesktop.Platform          23.08    r\n"
                              " 2.     org.gnome.Platform.Locale         45       r\n"
                              "Proceed with these changes to the system installation? [Y/n]: n\n";
        QCOMPARE(flatpakRefs(table), (QStringList{"org.freedesktop.Platform//23.08", "org.gnome.Platform.Locale//45"}));
        QVERIFY(flatpakRefs("Nothing unused to uninstall\n").isEmpty());
    }

    void onlyNewerReleasesAreAnnounced() {
        QCOMPARE(Updates::newer(R"({"tag_name":"v0.10.0"})", "0.9.0"), QString("0.10.0"));
        QVERIFY(Updates::newer(R"({"tag_name":"v0.3.0"})", "0.3.0").isEmpty());
        QVERIFY(Updates::newer(R"({"message":"rate limit"})", "0.3.0").isEmpty());
    }

    void treemapFillsTheArea() {
        const auto rects = Treemap::squarify({6, 6, 4, 3, 2, 2, 1}, QRectF(0, 0, 600, 400));
        QCOMPARE(rects.size(), 7);
        double area = 0;
        for (const auto &r : rects) area += r.width() * r.height();
        QVERIFY(qAbs(area - 240000) < 1);
    }
};

QTEST_MAIN(ProstorTests)
#include "prostor_tests.moc"
