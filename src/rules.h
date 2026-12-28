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
    bool caution = false;        // worth a look even though it can be cleaned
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
    QString systemRoot;          // empty outside tests
};

// Steam's own folders: the usual one, the distribution's, Flatpak's and Snap's.
QStringList steamRoots(const QString &home);
// The "1. org.example.Platform 23.08 r" rows of Flatpak's removal table, as id//branch.
QStringList flatpakRefs(const QString &output);
// Downloaded packages kept by apt, dnf and zypper, looked for under systemRoot.
QList<Suggestion> packageCaches(const QString &systemRoot, ScanStats &stats);

// Sizes from the output of "pacman -Qi", with the package name as the path.
QList<Item> packageSizes(const QString &output);
// Joins the commands that ask for the password into one, so it is asked once.
QList<QStringList> batch(const QList<QStringList> &commands);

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
