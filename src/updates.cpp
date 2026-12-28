#include "updates.h"

#include <QCoreApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QProcess>
#include <QSettings>
#include <QUrl>
#include <QVersionNumber>

Updates::Updates(QObject *parent) : QObject(parent) {
    m_enabled = QSettings("prostor", "prostor").value("checkUpdates", true).toBool();
}

void Updates::setEnabled(bool enabled) {
    if (enabled == m_enabled) return;
    m_enabled = enabled;
    QSettings("prostor", "prostor").setValue("checkUpdates", enabled);
    emit changed();
    if (enabled) check();
}

QString Updates::newer(const QByteArray &answer, const QString &current) {
    QString tag = QJsonDocument::fromJson(answer).object().value("tag_name").toString();
    if (tag.startsWith('v')) tag.remove(0, 1);
    const auto version = QVersionNumber::fromString(tag);
    return !version.isNull() && version > QVersionNumber::fromString(current) ? version.toString() : QString();
}

void Updates::check() {
    if (!m_enabled) return;
    QNetworkRequest request(QUrl("https://api.github.com/repos/OralUtka/prostor/releases/latest"));
    request.setRawHeader("User-Agent", "prostor");
    request.setTransferTimeout(10000);
    QNetworkReply *reply = m_network.get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        // No network is not worth a message; the next start asks again.
        if (reply->error() == QNetworkReply::NoError) {
            m_latest = newer(reply->readAll(), QCoreApplication::applicationVersion());
            emit changed();
        }
        reply->deleteLater();
    });
}

void Updates::open() const {
    QProcess::startDetached("xdg-open", {"https://github.com/OralUtka/prostor/releases/latest"});
}
