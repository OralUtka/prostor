#include "health.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QProcess>
#include <QRegularExpression>
#include <QtConcurrent>

Verdict assess(const DiskFacts &disk, qint64 now) {
    Verdict v;
    auto note = [&](Verdict::Level level, const QString &text) {
        v.level = std::max(v.level, level);
        v.notes << text;
    };
    if (disk.failing)
        note(Verdict::Bad, Health::tr("The disk reports that it is failing. Copy what matters off it now."));
    if (disk.pending > 0)
        note(Verdict::Bad, Health::tr("Sectors that cannot be read right now: %1. Back up the files on this disk.").arg(disk.pending));
    if (disk.reallocated > 0)
        note(Verdict::Attention, Health::tr("Damaged sectors replaced by spares: %1. If the number grows, replace the disk.").arg(disk.reallocated));
    if (disk.filesystemErrors > 0)
        note(Verdict::Attention, Health::tr("The file system has recorded errors: %1. It needs a check.").arg(disk.filesystemErrors));
    if (disk.lastLinkError > 0) {
        const QString day = QLocale().toString(QDateTime::fromSecsSinceEpoch(disk.lastLinkError).date(), QLocale::ShortFormat);
        if (now - disk.lastLinkError < 3 * 86400)
            note(Verdict::Attention, Health::tr("Connection or read errors on %1. Check the cable and power.").arg(day));
        else
            note(Verdict::Fine, Health::tr("Last connection or read errors: %1. None in the past three days.").arg(day));
    }
    const double limit = disk.kind == "HDD" ? 50 : disk.kind == "NVMe" ? 75 : 65;
    if (disk.celsius > limit)
        note(Verdict::Attention, Health::tr("Running hot. Check the airflow in the case."));
    if (disk.uncorrected > 0)
        note(Verdict::Fine, Health::tr("Read errors it could not correct, over its whole life: %1.").arg(disk.uncorrected));
    if (disk.cableErrors > 0)
        note(Verdict::Fine, Health::tr("Transfer errors over its whole life, usually the cable: %1.").arg(disk.cableErrors));
    if (disk.kind == "HDD" && disk.hours > 40000)
        note(Verdict::Fine, Health::tr("An old disk. Keep a second copy of anything you cannot lose."));
    if (!disk.smart && v.level == Verdict::Fine) {
        v.level = Verdict::Unknown;
        v.notes.prepend(Health::tr("The disk does not report its health."));
    }
    return v;
}

QHash<QString, qint64> linkErrors(const QString &log) {
    static const QRegularExpression identified(R"(\b(ata\d+)\.\d+: ATA-\d+: ([^,]+),)");
    static const QRegularExpression scsi(R"(\bscsi (\d+:\d+:\d+:\d+): Direct-Access\s+ATA\s+(.{1,16}))");
    static const QRegularExpression attached(R"(\bsd (\d+:\d+:\d+:\d+): \[(sd[a-z]+)\] Attached)");
    static const QRegularExpression block(R"(I/O error, dev (sd[a-z]+|nvme\d+n\d+))");
    static const QRegularExpression reset(R"(\b(ata\d+)(?:\.\d+)?: (?:hard resetting link|SError))");
    QHash<QString, QString> ports, hosts, names;
    QHash<QString, qint64> last;
    for (const QString &line : log.split('\n')) {
        if (line.startsWith("-- Boot")) { ports.clear(); hosts.clear(); names.clear(); continue; }
        const qint64 time = qint64(line.section(' ', 0, 0).toDouble());
        if (time <= 0) continue;
        if (const auto m = identified.match(line); m.hasMatch()) { ports[m.captured(1)] = m.captured(2).trimmed(); continue; }
        if (const auto m = scsi.match(line); m.hasMatch()) {
            // This line cuts the model to 16 characters; the ATA one has it whole.
            const QString shortened = m.captured(2).trimmed();
            hosts[m.captured(1)] = shortened;
            for (const QString &model : std::as_const(ports))
                if (model.startsWith(shortened)) hosts[m.captured(1)] = model;
            continue;
        }
        if (const auto m = attached.match(line); m.hasMatch()) { names[m.captured(2)] = hosts.value(m.captured(1)); continue; }
        QString disk = block.match(line).captured(1);
        if (!disk.startsWith("nvme")) disk = names.value(disk);
        if (disk.isEmpty()) disk = ports.value(reset.match(line).captured(1));
        if (!disk.isEmpty()) last[disk] = std::max(last.value(disk), time);
    }
    return last;
}

static QByteArray output(const QString &program, const QStringList &arguments) {
    QProcess process;
    auto environment = QProcessEnvironment::systemEnvironment();
    environment.insert("LC_ALL", "C");
    process.setProcessEnvironment(environment);
    process.start(program, arguments);
    if (!process.waitForFinished(20000)) return {};
    return process.readAllStandardOutput();
}

static QString readText(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()).trimmed() : QString();
}

// Every partition and volume on a disk: its kernel names and mount points.
static void collect(const QJsonObject &node, QStringList &names, QStringList &mounts) {
    names << node.value("kname").toString();
    for (const auto &value : node.value("mountpoints").toArray()) {
        const QString point = value.toString();
        if (point == "/" || point.startsWith("/mnt/") || point.startsWith("/run/media/")) mounts << point;
    }
    for (const auto &child : node.value("children").toArray()) collect(child.toObject(), names, mounts);
}

// The value of "Key:   value" inside one block of "udisksctl dump".
static QString field(const QString &section, const QString &key) {
    const QRegularExpression line("^\\s+" + key + ":[ \\t]+(.*)$", QRegularExpression::MultilineOption);
    return line.match(section).captured(1).trimmed();
}

QList<DiskFacts> readDisks() {
    // UDisks prints one block per object, separated by empty lines.
    QHash<QString, QString> objects;
    for (const QString &section : QString::fromUtf8(output("udisksctl", {"dump"})).split("\n\n"))
        objects.insert(section.trimmed().section('\n', 0, 0).chopped(1), section);

    const auto tree = QJsonDocument::fromJson(output("lsblk", {"-J", "-o", "NAME,KNAME,TYPE,MOUNTPOINTS"}))
                          .object().value("blockdevices").toArray();
    QList<DiskFacts> disks;
    QHash<QString, QStringList> parts;

    for (const auto &value : tree) {
        const QJsonObject object = value.toObject();
        const QString name = object.value("kname").toString();
        if (object.value("type").toString() != "disk" || name.startsWith("zram")) continue;
        DiskFacts disk;
        disk.device = name;
        collect(object, parts[name], disk.mounts);

        disk.kind = name.startsWith("nvme") ? "NVMe"
                  : readText("/sys/block/" + name + "/queue/rotational") == "1" ? "HDD" : "SSD";

        const QString block = objects.value("/org/freedesktop/UDisks2/block_devices/" + name);
        QString drive = field(block, "Drive");
        drive.remove('\'');
        const QString info = objects.value(drive);
        disk.model = field(info, "Model");
        const double kelvin = field(info, "SmartTemperature").toDouble();
        if (kelvin > 0) disk.celsius = kelvin - 273;
        if (disk.kind == "NVMe") {
            disk.smart = !field(info, "SmartUpdated").isEmpty();
            disk.failing = !field(info, "SmartCriticalWarning").isEmpty();
            disk.hours = field(info, "SmartPowerOnHours").toLongLong();
        } else if (field(info, "SmartSupported") == "true") {
            disk.smart = true;
            disk.failing = field(info, "SmartFailing") == "true" || field(info, "SmartNumAttributesFailing").toInt() > 0;
            disk.hours = field(info, "SmartPowerOnSeconds").toLongLong() / 3600;
            disk.reallocated = std::max(0LL, field(info, "SmartNumBadSectors").toLongLong());
            const auto reply = QJsonDocument::fromJson(output("busctl",
                {"call", "org.freedesktop.UDisks2", drive, "org.freedesktop.UDisks2.Drive.Ata",
                 "SmartGetAttributes", "a{sv}", "0", "--json=short"})).object();
            // Each row is: id, name, flags, value, worst, threshold, raw reading, unit.
            for (const auto &entry : reply.value("data").toArray().first().toArray()) {
                const auto row = entry.toArray();
                const int id = row.at(0).toInt();
                const qint64 raw = row.at(6).toInteger();
                if (id == 5) disk.reallocated = raw;
                if (id == 197) disk.pending = raw;
                if (id == 187) disk.uncorrected = raw;
                if (id == 199) disk.cableErrors = raw;
            }
        }
        disks << disk;
    }

    // Boot markers come through only without -q.
    const auto errors = linkErrors(QString::fromUtf8(output("journalctl",
        {"_TRANSPORT=kernel", "--since", "-90days", "--no-pager", "-o", "short-unix", "-g",
         "I/O error, dev|hard resetting link|SError|ATA-[0-9]+:|Direct-Access +ATA|Attached SCSI disk"})));

    const QStringList btrfs = QDir("/sys/fs/btrfs").entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (auto &disk : disks) {
        disk.lastLinkError = errors.value(disk.kind == "NVMe" ? disk.device : disk.model);
        for (const QString &part : parts.value(disk.device))
            disk.filesystemErrors += readText("/sys/fs/ext4/" + part + "/errors_count").toLongLong();
        for (const QString &id : btrfs) {
            const QString base = "/sys/fs/btrfs/" + id;
            const auto devices = QDir(base + "/devices").entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::System);
            if (std::none_of(devices.begin(), devices.end(), [&](const QString &d) { return parts.value(disk.device).contains(d); }))
                continue;
            for (const QString &info : QDir(base + "/devinfo").entryList(QDir::Dirs | QDir::NoDotAndDotDot))
                for (const QString &line : readText(base + "/devinfo/" + info + "/error_stats").split('\n'))
                    disk.filesystemErrors += line.section(' ', 1, 1).toLongLong();
        }
    }
    return disks;
}

Health::Health(QObject *parent) : QObject(parent) {
    connect(&m_reading, &QFutureWatcher<QList<DiskFacts>>::finished, this, [this] {
        m_disks = m_reading.result();
        emit changed();
    });
}

void Health::refresh() {
    if (!m_reading.isRunning()) m_reading.setFuture(QtConcurrent::run(readDisks));
}

QVariantList Health::disks() const {
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    QVariantList list;
    for (const auto &disk : m_disks) {
        const Verdict v = assess(disk, now);
        QStringList facts{disk.kind};
        if (disk.celsius > 0) facts << tr("%1 °C").arg(qRound(disk.celsius));
        if (disk.hours > 0) facts << tr("powered on for %1 h").arg(QLocale().toString(disk.hours));
        QStringList places;
        for (const QString &point : disk.mounts)
            places << (point == "/" ? tr("System") : QFileInfo(point).fileName());
        list << QVariantMap{{"name", places.isEmpty() ? disk.device : places.join(", ")},
                            {"model", disk.model}, {"facts", facts.join(" · ")},
                            {"level", int(v.level)}, {"notes", v.notes}};
    }
    return list;
}

QVariantMap Health::levels() const {
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    QVariantMap levels;
    for (const auto &disk : m_disks)
        for (const QString &point : disk.mounts) levels.insert(point, int(assess(disk, now).level));
    return levels;
}

int Health::worst() const {
    int worst = 0;
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    for (const auto &disk : m_disks) {
        const auto level = assess(disk, now).level;
        if (level != Verdict::Unknown) worst = std::max(worst, int(level));
    }
    return worst;
}
