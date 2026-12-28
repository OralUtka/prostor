#pragma once

#include <QCoreApplication>
#include <QList>
#include <QStringList>
#include "scan.h"

struct Item { QString path; quint64 size = 0; };

struct Suggestion {
    // Purge deletes what is inside the listed folders, Command runs a system
    // tool, Review only offers to move single items to the trash.
    enum Kind { Purge, Command, Review };
    Kind kind = Review;
    QString id, title, explanation;
    quint64 size = 0;
    QList<Item> items;
    QStringList command;
};

struct Game {
    QString id, name, path;
    quint64 size = 0;
    qint64 lastPlayed = 0;       // zero when never started
};

// Games of every reachable Steam library, without Proton and the runtimes.
QList<Game> steamGames(const QString &home);
// Names of the running processes, as the kernel reports them.
QSet<QString> runningPrograms(const QString &proc = "/proc");
// The program that must be closed before cleaning this suggestion, or empty.
QString blocker(const QString &suggestionId, const QStringList &paths, const QSet<QString> &running);

// What a well-known place is, in plain words, or empty.
QString describePlace(const QString &path, const QString &home, const QList<Game> &games);

struct Environment {
    QString home;
    QStringList dataMounts;      // other disks, for their trash folders
    bool system = true;          // also look at package cache and logs
    qint64 now = 0;
};

class Rules {
    Q_DECLARE_TR_FUNCTIONS(Rules)
public:
    static QList<Suggestion> fixed(const Environment &env, ScanStats &stats);
    static QList<Suggestion> fromTree(const Node &root, const Environment &env);
};

// The one gate every deletion passes: true only for things inside the home
// folder or a data disk, never those folders themselves or vital ones.
bool canRemove(const QString &path, const QString &home, const QStringList &dataMounts);
// Deletes what is inside a folder without following symlinks. Returns failures.
int purgeContents(const QString &directory);
