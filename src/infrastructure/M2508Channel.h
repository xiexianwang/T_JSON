#ifndef M2508CHANNEL_H
#define M2508CHANNEL_H

#include "M2508Turntable.h"
#include <QThread>

class PtzForwarder;

// 主线程接口。socket、定时器与协议转发由同一个工作线程拥有。
class M2508Channel : public QObject
{
    Q_OBJECT
public:
    explicit M2508Channel(QObject* parent = nullptr);
    ~M2508Channel() override;

    void open(const QString& host, quint16 port, bool forwardAngles, quint16 mockPort, quint8 address,
              quint16 localPort = M2508Turntable::feedbackPort, const QString& bindIp = {});
    void close();
    bool isOpen() const { return m_open; }
    QString status() const { return m_status; }
    QString angleServerStatus() const { return m_angleServerStatus; }
    QString angleServerIp() const { return m_angleServerIp; }
    quint16 angleServerPort() const { return m_angleServerPort; }

    template<typename Method, typename... Args>
    void send(Method method, Args... args)
    {
        auto* turntable = m_turntable;
        if (!turntable) return;
        QMetaObject::invokeMethod(turntable, [turntable, method, args...] {
            (turntable->*method)(args...);
        }, Qt::QueuedConnection);
    }

signals:
    void feedbackReceived(const M2508Turntable::Feedback& feedback);
    void commandSent(const QString& type, const QByteArray& data);
    void statusChanged(const QString& status);
    void angleServerStatusChanged(const QString& status);
    void angleServerIpChanged(const QString& ip);

private:
    void startThread();
    void setStatus(const QString& status);
    void setAngleServerStatus(const QString& status);
    void setAngleServerEndpoint(const QString& ip, quint16 port);

    QThread m_thread;
    M2508Turntable* m_turntable = nullptr;
    PtzForwarder* m_forwarder = nullptr;
    quint64 m_generation = 0;
    quint64 m_configuration = 0;
    QString m_host;
    QString m_bindIp;
    quint16 m_port = 0;
    quint16 m_localPort = 0;
    bool m_open = false;
    QString m_status = tr("未连接");
    QString m_angleServerStatus = tr("未连接");
    QString m_angleServerIp;
    quint16 m_angleServerPort = 0;
};

#endif
