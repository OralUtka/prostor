#pragma once

#include <QDateTime>
#include <QFutureWatcher>
#include <QObject>
#include <QVariant>

struct DiskFacts {
    QString device, model, kind;          // kind: HDD, SSD or NVMe
    QStringList mounts;
    bool smart = false;                   // whether the disk told us anything
    bool failing = false;                 // the disk's own verdict
    double celsius = 0;
    qint64 hours = 0;
    qint64 reallocated = 0, pending = 0, uncorrected = 0, cableErrors = 0;
    qint64 filesystemErrors = 0;
    qint64 lastLinkError = 0;             // time of the newest kernel complaint
};

struct Verdict {
    enum Level { Fine, Attention, Bad, Unknown };
    Level level = Fine;
    QStringList notes;
};

// Judges a disk; kept apart from the reading so it can be tested.
Verdict assess(const DiskFacts &disk, qint64 now);
// Time of the newest kernel error per disk, from "journalctl -o short-unix".
// Names like sda and port numbers change between boots, so each boot's own
// identification lines say which model they meant. NVMe keeps its device name.
QHash<QString, qint64> linkErrors(const QString &log);
// Reads everything without root: UDisks, sysfs and the journal.
QList<DiskFacts> readDisks();

class Health : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList disks READ disks NOTIFY changed)
    Q_PROPERTY(QVariantMap levels READ levels NOTIFY changed)
    Q_PROPERTY(int worst READ worst NOTIFY changed)

public:
    explicit Health(QObject *parent = nullptr);
    ~Health() override { m_reading.waitForFinished(); }

    QVariantList disks() const;
    QVariantMap levels() const;           // mount point to verdict level
    int worst() const;
    Q_INVOKABLE void refresh();

signals:
    void changed();

private:
    QList<DiskFacts> m_disks;
    QFutureWatcher<QList<DiskFacts>> m_reading;
};
