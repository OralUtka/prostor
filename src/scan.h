#pragma once

#include <QSet>
#include <QString>
#include <atomic>
#include <memory>
#include <vector>

struct Node {
    QString name;               // the root node holds its full path
    quint64 size = 0;           // bytes actually allocated on disk
    qint64 mtime = 0;           // newest change anywhere inside
    bool dir = false;
    bool computer = false;       // the made-up top level holding every disk
    QString label;               // shown instead of the name, for disks
    Node *parent = nullptr;
    std::vector<std::unique_ptr<Node>> children;   // largest first

    QString path() const;
    void detach();              // drop from the tree and shrink the parents
};

struct ScanStats {
    std::atomic<quint64> files{0}, bytes{0}, unreadable{0};
    std::atomic<bool> cancel{false};
};

struct Mount { QString point, source, fstype; };
QList<Mount> readMounts(const QString &mountinfo = "/proc/self/mountinfo");

// Mount points under root that belong to some other disk, so are not counted.
QSet<QString> foreignMounts(const QString &root, const QList<Mount> &mounts);

std::unique_ptr<Node> scanTree(const QString &root, ScanStats &stats, const QSet<QString> &skip = {});
quint64 diskUsage(const QString &path, ScanStats &stats);
