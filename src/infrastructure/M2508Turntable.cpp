#include "M2508Turntable.h"

#include <QNetworkDatagram>
#include <QNetworkProxy>
#include <QNetworkInterface>
#include <QtMath>
#include <cmath>

namespace {
void writeScaled(QByteArray& data, qsizetype offset, double value, double minimum, double maximum)
{
    const quint32 bits = static_cast<quint32>(qRound(qBound(minimum, value, maximum) * 10000.0));
    for (int byte = 0; byte < 3; ++byte)
        data[offset + byte] = static_cast<char>((bits >> (8 * byte)) & 0xFF);
}

void writeSigned(QByteArray& data, qsizetype offset, double value)
{
    writeScaled(data, offset, value, M2508Turntable::signedMinimum, M2508Turntable::signedMaximum);
}

int readSigned(const QByteArray& data, qsizetype offset, int width)
{
    int bits = 0;
    for (int byte = 0; byte < width; ++byte)
        bits |= static_cast<quint8>(data[offset + byte]) << (8 * byte);
    const int sign = 1 << (8 * width - 1);
    return (bits ^ sign) - sign;
}
}

M2508Turntable::M2508Turntable(QObject* parent)
    : QObject(parent), m_socket(this), m_feedbackTimeout(this)
{
    connect(&m_socket, &QUdpSocket::readyRead, this, &M2508Turntable::readFeedback);
    m_feedbackTimeout.setSingleShot(true);
    m_feedbackTimeout.setInterval(1500);
    connect(&m_feedbackTimeout, &QTimer::timeout, this, [this] {
        setStatus(tr("未连接：角度反馈超时"));
    });
}

QHostAddress M2508Turntable::localAddressFor(const QHostAddress& boardAddress, quint16 port)
{
    if (boardAddress.protocol() != QAbstractSocket::IPv4Protocol || boardAddress == QHostAddress::AnyIPv4 ||
        boardAddress.isMulticast() || boardAddress == QHostAddress::Broadcast || port == 0)
        return {};

    QList<QHostAddress> wiredCandidates;
    int bestPrefix = 0;
    for (const auto& nic : QNetworkInterface::allInterfaces()) {
        if (nic.type() != QNetworkInterface::Ethernet ||
            !nic.flags().testFlag(QNetworkInterface::IsUp) || !nic.flags().testFlag(QNetworkInterface::IsRunning))
            continue;
        for (const auto& entry : nic.addressEntries()) {
            const int prefix = entry.prefixLength();
            if (entry.ip().protocol() != QAbstractSocket::IPv4Protocol || prefix <= 0 || prefix < bestPrefix ||
                !boardAddress.isInSubnet(entry.ip(), prefix))
                continue;
            if (prefix > bestPrefix) wiredCandidates.clear();
            bestPrefix = prefix;
            wiredCandidates.append(entry.ip());
        }
    }
    if (wiredCandidates.size() == 1) return wiredCandidates.first();

    // UDP connect 只查询系统路由。实际收发仍使用绑定到反馈端口的 socket。
    QUdpSocket route;
    route.setProxy(QNetworkProxy::NoProxy);
    route.connectToHost(boardAddress, port);
    const auto routedIp = route.state() == QAbstractSocket::ConnectedState &&
        route.localAddress() != QHostAddress::AnyIPv4 ? route.localAddress() : QHostAddress();
    if (wiredCandidates.isEmpty() || wiredCandidates.contains(routedIp)) return routedIp;
    return wiredCandidates.first();
}

void M2508Turntable::open(const QString& host, quint16 port, quint16 localPort, const QString& bindIp)
{
    const QHostAddress address(host);
    if (address.protocol() != QAbstractSocket::IPv4Protocol || address == QHostAddress::AnyIPv4 ||
        address.isMulticast() || address == QHostAddress::Broadcast || port == 0 || localPort == 0) {
        close();
        setStatus(tr("未连接：M2508 地址或端口无效"));
        return;
    }

    const QHostAddress localAddress = bindIp.isEmpty() ? localAddressFor(address, port) : QHostAddress(bindIp);
    if (isOpen() && m_host == address && m_port == port &&
        m_socket.localAddress() == localAddress && m_socket.localPort() == localPort)
        return;

    close();
    if (localAddress.protocol() != QAbstractSocket::IPv4Protocol || localAddress == QHostAddress::AnyIPv4 ||
        localAddress.isMulticast() || localAddress == QHostAddress::Broadcast) {
        setStatus(bindIp.isEmpty() ? tr("未连接：无法确定本机 IP")
                                   : tr("未连接：指定的本机 IP 无效"));
        return;
    }
    if (!m_socket.bind(localAddress, localPort, QAbstractSocket::DontShareAddress)) {
        setStatus(tr("未连接：无法绑定 %1:%2（%3）").arg(localAddress.toString()).arg(localPort).arg(m_socket.errorString()));
        return;
    }
    m_host = address;
    m_port = port;
    handshake();
}

void M2508Turntable::close()
{
    m_feedbackTimeout.stop();
    if (m_socket.state() == QAbstractSocket::BoundState) {
        if (m_moving) stop();
        m_socket.close();
    }
    m_moving = false;
    setStatus(tr("未连接"));
}

void M2508Turntable::setStatus(const QString& message)
{
    if (m_status == message) return;
    m_status = message;
    emit statusChanged(m_status);
}

QByteArray M2508Turntable::frame(Command command, qsizetype size)
{
    QByteArray data(size, '\0');
    data[0] = 0x5A;
    data[1] = static_cast<char>(command);
    data[size - 1] = static_cast<char>(0xA5);
    return data;
}

bool M2508Turntable::send(const QByteArray& data)
{
    if (!isOpen()) return false;
    if (m_socket.writeDatagram(data, m_host, m_port) != data.size()) {
        setStatus(tr("未连接：发送失败（%1）").arg(m_socket.errorString()));
        return false;
    }
    emit commandSent(QStringLiteral("M2508"), data);
    return true;
}

void M2508Turntable::handshake()
{
    if (!send(frame(Handshake))) return;
    if (!m_feedbackTimeout.isActive()) {
        setStatus(tr("正在连接：等待角度反馈"));
        m_feedbackTimeout.start();
    }
    setEnabled(true);
}

void M2508Turntable::setEnabled(bool enabled)
{
    if (send(frame(enabled ? Enable : Disable)) && !enabled)
        m_moving = false;
}

void M2508Turntable::scan(double panSpeed)
{
    if (!std::isfinite(panSpeed)) return;
    auto data = frame(Scan);
    writeSigned(data, 2, panSpeed);
    if (!send(data)) return;
    m_motion = Scan;
    m_moving = panSpeed != 0.0;
}

void M2508Turntable::point(double pan, double tilt)
{
    if (!std::isfinite(pan) || !std::isfinite(tilt) ||
        pan < signedMinimum || pan > signedMaximum || tilt < signedMinimum || tilt > signedMaximum)
        return;
    auto data = frame(Point);
    writeSigned(data, 2, pan);
    writeSigned(data, 5, tilt);
    if (!send(data)) return;
    m_motion = Point;
    m_moving = true;
}

void M2508Turntable::jog(Direction direction, bool position, double value)
{
    if (!std::isfinite(value)) return;
    const Command command = position ? PositionJog : SpeedJog;
    auto data = frame(command);
    data[2] = static_cast<char>(direction);
    writeScaled(data, 3, value, 0.0, unsignedMaximum);
    if (!send(data)) return;
    m_motion = command;
    m_moving = direction != Direction::Stop && value > 0.0;
}

void M2508Turntable::velocity(double panSpeed, double tiltSpeed)
{
    if (!std::isfinite(panSpeed) || !std::isfinite(tiltSpeed)) return;
    auto data = frame(Velocity);
    writeSigned(data, 2, panSpeed);
    writeSigned(data, 5, tiltSpeed);
    if (!send(data)) return;
    m_motion = Velocity;
    m_moving = panSpeed != 0.0 || tiltSpeed != 0.0;
}

void M2508Turntable::stop()
{
    switch (m_motion) {
    case PositionJog: jog(Direction::Stop, true, 0.0); break;
    case SpeedJog: jog(Direction::Stop, false, 0.0); break;
    default: velocity(0.0, 0.0); break;
    }
}

void M2508Turntable::setZero(bool panReference, bool tiltReference, bool pan, bool tilt)
{
    auto data = frame(Zero);
    data[2] = panReference;
    data[3] = tiltReference;
    data[4] = pan;
    data[5] = tilt;
    send(data);
}

void M2508Turntable::notifyFov(double visiblePan, double visibleTilt, double infraredPan, double infraredTilt)
{
    // 四个三字节视场角加命令、帧头与帧尾，共 15 字节。
    if (!std::isfinite(visiblePan) || !std::isfinite(visibleTilt) ||
        !std::isfinite(infraredPan) || !std::isfinite(infraredTilt))
        return;
    auto data = frame(Fov, 15);
    writeSigned(data, 2, visiblePan);
    writeSigned(data, 5, visibleTilt);
    writeSigned(data, 8, infraredPan);
    writeSigned(data, 11, infraredTilt);
    send(data);
}

void M2508Turntable::adjustTrackCenter(int camera, Direction direction)
{
    auto data = frame(TrackCenter);
    data[2] = static_cast<char>(camera);
    data[3] = static_cast<char>(direction);
    send(data);
}

void M2508Turntable::readFeedback()
{
    while (m_socket.hasPendingDatagrams()) {
        const auto packet = m_socket.receiveDatagram();
        if (packet.senderAddress() != m_host) continue;
        const QByteArray data = packet.data();
        if (data.size() != 15 || data.front() != 0x5A || static_cast<quint8>(data.back()) != 0xA5)
            continue;

        m_feedbackTimeout.start();
        setStatus(tr("已连接"));
        emit feedbackReceived({
            readSigned(data, 1, 3) / 10000.0, readSigned(data, 4, 3) / 10000.0,
            readSigned(data, 7, 2) / 100.0, readSigned(data, 9, 2) / 100.0,
            static_cast<quint8>(data[11]), static_cast<quint8>(data[12]), static_cast<quint8>(data[13])
        });
    }
}
