#ifndef MOTORFIRMWAREUPDATER_H
#define MOTORFIRMWAREUPDATER_H

#include <QObject>
#include <QTcpSocket>
#include <QTimer>

// ota_host.py 协议：单包等待确认，不重传（DATA 无偏移，重传会重复写入）。
class MotorFirmwareUpdater : public QObject
{
    Q_OBJECT
public:
    explicit MotorFirmwareUpdater(QObject* parent = nullptr);
    static bool validatePackage(const QByteArray& package, QString* error);
    void start(const QString& ip, quint16 port, const QByteArray& package);
    void stop();
    bool isRunning() const { return m_running; }
signals:
    void progressChanged(int percent, const QString& message);
    void finished(bool success, const QString& message);
private:
    void sendPacket(quint8 subcommand, const QByteArray& data = {});
    void readReplies();
    void complete(bool success, const QString& message);
    QTcpSocket m_socket;
    QTimer m_timeout;
    QByteArray m_package;
    QByteArray m_buffer;
    qsizetype m_offset = 0;
    qsizetype m_pendingSize = 0;
    quint8 m_subcommand = 0;
    bool m_running = false;
};

#endif
