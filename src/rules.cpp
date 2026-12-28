#include "rules.h"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <algorithm>
#include <filesystem>
#include <unistd.h>

static constexpr quint64 MB = 1024 * 1024, GB = 1024 * MB;

bool canRemove(const QString &path, const QString &home, const QStringList &dataMounts) {
    if (!path.startsWith('/') || QDir::cleanPath(path) != path) return false;
    const QFileInfo info(path);
    // A symlinked parent could lead anywhere, so compare the resolved location.
    const QString parent = QFileInfo(info.absolutePath()).canonicalFilePath();
    if (parent.isEmpty()) return false;
    const QString real = QDir::cleanPath(parent + '/' + info.fileName());

    for (const char *keep : {".config", ".local", ".local/share", ".local/state", ".cache", ".ssh", ".gnupg", "Work",
                                "Documents", "Downloads", "Pictures", "Videos", "Music", ".local/share/Steam"})
        if (real == home + '/' + QLatin1String(keep)) return false;
    for (const QString secret : {".ssh", ".gnupg"})
        if (real.startsWith(home + '/' + secret + '/')) return false;
    if (real == home || dataMounts.contains(real)) return false;

    QStringList roots = dataMounts;
    roots << home;
    return std::any_of(roots.begin(), roots.end(),
                       [&](const QString &root) { return root != "/" && real.startsWith(root + '/'); });
}

int purgeContents(const QString &directory) {
    const QFileInfo info(directory);
    if (info.isSymLink() || !info.isDir()) return 0;
    int failures = 0;
    const auto entries = QDir(directory).entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
    for (const auto &entry : entries) {
        std::error_code error;
        std::filesystem::remove_all(std::filesystem::path(QFile::encodeName(entry.absoluteFilePath()).toStdString()), error);
        if (error) ++failures;
    }
    return failures;
}

static void add(QList<Suggestion> &list, Suggestion s, quint64 minimum = 50 * MB) {
    if (s.size == 0)
        for (const auto &item : s.items) s.size += item.size;
    if (s.size < minimum || s.items.isEmpty()) return;
    std::sort(s.items.begin(), s.items.end(), [](const Item &a, const Item &b) { return a.size > b.size; });
    list.append(s);
}

static QList<Item> sized(const QStringList &paths, ScanStats &stats) {
    QList<Item> items;
    for (const QString &path : paths) {
        const QFileInfo info(path);
        if (!info.isDir() || info.isSymLink()) continue;
        const quint64 size = diskUsage(path, stats);
        if (size > MB) items.append({path, size});
    }
    return items;
}

static QString run(const QString &program, const QStringList &arguments, const QByteArray &input = {}) {
    QProcess process;
    auto environment = QProcessEnvironment::systemEnvironment();
    environment.insert("LC_ALL", "C");
    process.setProcessEnvironment(environment);
    process.start(program, arguments);
    process.write(input);
    process.closeWriteChannel();
    if (!process.waitForFinished(20000)) return {};
    return QString::fromUtf8(process.readAllStandardOutput());
}

QStringList steamRoots(const QString &home) {
    QStringList roots, seen;
    for (const char *place : {"/.local/share/Steam", "/.steam/steam", "/.steam/debian-installation",
                              "/.var/app/com.valvesoftware.Steam/.local/share/Steam",
                              "/snap/steam/common/.local/share/Steam"}) {
        const QString path = home + QLatin1String(place);
        // ~/.steam/steam is usually a link to one of the others.
        const QString real = QFileInfo(path).canonicalFilePath();
        if (real.isEmpty() || seen.contains(real) || !QFileInfo::exists(path + "/steamapps")) continue;
        seen << real;
        roots << path;
    }
    return roots;
}

// Every library Steam knows about, whether or not its disk is there now.
static QStringList steamLibraries(const QString &home) {
    QStringList libraries, seen;
    const QRegularExpression pathLine(R"re("path"\s+"([^"]+)")re");
    auto add = [&](const QString &library) {
        const QString real = QFileInfo(library).canonicalFilePath();
        const QString key = real.isEmpty() ? library : real;
        if (!seen.contains(key)) { seen << key; libraries << library; }
    };
    for (const QString &root : steamRoots(home)) {
        add(root);
        QFile vdf(root + "/steamapps/libraryfolders.vdf");
        if (!vdf.open(QIODevice::ReadOnly)) continue;
        for (auto it = pathLine.globalMatch(QString::fromUtf8(vdf.readAll())); it.hasNext();)
            add(it.next().captured(1));
    }
    return libraries;
}

QList<Game> steamGames(const QString &home) {
    static const QRegularExpression pair(R"re("(\w+)"\s+"((?:[^"\\]|\\.)*)")re");
    static const QRegularExpression tool("^(Proton( |$)|Steam Linux Runtime|Steamworks Common|Legacy Steam Runtime)");
    QList<Game> games;
    QSet<QString> seen;
    for (const QString &library : steamLibraries(home)) {
        const QDir apps(library + "/steamapps");
        for (const QString &file : apps.entryList({"appmanifest_*.acf"}, QDir::Files)) {
            QFile manifest(apps.filePath(file));
            if (!manifest.open(QIODevice::ReadOnly)) continue;
            QHash<QString, QString> values;
            for (auto it = pair.globalMatch(QString::fromUtf8(manifest.readAll())); it.hasNext();) {
                const auto match = it.next();
                const QString key = match.captured(1).toLower();
                if (!values.contains(key)) values.insert(key, match.captured(2));
            }
            const Game game{values.value("appid"), values.value("name"),
                            library + "/steamapps/common/" + values.value("installdir"),
                            values.value("sizeondisk").toULongLong(), values.value("lastplayed").toLongLong()};
            bool number = false;
            game.id.toUInt(&number);
            if (!number || game.name.isEmpty() || tool.match(game.name).hasMatch() || seen.contains(game.id)) continue;
            seen.insert(game.id);
            games.append(game);
        }
    }
    std::sort(games.begin(), games.end(), [](const Game &a, const Game &b) { return a.size > b.size; });
    return games;
}

QSet<QString> runningPrograms(const QString &proc) {
    QSet<QString> names;
    for (const QString &pid : QDir(proc).entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        QFile comm(proc + '/' + pid + "/comm");
        if (comm.open(QIODevice::ReadOnly)) names.insert(QString::fromUtf8(comm.readAll()).trimmed());
    }
    return names;
}

QString blocker(const QString &suggestionId, const QStringList &paths, const QSet<QString> &running) {
    if (suggestionId.startsWith("steam-"))
        return running.contains("steam") || running.contains("steamwebhelper") ? "Steam" : QString();
    if (suggestionId != "browser") return {};
    // Only a browser whose own cache is on the list is in the way.
    const struct { const char *folder, *process, *name; } browsers[] = {
        {"/chromium", "chromium", "Chromium"}, {"/google-chrome", "chrome", "Chrome"},
        {"/mozilla", "firefox", "Firefox"}, {"/BraveSoftware", "brave", "Brave"}};
    QStringList open;
    for (const auto &browser : browsers)
        for (const QString &path : paths)
            if (path.endsWith(browser.folder) && running.contains(browser.process)) open << browser.name;
    return open.join(", ");
}

QString describePlace(const QString &path, const QString &home, const QList<Game> &games) {
    const auto game = [&](const QString &id) {
        for (const auto &g : games)
            if (g.id == id) return g.name;
        return Rules::tr("number %1, not installed or not from Steam").arg(id);
    };
    static const QRegularExpression steamFolder("/steamapps/(compatdata|shadercache|workshop/content)/(\\d+)(/|$)");
    if (const auto m = steamFolder.match(path); m.hasMatch()) {
        const QString name = game(m.captured(2));
        if (m.captured(1) == "compatdata")
            return Rules::tr("Windows environment of a game (%1). Saves may be inside.").arg(name);
        if (m.captured(1) == "shadercache") return Rules::tr("Shader cache of a game (%1). Steam builds it again.").arg(name);
        return Rules::tr("Workshop mods of a game (%1).").arg(name);
    }
    for (const auto &g : games)
        if (path == g.path || path.startsWith(g.path + '/'))
            return Rules::tr("Files of the game %1. Remove it through Steam.").arg(g.name);
    if (path.contains("/.Trash-") || path.startsWith(home + "/.local/share/Trash")) return Rules::tr("The trash: files you already deleted.");
    if (path == home + "/.cache" || path.startsWith(home + "/.cache/")) return Rules::tr("Cache: programs create it again when needed.");
    if (path.startsWith(home + "/.config")) return Rules::tr("Program settings. Removing them resets the program.");
    if (path.startsWith(home + "/.local")) return Rules::tr("Data of installed programs.");
    if (path.contains("/node_modules")) return Rules::tr("Libraries downloaded for a JavaScript project.");
    if (path.contains("/.venv")) return Rules::tr("Python environment of a project.");
    if (path == "/swap" || path.startsWith("/swap/")) return Rules::tr("Swap file: extra memory on disk. Do not remove.");
    for (const QString system : {"/usr", "/boot", "/etc", "/var", "/opt"})
        if (path == system || path.startsWith(system + '/')) return Rules::tr("Part of the system. Better left alone.");
    return {};
}

// Game folders left in compatdata and shadercache by games no longer installed.
static void steam(const Environment &env, ScanStats &stats, QList<Suggestion> &list) {
    const QStringList libraries = steamLibraries(env.home);
    QStringList missing;
    QSet<QString> installed;
    for (const QString &library : libraries) {
        const QDir apps(library + "/steamapps");
        if (!apps.exists()) { missing << library; continue; }
        for (const QString &name : apps.entryList({"appmanifest_*.acf"}, QDir::Files))
            installed.insert(name.section('_', 1).section('.', 0, 0));
    }

    QStringList shaders;
    QList<Item> prefixes;
    for (const QString &library : libraries) {
        for (const QString kind : {"shadercache", "compatdata"}) {
            const QDir dir(library + "/steamapps/" + kind);
            for (const QString &id : dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks)) {
                if (kind == "shadercache") { shaders << dir.filePath(id); continue; }
                bool number = false;
                const quint32 app = id.toUInt(&number);
                // Ids above 2^31 are games added by hand, which have no manifest.
                if (!number || app == 0 || app >= 0x80000000u || installed.contains(id)) continue;
                prefixes += sized({dir.filePath(id)}, stats);
            }
        }
    }
    Suggestion cache{Suggestion::Purge, "steam-shaders", Rules::tr("Steam shader cache"),
                     Rules::tr("Steam builds it again. Games may stutter a little on the first launch. Close Steam first.")};
    cache.items = sized(shaders, stats);
    add(list, cache);

    Suggestion old{Suggestion::Review, "steam-prefixes", Rules::tr("Leftovers of removed games"),
                   Rules::tr("Windows environments of games that are not installed. Saves without Steam Cloud may be inside.")};
    if (!missing.isEmpty())
        old.explanation += ' ' + Rules::tr("Unavailable libraries, their games look removed: %1").arg(missing.join(", "));
    old.items = prefixes;
    add(list, old);
}

QStringList flatpakRefs(const QString &output) {
    static const QRegularExpression row(R"(^\s*\d+\.\s+(?:\[.\]\s+)?([\w-]+(?:\.[\w-]+){2,})\s+(\S+))",
                                        QRegularExpression::MultilineOption);
    QStringList refs;
    for (auto it = row.globalMatch(output); it.hasNext();) {
        const auto match = it.next();
        refs << match.captured(1) + "//" + match.captured(2);
    }
    return refs;
}

QList<Suggestion> packageCaches(const QString &systemRoot, ScanStats &stats) {
    const struct { const char *id, *program; QStringList folders, command; } managers[] = {
        {"apt", "/usr/bin/apt-get", {"/var/cache/apt/archives"}, {"pkexec", "apt-get", "clean"}},
        {"dnf", "/usr/bin/dnf", {"/var/cache/dnf", "/var/cache/libdnf5"}, {"pkexec", "dnf", "clean", "all"}},
        {"zypper", "/usr/bin/zypper", {"/var/cache/zypp/packages"}, {"pkexec", "zypper", "clean", "--all"}}};
    QList<Suggestion> list;
    for (const auto &manager : managers) {
        if (!QFileInfo::exists(systemRoot + manager.program)) continue;
        Suggestion s{Suggestion::Command, manager.id, Rules::tr("Downloaded packages"),
                     Rules::tr("Installation files kept by the package manager; downloaded again when needed. Asks for your password.")};
        for (const QString &folder : manager.folders) {
            const quint64 size = diskUsage(systemRoot + folder, stats);
            if (size > MB) s.items.append({systemRoot + folder, size});
        }
        s.command = manager.command;
        add(list, s);
    }
    return list;
}

QList<Item> packageSizes(const QString &output) {
    static const QRegularExpression field(R"(^(Name|Installed Size)\s*:\s*(.+)$)", QRegularExpression::MultilineOption);
    QList<Item> items;
    QString name;
    for (auto it = field.globalMatch(output); it.hasNext();) {
        const auto match = it.next();
        if (match.captured(1) == "Name") { name = match.captured(2).trimmed(); continue; }
        const QString value = match.captured(2);
        const double scale = value.contains("GiB") ? GB : value.contains("MiB") ? MB : value.contains("KiB") ? 1024 : 1;
        items.append({name, quint64(value.section(' ', 0, 0).toDouble() * scale)});
    }
    return items;
}

QList<QStringList> batch(const QList<QStringList> &commands) {
    QList<QStringList> plain, root;
    for (const auto &command : commands)
        (command.value(0) == "pkexec" ? root : plain) << command;
    if (root.size() > 1) {
        QString script = "status=0";
        for (const auto &command : root) {
            script += ';';
            for (QString word : command.mid(1)) script += " '" + word.replace('\'', "'\\''") + '\'';
            script += " || status=1";
        }
        script += "; exit $status";
        root = {{"pkexec", "sh", "-c", script}};
    }
    return root + plain;
}

// paccache's dry run says exactly what would be freed.
static void paccache(QList<Suggestion> &list, Suggestion s, const QString &dry, const QStringList &arguments) {
    static const QRegularExpression saved(R"(disk space saved: ([\d.]+) (\w)iB)");
    const auto match = saved.match(run("paccache", {dry}));
    if (!match.hasMatch()) return;
    const QString unit = match.captured(2);
    const double scale = unit == "G" ? GB : unit == "M" ? MB : 1024;
    s.size = quint64(match.captured(1).toDouble() * scale);
    s.items = {{"/var/cache/pacman/pkg", s.size}};
    s.command = QStringList{"pkexec", "paccache"} + arguments;
    add(list, s);
}

// Packages installed as dependencies that nothing needs any more.
static void orphans(QList<Suggestion> &list) {
    const QStringList names = run("pacman", {"-Qdtq"}).split('\n', Qt::SkipEmptyParts);
    if (names.isEmpty()) return;
    Suggestion s{Suggestion::Command, "orphans", Rules::tr("Orphan packages"),
                 Rules::tr("Installed as dependencies, and nothing needs them now. Check the list: you may use some of them yourself. Asks for your password.")};
    s.items = packageSizes(run("pacman", QStringList{"-Qi"} + names));
    s.command = QStringList{"pkexec", "pacman", "-Rs", "--noconfirm"} + names;
    s.caution = true;
    add(list, s, MB);
}

// Runtimes no installed Flatpak application needs any more.
static void flatpakUnused(QList<Suggestion> &list) {
    // Without a terminal Flatpak answers its own question with "no", so this
    // only prints what it would remove. The "n" says the same once more.
    const QStringList refs = flatpakRefs(run("flatpak", {"uninstall", "--unused"}, "n\n"));
    Suggestion s{Suggestion::Command, "flatpak", Rules::tr("Unused Flatpak components"),
                 Rules::tr("Runtimes that no installed application needs any more.")};
    static const QRegularExpression amount(R"(([\d.]+)\s*([kMG])B)");
    for (const QString &ref : refs) {
        const auto match = amount.match(run("flatpak", {"info", "--show-size", ref}).replace(QChar(0xa0), ' '));
        if (!match.hasMatch()) continue;
        const double scale = match.captured(2) == "G" ? 1e9 : match.captured(2) == "M" ? 1e6 : 1e3;
        s.items.append({ref, quint64(match.captured(1).toDouble() * scale)});
    }
    s.command = {"flatpak", "uninstall", "--unused", "-y"};
    add(list, s);
}

QList<Suggestion> Rules::fixed(const Environment &env, ScanStats &stats) {
    QList<Suggestion> list;
    const QString &home = env.home;

    QStringList trash{home + "/.local/share/Trash/files", home + "/.local/share/Trash/info",
                      home + "/.local/share/Trash/expunged"};
    for (const QString &mount : env.dataMounts) {
        const QString base = mount + "/.Trash-" + QString::number(getuid());
        trash << base + "/files" << base + "/info" << base + "/expunged";
    }
    Suggestion bin{Suggestion::Purge, "trash", tr("Trash"),
                   tr("Files you already deleted. Once emptied they cannot be brought back.")};
    bin.items = sized(trash, stats);
    add(list, bin, MB);

    // Folders of ~/.cache that some rule already speaks for.
    QSet<QString> known{"huggingface"};
    auto cache = [&](const QString &id, const QString &title, const QString &explanation, const QStringList &paths) {
        Suggestion s{Suggestion::Purge, id, title, explanation};
        QStringList full;
        for (const QString &p : paths) {
            full << home + '/' + p;
            if (p.startsWith(".cache/")) known.insert(p.section('/', 1, 1));
        }
        s.items = sized(full, stats);
        add(list, s);
    };
    cache("browser", tr("Browser caches"), tr("Copies of web pages. Sign-ins and history stay. Close the browser first."),
          {".cache/chromium", ".cache/google-chrome", ".cache/mozilla", ".cache/BraveSoftware",
           ".var/app/org.mozilla.firefox/cache/mozilla", ".var/app/org.chromium.Chromium/cache/chromium",
           ".var/app/com.google.Chrome/cache/google-chrome", ".var/app/com.brave.Browser/cache/BraveSoftware",
           "snap/firefox/common/.cache/mozilla", "snap/chromium/common/.cache/chromium"});
    cache("dev", tr("Developer tool caches"), tr("Downloaded packages; they are fetched again when needed."),
          {".cache/yay", ".cache/paru", ".cache/pip", ".cache/uv", ".cache/mise", ".cache/pnpm", ".cache/go-build",
           ".cache/yarn", ".cache/deno", ".cache/composer", ".composer/cache", ".bun/install/cache",
           ".gradle/caches", ".npm/_cacache", ".cargo/registry/cache"});
    cache("test-browsers", tr("Browsers for tests and Electron"),
          tr("Downloaded by Playwright, Puppeteer, Cypress and Electron builds. Some projects must install them again."),
          {".cache/ms-playwright", ".cache/puppeteer", ".cache/Cypress", ".cache/electron", ".cache/electron-builder"});
    cache("thumbnails", tr("Thumbnails"), tr("Small previews of pictures and videos; recreated on demand."),
          {".cache/thumbnails"});

    Suggestion models{Suggestion::Review, "models", tr("Downloaded AI models"),
                      tr("Downloading them again takes time. Remove the ones you no longer use.")};
    for (const QString &base : {home + "/.cache/huggingface/hub", home + "/.ollama/models"})
        for (const QString &name : QDir(base).entryList({"models--*"}, QDir::Dirs))
            models.items += sized({base + '/' + name}, stats);
    add(list, models);

    Suggestion other{Suggestion::Review, "other-caches", tr("Other program caches"),
                     tr("Folders in ~/.cache without a rule of their own. Usually built again, but look before removing.")};
    QStringList unknown;
    for (const QString &name : QDir(home + "/.cache").entryList(QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot | QDir::NoSymLinks))
        if (!known.contains(name)) unknown << home + "/.cache/" + name;
    for (const auto &item : sized(unknown, stats))
        if (item.size >= 50 * MB) other.items.append(item);
    add(list, other);

    Suggestion downloads{Suggestion::Review, "installers", tr("Old installers and archives"),
                         tr("In Downloads, untouched for a month. Usually not needed after installing or unpacking.")};
    const QDir folder(home + "/Downloads");
    const QStringList patterns{"*.zip", "*.rar", "*.7z", "*.tar*", "*.iso", "*.exe", "*.msi", "*.deb", "*.rpm", "*.AppImage", "*.run"};
    for (const auto &info : folder.entryInfoList(patterns, QDir::Files | QDir::NoSymLinks))
        if (info.lastModified().toSecsSinceEpoch() < env.now - 30 * 86400)
            downloads.items.append({info.absoluteFilePath(), quint64(info.size())});
    add(list, downloads);

    steam(env, stats, list);

    if (env.system) {
        list += packageCaches(env.systemRoot, stats);
        flatpakUnused(list);
        paccache(list, {Suggestion::Command, "pacman", tr("Old package versions"),
                        tr("The two newest versions of each package are kept for rollback. Asks for your password.")},
                 "-dk2", {"-rk2"});
        paccache(list, {Suggestion::Command, "pacman-removed", tr("Cache of removed packages"),
                        tr("Installation files of programs that are no longer installed. Asks for your password.")},
                 "-duk0", {"-ruk0"});
        orphans(list);
        const quint64 journal = diskUsage("/var/log/journal", stats);
        if (journal > 300 * MB) {
            Suggestion s{Suggestion::Command, "journal", tr("System logs"),
                         tr("Keeps the latest 200 MB of the journal. Asks for your password.")};
            s.size = journal - 200 * MB;
            s.items = {{"/var/log/journal", journal}};
            s.command = {"pkexec", "journalctl", "--vacuum-size=200M"};
            add(list, s);
        }
        const quint64 dumps = diskUsage("/var/lib/systemd/coredump", stats);
        Suggestion s{Suggestion::Command, "coredumps", tr("Crash dumps"),
                     tr("Memory images of crashed programs, useful only for investigating them. Asks for your password.")};
        s.size = dumps;
        s.items = {{"/var/lib/systemd/coredump", dumps}};
        s.command = {"pkexec", "find", "/var/lib/systemd/coredump", "-type", "f", "-delete"};
        add(list, s);
    }
    return list;
}

QList<Suggestion> Rules::fromTree(const Node &root, const Environment &env) {
    Suggestion builds{Suggestion::Review, "builds", tr("Build folders of idle projects"),
                      tr("Dependencies and build results, unchanged for a month. The project can create them again.")};
    Suggestion big{Suggestion::Review, "big", tr("Large files untouched for half a year"),
                   tr("Only you know whether they are still needed.")};

    std::vector<const Node *> queue{&root};
    while (!queue.empty()) {
        const Node *node = queue.back();
        queue.pop_back();
        for (const auto &child : node->children) {
            if (child->size < 50 * MB) break;   // sorted, the rest is smaller
            const QString &name = child->name;
            if (child->dir) {
                // Hidden folders belong to programs, and Steam has its own rules.
                if (name.startsWith('.') || name == "steamapps" || name == "SteamLibrary") continue;
                const QString base = node->path() + '/';
                const bool generated =
                    (name == "node_modules" && QFileInfo::exists(base + "package.json")) ||
                    (name == "target" && QFileInfo::exists(base + "Cargo.toml"));
                if (generated) {
                    if (child->mtime < env.now - 30 * 86400) builds.items.append({child->path(), child->size});
                    continue;
                }
                queue.push_back(child.get());
            } else if (child->size >= GB && child->mtime < env.now - 180 * 86400) {
                big.items.append({child->path(), child->size});
            }
        }
    }
    QList<Suggestion> list;
    // Only what the user can actually trash: not /usr, the swap file and such.
    QStringList roots = env.dataMounts;
    roots << env.home;
    for (auto *items : {&builds.items, &big.items})
        items->removeIf([&](const Item &item) { return !canRemove(item.path, env.home, roots.mid(0, roots.size() - 1)); });
    add(list, builds);
    add(list, big);
    return list;
}
