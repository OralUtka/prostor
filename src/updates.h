#pragma once

#include <QNetworkAccessManager>
#include <QObject>

// Asks GitHub once per start whether a newer release exists. It only tells;
// nothing is downloaded, and it can be switched off.
class Updates : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString latest READ latest NOTIFY changed)
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY changed)

public:
    explicit Updates(QObject *parent = nullptr);

    QString latest() const { return m_enabled ? m_latest : QString(); }
    bool enabled() const { return m_enabled; }
    void setEnabled(bool enabled);
    void check();
    Q_INVOKABLE void open() const;

    // The version in GitHub's answer if it is newer than current, else empty.
    static QString newer(const QByteArray &answer, const QString &current);

signals:
    void changed();

private:
    QNetworkAccessManager m_network;
    QString m_latest;
    bool m_enabled = true;
};
