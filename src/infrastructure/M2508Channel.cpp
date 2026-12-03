#include "M2508Channel.h"
#include "ptzforwarder.h"

Q_DECLARE_METATYPE(M2508Turntable::Feedback)

M2508Channel::M2508Channel(QObject* parent)
    : QObject(parent)
{
    qRegisterMetaType<M2508Turntable::Feedback>();
    m_thread.setObjectName(QStringLiteral("M2508 network"));
}

M2508Channel::~M2508Channel()
{
    close();
}

void M2508Channel::startThread()
{
    const auto generation = ++m_generation;
    auto* turntable = m_turntable = new M2508Turntable;
    auto* forwarder = m_forwarder = new PtzForwarder(turntable);

    connect(turntable, &M2508Turntable::feedbackReceived, forwarder,
            [forwarder](const M2508Turntable::Feedback& feedback) {
        forwarder->publishAngles(feedback.pan, feedback.tilt);
    });
    connect(turntable, &M2508Turntable::feedbackReceived, this,
            [this, generation](const M2508Turntable::Feedback& feedback) {
        if (generation == m_generation) emit feedbackReceived(feedback);
    }, Qt::QueuedConnection);
    connect(turntable, &M2508Turntable::commandSent, this,
            [this, generation](const QString& type, const QByteArray& data) {
        if (generation == m_generation) emit commandSent(type, data);
    }, Qt::QueuedConnection);
    connect(turntable, &M2508Turntable::statusChanged, turntable,
            [this, turntable, generation](const QString& status) {
        const bool open = turntable->isOpen();
        QMetaObject::invokeMethod(this, [this, generation, status, open] {
            if (generation != m_generation) return;
            m_open = open;
            setStatus(status);
        }, Qt::QueuedConnection);
    });
    connect(forwarder, &PtzForwarder::angleServerStatusChanged, this, [this, generation](const QString& status) {
        if (generation == m_generation) setAngleServerStatus(status);
    }, Qt::QueuedConnection);

    connect(&m_thread, &QThread::finished, turntable, &QObject::deleteLater);
    turntable->moveToThread(&m_thread);
    m_thread.start();
}

void M2508Channel::open(const QString& host, quint16 port, bool forwardAngles, quint16 mockPort, quint8 address,
                       quint16 localPort, const QString& bindIp)
{
    if (m_turntable && (host != m_host || port != m_port || localPort != m_localPort || bindIp != m_bindIp))
        close();

    if (!m_turntable) startThread();
    m_host = host;
    m_bindIp = bindIp;
    m_port = port;
    m_localPort = localPort;
    auto* turntable = m_turntable;
    auto* forwarder = m_forwarder;
    const auto configuration = ++m_configuration;
    QMetaObject::invokeMethod(turntable, [this, turntable, forwarder, host, port, forwardAngles, mockPort, address, localPort, bindIp, configuration] {
        turntable->open(host, port, localPort, bindIp);
        if (forwardAngles && turntable->isOpen())
            forwarder->startAngleServer(turntable->localAddress(), mockPort, address);
        else
            forwarder->stopAngleServer();
        const quint16 listeningPort = forwarder->mockServerPort();
        const QString ip = listeningPort != 0 ? turntable->localAddress().toString() : QString();
        QMetaObject::invokeMethod(this, [this, ip, listeningPort, configuration] {
            if (configuration == m_configuration) setAngleServerEndpoint(ip, listeningPort);
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

void M2508Channel::close()
{
    if (!m_turntable) return;
    ++m_generation;
    ++m_configuration;
    auto* turntable = m_turntable;
    auto* forwarder = m_forwarder;
    m_turntable = nullptr;
    m_forwarder = nullptr;
    // 切换设备前释放端口，确保下一台设备可立即绑定同一个端口。
    QMetaObject::invokeMethod(turntable, [turntable, forwarder] {
        forwarder->stopAngleServer();
        turntable->close();
    }, Qt::BlockingQueuedConnection);
    m_thread.quit();
    m_thread.wait();
    m_open = false;
    setAngleServerEndpoint({}, 0);
    setStatus(tr("未连接"));
    setAngleServerStatus(tr("未连接"));
}

void M2508Channel::setStatus(const QString& status)
{
    if (m_status == status) return;
    m_status = status;
    emit statusChanged(status);
}

void M2508Channel::setAngleServerStatus(const QString& status)
{
    if (m_angleServerStatus == status) return;
    m_angleServerStatus = status;
    emit angleServerStatusChanged(status);
}

void M2508Channel::setAngleServerEndpoint(const QString& ip, quint16 port)
{
    if (m_angleServerIp == ip && m_angleServerPort == port) return;
    m_angleServerIp = ip;
    m_angleServerPort = port;
    emit angleServerIpChanged(ip);
}
