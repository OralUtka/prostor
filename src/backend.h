#pragma once

#include <QFutureWatcher>
#include <QObject>
#include <QTimer>
#include <QVariant>
#include <memory>
#include "rules.h"

struct ScanResult {
    std::shared_ptr<Node> tree;
    QList<Suggestion> suggestions;
    QList<Game> games;
};

class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QString progress READ progress NOTIFY progressChanged)
    Q_PROPERTY(QString location READ location NOTIFY viewChanged)
    Q_PROPERTY(QString summary READ summary NOTIFY viewChanged)
    Q_PROPERTY(QVariantList crumbs READ crumbs NOTIFY viewChanged)
    Q_PROPERTY(QString safeTotal READ safeTotal NOTIFY suggestionsChanged)
    Q_PROPERTY(bool canGoUp READ canGoUp NOTIFY viewChanged)
    Q_PROPERTY(QVariantList disks READ disks NOTIFY viewChanged)
    Q_PROPERTY(QVariantList suggestions READ suggestions NOTIFY suggestionsChanged)
    Q_PROPERTY(QVariantList games READ games NOTIFY gamesChanged)
    Q_PROPERTY(QString gamesTotal READ gamesTotal NOTIFY gamesChanged)
    Q_PROPERTY(bool gamesByAge READ gamesByAge WRITE setGamesByAge NOTIFY gamesChanged)
    Q_PROPERTY(QVariantMap blocked READ blocked NOTIFY blockedChanged)
    Q_PROPERTY(QString message READ message NOTIFY messageChanged)

public:
    explicit Backend(QObject *parent = nullptr, const Environment &env = {});
    ~Backend() override;

    bool busy() const { return m_busy; }
    QString progress() const;
    QString location() const;
    QString summary() const;
    QVariantList crumbs() const;
    QString safeTotal() const;
    bool canGoUp() const { return m_current && m_current->parent; }
    QVariantList disks() const;
    QVariantList suggestions() const;
    QString message() const { return m_message; }
    QVariantList games() const;
    QString gamesTotal() const;
    bool gamesByAge() const { return m_byAge; }
    void setGamesByAge(bool byAge);
    QVariantMap blocked() const { return m_blocked; }
    const Node *current() const { return m_current; }

    Q_INVOKABLE QString formatSize(double bytes) const;
    Q_INVOKABLE void scan(const QString &path);
    Q_INVOKABLE void rescan() { scan(m_root); }
    Q_INVOKABLE void stop() { if (m_stats) m_stats->cancel = true; }
    Q_INVOKABLE void zoom(const QString &path);
    // Zooms there if already scanned, scans otherwise. Empty means all disks.
    Q_INVOKABLE void open(const QString &path);
    Q_INVOKABLE void up();
    Q_INVOKABLE QVariantMap properties(const QString &path) const;
    Q_INVOKABLE bool removable(const QString &path) const;
    Q_INVOKABLE bool trash(const QString &path);
    Q_INVOKABLE void clean(const QStringList &ids);
    Q_INVOKABLE void reveal(const QString &path);
    Q_INVOKABLE void copy(const QString &text);
    // Hands over to Steam, which asks for confirmation itself.
    Q_INVOKABLE void uninstall(const QString &appId);

signals:
    void busyChanged();
    void progressChanged();
    void viewChanged();
    void suggestionsChanged();
    void messageChanged();
    void gamesChanged();
    void blockedChanged();

private:
    Node *find(const QString &path) const;
    QStringList dataMounts() const;
    void say(const QString &text);
    void checkRunning();
    void runCommands(QList<QStringList> commands, const QString &problem);
    QString blockerFor(const Suggestion &suggestion, const QSet<QString> &running) const;

    Environment m_env;
    QString m_root, m_message;
    std::shared_ptr<Node> m_tree;
    Node *m_current = nullptr;
    QList<Suggestion> m_suggestions;
    std::shared_ptr<ScanStats> m_stats;
    QFutureWatcher<ScanResult> m_scan;
    QTimer m_tick;
    bool m_busy = false;
    QList<Game> m_games;
    bool m_byAge = false;
    QVariantMap m_blocked;
    QTimer m_watchPrograms;
};
