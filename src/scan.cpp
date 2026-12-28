#include "scan.h"

#include <QFile>
#include <algorithm>
#include <dirent.h>
#include <fcntl.h>
#include <set>
#include <sys/stat.h>
#include <unistd.h>

QString Node::path() const {
    if (!parent || parent->computer) return name;
    const QString base = parent->path();
    return base.endsWith('/') ? base + name : base + '/' + name;
}

void Node::detach() {
    if (!parent) return;
    for (Node *p = parent; p; p = p->parent) p->size -= std::min(p->size, size);
    auto &list = parent->children;
    list.erase(std::find_if(list.begin(), list.end(), [this](const auto &c) { return c.get() == this; }));
}

// mountinfo escapes spaces and other separators as three octal digits.
static QString unescape(const QByteArray &in) {
    QByteArray out;
    for (int i = 0; i < in.size(); ++i) {
        if (in[i] == '\\' && i + 3 < in.size()) {
            out += char(in.mid(i + 1, 3).toInt(nullptr, 8));
            i += 3;
        } else out += in[i];
    }
    return QFile::decodeName(out);
}

QList<Mount> readMounts(const QString &mountinfo) {
    QList<Mount> mounts;
    QFile file(mountinfo);
    if (!file.open(QIODevice::ReadOnly)) return mounts;
    for (const QByteArray &line : file.readAll().split('\n')) {
        const auto fields = line.split(' ');
        const int dash = fields.indexOf("-");
        if (dash < 5 || fields.size() < dash + 3) continue;
        mounts.append({unescape(fields[4]), unescape(fields[dash + 2]), unescape(fields[dash + 1])});
    }
    return mounts;
}

QSet<QString> foreignMounts(const QString &root, const QList<Mount> &mounts) {
    // The disk holding root is the longest mount point that contains it.
    Mount own;
    for (const auto &m : mounts) {
        const bool holds = m.point == "/" || root == m.point || root.startsWith(m.point + '/');
        if (holds && m.point.size() >= own.point.size()) own = m;
    }
    QSet<QString> skip;
    for (const auto &m : mounts) {
        if (m.point == root || m.point == "/") continue;
        // btrfs subvolumes of the same disk are part of it; anything else is not.
        if (m.source != own.source || m.fstype != "btrfs") skip.insert(m.point);
    }
    return skip;
}

namespace {
struct Walker {
    ScanStats &stats;
    const QSet<QString> &skip;
    std::set<std::pair<dev_t, ino_t>> seen;   // hard links and repeated folders count once

    void walk(int fd, const QString &path, Node *node, quint64 &total, qint64 &newest) {
        DIR *dir = fdopendir(fd);
        if (!dir) { close(fd); ++stats.unreadable; return; }
        while (dirent *entry = readdir(dir)) {
            if (stats.cancel) break;
            const char *raw = entry->d_name;
            if (!strcmp(raw, ".") || !strcmp(raw, "..")) continue;
            struct stat st;
            if (fstatat(dirfd(dir), raw, &st, AT_SYMLINK_NOFOLLOW) != 0) continue;
            const bool isDir = S_ISDIR(st.st_mode);
            const QString name = QFile::decodeName(raw);
            const QString full = path.endsWith('/') ? path + name : path + '/' + name;
            if (isDir && skip.contains(full)) continue;
            if ((isDir || st.st_nlink > 1) && !seen.insert({st.st_dev, st.st_ino}).second) continue;

            quint64 size = quint64(st.st_blocks) * 512;
            qint64 mtime = st.st_mtime;
            stats.bytes += size;
            Node *child = nullptr;
            if (node) {
                node->children.push_back(std::make_unique<Node>());
                child = node->children.back().get();
                child->name = name;
                child->dir = isDir;
                child->parent = node;
            }
            if (isDir) {
                const int sub = openat(dirfd(dir), raw, O_RDONLY | O_DIRECTORY | O_NOFOLLOW);
                if (sub < 0) ++stats.unreadable;
                else walk(sub, full, child, size, mtime);
            } else ++stats.files;
            if (child) { child->size = size; child->mtime = mtime; }
            total += size;
            newest = std::max(newest, mtime);
        }
        closedir(dir);
        if (node)
            std::sort(node->children.begin(), node->children.end(),
                      [](const auto &a, const auto &b) { return a->size > b->size; });
    }

    quint64 run(const QString &root, Node *node) {
        const int fd = open(QFile::encodeName(root).constData(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW);
        quint64 total = 0;
        qint64 newest = 0;
        if (fd < 0) { ++stats.unreadable; return 0; }
        walk(fd, root, node, total, newest);
        if (node) { node->size = total; node->mtime = newest; }
        return total;
    }
};
}

std::unique_ptr<Node> scanTree(const QString &root, ScanStats &stats, const QSet<QString> &skip) {
    auto node = std::make_unique<Node>();
    node->name = root;
    node->dir = true;
    Walker{stats, skip, {}}.run(root, node.get());
    return node;
}

quint64 diskUsage(const QString &path, ScanStats &stats) {
    const QSet<QString> none;
    return Walker{stats, none, {}}.run(path, nullptr);
}
