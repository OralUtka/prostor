#include "backend.h"

#include <QClipboard>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QLocale>
#include <QMimeDatabase>
#include <QUrl>
#include <QProcess>
#include <QStorageInfo>
#include <QtConcurrent>

Backend::Backend(QObject *parent, const Environment &env) : QObject(parent), m_env(env) {
    if (m_env.home.isEmpty()) m_env.home = QDir::homePath();
    m_tick.setInterval(200);
    m_watchPrograms.setInterval(3000);
    connect(&m_watchPrograms, &QTimer::timeout, this, &Backend::checkRunning);
    m_watchPrograms.start();
    connect(&m_tick, &QTimer::timeout, this, &Backend::progressChanged);
    connect(&m_scan, &QFutureWatcher<ScanResult>::finished, this, [this] {
        const ScanResult result = m_scan.result();
        m_tick.stop();
        m_busy = false;
        m_tree = result.tree;
        m_current = m_tree.get();
        m_suggestions = result.suggestions;
        m_games = result.games;
        checkRunning();
        emit gamesChanged();
        if (m_stats->cancel) say(tr("Stopped: the sizes shown are incomplete."));
        emit busyChanged();
        emit viewChanged();
        emit suggestionsChanged();
    });
}

Backend::~Backend() {
    stop();
    m_scan.waitForFinished();
}

QStringList Backend::dataMounts() const {
    QStringList points;
    for (const auto &m : readMounts())
        if (m.point.startsWith("/mnt/") || m.point.startsWith("/run/media/")) points << m.point;
    points += m_env.dataMounts;
    return points;
}

void Backend::scan(const QString &path) {
    if (m_busy || (!path.isEmpty() && !QFileInfo(path).isDir())) return;
    m_root = path.isEmpty() ? QString() : QDir::cleanPath(path);
    // Let the view drop its pointers before the old tree goes away.
    m_current = nullptr;
    emit viewChanged();
    m_tree.reset();
    m_suggestions.clear();
    emit suggestionsChanged();
    say({});

    m_stats = std::make_shared<ScanStats>();
    Environment env = m_env;
    env.dataMounts = dataMounts();
    env.now = QDateTime::currentSecsSinceEpoch();
    const auto stats = m_stats;
    const QString root = m_root;
    QList<std::pair<QString, QString>> targets;   // mount point, label
    if (root.isEmpty())
        for (const auto &entry : disks()) {
            const auto disk = entry.toMap();
            if (disk.value("disk").toBool()) targets.append({disk.value("path").toString(), disk.value("name").toString()});
        }
    m_busy = true;
    emit busyChanged();
    m_tick.start();
    m_scan.setFuture(QtConcurrent::run([env, stats, root, targets] {
        ScanResult result;
        const auto mounts = readMounts();
        if (root.isEmpty()) {
            auto computer = std::make_shared<Node>();
            computer->computer = computer->dir = true;
            for (const auto &[point, label] : targets) {
                auto disk = scanTree(point, *stats, foreignMounts(point, mounts));
                disk->label = label;
                disk->parent = computer.get();
                computer->size += disk->size;
                computer->children.push_back(std::move(disk));
            }
            std::sort(computer->children.begin(), computer->children.end(),
                      [](const auto &a, const auto &b) { return a->size > b->size; });
            result.tree = computer;
        } else {
            result.tree = scanTree(root, *stats, foreignMounts(root, mounts));
        }
        result.games = steamGames(env.home);
        if (!stats->cancel) {
            ScanStats other;
            result.suggestions = Rules::fixed(env, other) + Rules::fromTree(*result.tree, env);
            std::sort(result.suggestions.begin(), result.suggestions.end(),
                      [](const Suggestion &a, const Suggestion &b) { return a.size > b.size; });
        }
        return result;
    }));
}

QString Backend::formatSize(double bytes) const {
    const QStringList units{tr("B"), tr("KB"), tr("MB"), tr("GB"), tr("TB")};
    int unit = 0;
    while (bytes >= 1024 && unit < units.size() - 1) { bytes /= 1024; ++unit; }
    return QLocale().toString(bytes, 'f', unit >= 3 ? 1 : 0) + ' ' + units[unit];
}

QString Backend::progress() const {
    if (!m_stats) return {};
    return tr("Scanning… %1 files, %2").arg(QLocale().toString(qulonglong(m_stats->files)), formatSize(double(m_stats->bytes)));
}

QString Backend::location() const {
    if (!m_current) return {};
    return m_current->computer ? tr("All disks") : m_current->path();
}

// The way from the top of the scan down to the folder on screen.
QVariantList Backend::crumbs() const {
    QVariantList list;
    for (const Node *node = m_current; node; node = node->parent) {
        const QString label = node->computer ? tr("All disks") : !node->label.isEmpty() ? node->label : node->name;
        list.prepend(QVariantMap{{"label", label}, {"path", node->path()}});
    }
    return list;
}

// What the suggestions that need no judgement would free together.
QString Backend::safeTotal() const {
    quint64 total = 0;
    for (const auto &s : m_suggestions)
        if (s.kind != Suggestion::Review && !s.caution) total += s.size;
    return total ? formatSize(double(total)) : QString();
}

QString Backend::summary() const {
    if (!m_current) return {};
    if (m_current->computer) return tr("%1 used").arg(formatSize(double(m_current->size)));
    QString text = formatSize(double(m_current->size));
    const QString path = m_current->path();
    const QStorageInfo storage(path);
    const bool wholeDisk = (!m_current->parent || m_current->parent->computer) && storage.rootPath() == path;
    if (wholeDisk) {
        const double used = double(storage.bytesTotal() - storage.bytesFree());
        text = tr("Used %1 of %2, free %3").arg(formatSize(used), formatSize(double(storage.bytesTotal())),
                                                formatSize(double(storage.bytesAvailable())));
        const double hidden = used - double(m_current->size);
        if (hidden > 1024.0 * 1024 * 1024)
            text += " · " + tr("not visible without root (snapshots, system): %1").arg(formatSize(hidden));
    }
    return text;
}

QVariantList Backend::disks() const {
    QVariantList list{QVariantMap{{"path", QString()}, {"label", tr("All disks")}},
                      QVariantMap{{"path", m_env.home}, {"label", tr("Home")}}};
    QStringList seen;
    for (const auto &m : readMounts()) {
        if (!m.source.startsWith("/dev/") || (m.point != "/" && !m.point.startsWith("/mnt/") && !m.point.startsWith("/run/media/")))
            continue;
        if (seen.contains(m.point)) continue;
        seen << m.point;
        const QStorageInfo storage(m.point);
        const QString name = m.point == "/" ? tr("System") : QFileInfo(m.point).fileName();
        list << QVariantMap{{"path", m.point}, {"disk", true}, {"name", name}, {"label", name},
                            {"free", tr("%1 free").arg(formatSize(double(storage.bytesAvailable())))},
                            {"used", 1.0 - double(storage.bytesFree()) / double(std::max<qint64>(storage.bytesTotal(), 1))}};
    }
    return list;
}

QVariantList Backend::suggestions() const {
    QVariantList list;
    for (const auto &s : m_suggestions) {
        QVariantList items;
        for (const auto &item : s.items)
            items << QVariantMap{{"path", item.path}, {"size", formatSize(double(item.size))}};
        list << QVariantMap{{"id", s.id}, {"title", s.title}, {"explanation", s.explanation},
                            {"size", formatSize(double(s.size))}, {"bytes", double(s.size)},
                            {"review", s.kind == Suggestion::Review}, {"caution", s.caution},
                            {"items", items}};
    }
    return list;
}

Node *Backend::find(const QString &path) const {
    Node *node = m_tree.get();
    if (!node) return nullptr;
    if (node->computer) {
        if (path.isEmpty()) return node;
        // The disk with the longest mount point holding the path.
        Node *disk = nullptr;
        for (const auto &child : node->children) {
            const QString &point = child->name;
            if ((path == point || point == "/" || path.startsWith(point + '/'))
                && (!disk || point.size() > disk->name.size()))
                disk = child.get();
        }
        if (!disk) return nullptr;
        node = disk;
    }
    if (path == node->name) return node;
    const QString prefix = node->name.endsWith('/') ? node->name : node->name + '/';
    if (!path.startsWith(prefix)) return nullptr;
    for (const QString &part : path.mid(prefix.size()).split('/', Qt::SkipEmptyParts)) {
        Node *next = nullptr;
        for (const auto &child : node->children)
            if (child->name == part) { next = child.get(); break; }
        if (!next) return nullptr;
        node = next;
    }
    return node;
}

void Backend::zoom(const QString &path) {
    Node *node = find(path);
    // A file cannot be opened, so show the folder that holds it.
    if (node && !node->dir) node = node->parent;
    if (!node || node == m_current) return;
    m_current = node;
    emit viewChanged();
}

void Backend::open(const QString &path) {
    if (m_busy) return;
    Node *node = find(path);
    // Folders on other disks are not part of this tree even if the path fits.
    if (node && node->path() == (path.isEmpty() ? node->name : path)) zoom(path);
    else scan(path);
}

void Backend::up() {
    if (!canGoUp()) return;
    m_current = m_current->parent;
    emit viewChanged();
}

static void count(const Node &node, qulonglong &files, qulonglong &folders) {
    for (const auto &child : node.children) {
        if (child->dir) { ++folders; count(*child, files, folders); }
        else ++files;
    }
}

QVariantMap Backend::properties(const QString &path) const {
    const QFileInfo info(path);
    if (!info.exists() && !info.isSymLink()) return {};
    const QLocale locale;
    QVariantList rows;
    auto row = [&](const QString &label, const QString &value) {
        if (!value.isEmpty()) rows << QVariantMap{{"label", label}, {"value", value}};
    };
    auto date = [&](const QDateTime &time) { return time.isValid() ? locale.toString(time, QLocale::ShortFormat) : QString(); };

    const QMimeType mime = QMimeDatabase().mimeTypeForFile(info);
    row(tr("What it is"), describePlace(path, m_env.home, m_games));
    row(tr("Type"), info.isSymLink() ? tr("Link") : info.isDir() ? tr("Folder") : mime.comment());
    row(tr("Link target"), info.isSymLink() ? info.symLinkTarget() : QString());
    qint64 newest = 0;
    if (const Node *node = find(path); node && node->path() == path) {
        row(tr("Takes on disk"), formatSize(double(node->size)));
        if (node->parent && node->parent->size)
            row(tr("Share of the folder above"), locale.toString(100.0 * double(node->size) / double(node->parent->size), 'f', 1) + " %");
        if (node->dir) {
            qulonglong files = 0, folders = 0;
            count(*node, files, folders);
            row(tr("Inside"), tr("files: %1, folders: %2").arg(locale.toString(files), locale.toString(folders)));
        }
        newest = node->mtime;
    }
    if (info.isFile() && !info.isSymLink()) row(tr("File length"), formatSize(double(info.size())));
    // A folder's own date ignores what changes deeper, so use the newest inside.
    row(tr("Changed"), date(info.isDir() && newest ? QDateTime::fromSecsSinceEpoch(newest) : info.lastModified()));
    row(tr("Created"), date(info.birthTime()));
    row(tr("Owner"), info.owner());

    const bool picture = info.isFile() && mime.name().startsWith("image/") && info.size() < 50 * 1024 * 1024;
    return {{"path", path}, {"name", info.fileName().isEmpty() ? path : info.fileName()}, {"rows", rows},
            {"picture", picture ? QUrl::fromLocalFile(path).toString() : QString()}};
}

bool Backend::removable(const QString &path) const {
    return !m_busy && canRemove(path, m_env.home, dataMounts());
}

bool Backend::trash(const QString &path) {
    if (!removable(path) || !QFile::moveToTrash(path)) {
        say(tr("Could not move to the trash: %1").arg(path));
        return false;
    }
    if (Node *node = find(path); node && node->parent) {
        for (Node *p = m_current; p; p = p->parent)
            if (p == node) m_current = node->parent;
        Node *view = m_current;
        m_current = nullptr;
        emit viewChanged();
        node->detach();
        m_current = view;
        emit viewChanged();
    }
    for (auto &s : m_suggestions)
        for (int i = s.items.size() - 1; i >= 0; --i)
            if (s.items[i].path == path || s.items[i].path.startsWith(path + '/')) {
                s.size -= std::min(s.size, s.items[i].size);
                s.items.removeAt(i);
            }
    m_suggestions.removeIf([](const Suggestion &s) { return s.items.isEmpty(); });
    emit suggestionsChanged();
    say(tr("Moved to the trash. Space is freed once the trash is emptied."));
    return true;
}

void Backend::clean(const QStringList &ids) {
    if (m_busy) return;
    QList<Suggestion> purges;
    QList<QStringList> commands;
    // Look again now: a program may have been started a moment ago.
    const auto running = runningPrograms();
    for (const auto &s : m_suggestions) {
        if (!ids.contains(s.id) || s.kind == Suggestion::Review) continue;
        if (const QString program = blockerFor(s, running); !program.isEmpty()) {
            checkRunning();
            say(tr("Close %1 first.").arg(program));
            return;
        }
        if (s.kind == Suggestion::Purge) purges << s;
        else commands << s.command;
    }
    if (purges.isEmpty() && commands.isEmpty()) return;
    m_busy = true;
    emit busyChanged();

    const QStringList roots = dataMounts();
    const QString home = m_env.home;
    auto *watcher = new QFutureWatcher<int>(this);
    connect(watcher, &QFutureWatcher<int>::finished, this, [this, watcher, commands] {
        const int failures = watcher->result();
        watcher->deleteLater();
        runCommands(batch(commands),
                    failures ? tr("Cleaned, but %1 entries could not be removed.").arg(failures) : QString());
    });
    watcher->setFuture(QtConcurrent::run([purges, roots, home] {
        int failures = 0;
        for (const auto &suggestion : purges)
            for (const auto &item : suggestion.items)
                failures += canRemove(item.path, home, roots) ? purgeContents(item.path) : 1;
        return failures;
    }));
}

// One after another; a failure is reported but does not stop the rest.
void Backend::runCommands(QList<QStringList> commands, const QString &problem) {
    if (commands.isEmpty()) {
        m_busy = false;
        emit busyChanged();
        rescan();
        say(problem.isEmpty() ? tr("Cleaned.") : problem);
        return;
    }
    const QStringList command = commands.takeFirst();
    auto *process = new QProcess(this);
    connect(process, &QProcess::finished, this, [this, process, commands, problem](int code, QProcess::ExitStatus) {
        const QString error = QString::fromUtf8(process->readAllStandardError()).trimmed();
        process->deleteLater();
        runCommands(commands, code == 0 ? problem : tr("The command did not finish: %1").arg(error));
    });
    connect(process, &QProcess::errorOccurred, this, [this, process, commands](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart) return;
        const QString text = process->errorString();
        process->deleteLater();
        runCommands(commands, text);
    });
    process->start(command.first(), command.mid(1));
}

void Backend::reveal(const QString &path) {
    const QFileInfo info(path);
    if (!QProcess::startDetached("xdg-open", {info.isDir() ? path : info.absolutePath()}))
        say(tr("Could not open the file manager."));
}

void Backend::copy(const QString &text) { QGuiApplication::clipboard()->setText(text); }

QString Backend::blockerFor(const Suggestion &suggestion, const QSet<QString> &running) const {
    QStringList paths;
    for (const auto &item : suggestion.items) paths << item.path;
    return blocker(suggestion.id, paths, running);
}

void Backend::checkRunning() {
    const auto running = runningPrograms();
    QVariantMap blocked;
    for (const auto &s : m_suggestions)
        if (const QString program = blockerFor(s, running); !program.isEmpty()) blocked.insert(s.id, program);
    if (blocked == m_blocked) return;
    m_blocked = blocked;
    emit blockedChanged();
}

QVariantList Backend::games() const {
    QList<Game> games = m_games;
    if (m_byAge)
        std::stable_sort(games.begin(), games.end(), [](const Game &a, const Game &b) { return a.lastPlayed < b.lastPlayed; });
    const QDate today = QDate::currentDate();
    QVariantList list;
    for (const auto &game : games) {
        QString played = tr("never played");
        if (game.lastPlayed > 0) {
            const QDate day = QDateTime::fromSecsSinceEpoch(game.lastPlayed).date();
            const qint64 days = day.daysTo(today);
            played = days <= 0 ? tr("played today")
                   : days < 60 ? tr("played %n days ago", "", int(days))
                               : tr("played %1").arg(QLocale().toString(day, QLocale::ShortFormat));
        }
        QString disk = tr("System");
        if (game.path.startsWith("/mnt/") || game.path.startsWith("/run/media/"))
            disk = game.path.section('/', 0, game.path.startsWith("/mnt/") ? 2 : 4).section('/', -1);
        list << QVariantMap{{"id", game.id}, {"name", game.name}, {"path", game.path},
                            {"size", formatSize(double(game.size))}, {"played", played}, {"disk", disk}};
    }
    return list;
}

QString Backend::gamesTotal() const {
    quint64 total = 0;
    for (const auto &game : m_games) total += game.size;
    return formatSize(double(total));
}

void Backend::setGamesByAge(bool byAge) {
    if (byAge == m_byAge) return;
    m_byAge = byAge;
    emit gamesChanged();
}

void Backend::uninstall(const QString &appId) {
    bool number = false;
    appId.toUInt(&number);
    if (!number || !QProcess::startDetached("xdg-open", {"steam://uninstall/" + appId}))
        say(tr("Could not start Steam."));
    else
        say(tr("Confirm the removal in the Steam window, then rescan."));
}

void Backend::say(const QString &text) {
    m_message = text;
    emit messageChanged();
}
