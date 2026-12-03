#ifndef PTZFORWARDER_H
#define PTZFORWARDER_H

#include <QObject>
#include <QTcpSocket>
#include <QTcpServer>
#include <QList>
#include <QByteArray>
#include <QTimer>

class PtzForwarder : public QObject
{
    Q_OBJECT
public:
    explicit PtzForwarder(QObject *parent = nullptr);
    ~PtzForwarder();

    void start(const QString& ptzIp, quint16 ptzPort, quint16 mockServerPort);
    void startAngleServer(const QHostAddress& localIp, quint16 port, quint8 address);
    void stopAngleServer();
    void publishAngles(double pan, double tilt);
    quint16 mockServerPort() const { return m_mockServer->serverPort(); }
    QString angleServerStatus() const { return m_angleServerStatus; }
    void setOffsets(double panOffset, double tiltOffset);
    void flushZeroPosition();
    void stop();

signals:
    void ptzAnglesUpdated(double pan, double tilt);
    void angleServerStatusChanged(const QString& status);

private slots:
    void onPtzReadyRead();
    void onNewMockConnection();
    void onMockClientDisconnected();
    void onPtzDisconnected();
    void reconnectPtz();

private:
    void parsePelcoD(const QByteArray& data);
    void broadcast(const QByteArray& data);
    void setAngleServerStatus(const QString& status);
    void updateAngleServerStatus();

    QTcpSocket* m_ptzClient;
    QTcpServer* m_mockServer;
    QList<QTcpSocket*> m_mockClients;
    QByteArray m_buffer;

    QString m_ptzIp;
    quint16 m_ptzPort = 0;
    QTimer m_reconnectTimer;
    bool m_angleOnly = false;
    quint8 m_angleAddress = 1;
    QString m_angleServerStatus = tr("未连接");
    double m_panOffset = 0.0;
    double m_tiltOffset = 0.0;
};

#endif // PTZFORWARDER_H
