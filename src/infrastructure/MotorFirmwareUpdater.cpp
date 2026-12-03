#include "MotorFirmwareUpdater.h"
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkProxy>
#include <QtEndian>
#include <QDebug>
#include <algorithm>

MotorFirmwareUpdater::MotorFirmwareUpdater(QObject* parent) : QObject(parent)
{
    m_socket.setProxy(QNetworkProxy::NoProxy);
    m_timeout.setSingleShot(true);
    m_timeout.setInterval(15000);
    connect(&m_timeout, &QTimer::timeout, this, [this] {
        complete(false, tr("升级超时，未收到设备确认。请检查设备状态后重新升级。"));
    });
    connect(&m_socket, &QTcpSocket::connected, this, [this] {
        emit progressChanged(0, tr("正在准备升级，请勿断电…"));
        sendPacket(1, m_package.left(32));
    });
    connect(&m_socket, &QTcpSocket::readyRead, this, &MotorFirmwareUpdater::readReplies);
    connect(&m_socket, &QTcpSocket::disconnected, this, [this] {
        if (m_running) complete(false, tr("升级连接已断开，尚未确认升级完成。"));
    });
    connect(&m_socket, &QTcpSocket::errorOccurred, this, [this](QAbstractSocket::SocketError) {
        if (m_running) complete(false, tr("升级连接失败：%1").arg(m_socket.errorString()));
    });
}

bool MotorFirmwareUpdater::validatePackage(const QByteArray& package, QString* error)
{
    auto fail = [error](const QString& text) { if (error) *error = text; return false; };
    if (package.size() <= 32)
        return fail(tr("请选择由 ota_pack.py 生成的升级包（包含 32 字节文件头）。"));
    const auto* bytes = reinterpret_cast<const uchar*>(package.constData());
    const quint32 size = qFromLittleEndian<quint32>(bytes);
    // 固件 A/B 槽间距为 64 KiB；禁止写入超出槽位的镜像。
    if (size == 0 || size > 65536 || package.size() != qsizetype(size) + 32)
        return fail(tr("升级包长度不正确，或固件超过 64 KiB。"));
    quint32 crc = 0xFFFFFFFFu;
    for (quint32 i = 0; i < size; i += 4) {
        quint32 word = 0;
        for (quint32 j = 0; j < 4; ++j)
            word |= quint32(i + j < size ? bytes[32 + i + j] : 0xFF) << (8 * j);
        crc ^= word;
        for (int bit = 0; bit < 32; ++bit)
            crc = (crc & 0x80000000u) ? (crc << 1) ^ 0x04C11DB7u : crc << 1;
    }
    if (crc != qFromLittleEndian<quint32>(bytes + 4))
        return fail(tr("升级包校验失败，文件可能已损坏。"));
    return true;
}

void MotorFirmwareUpdater::start(const QString& ip, quint16 port, const QByteArray& package)
{
    if (m_running) return;
    QString error;
    if (!validatePackage(package, &error)) { emit finished(false, error); return; }
    m_package = package;
    m_buffer.clear();
    m_offset = 0;
    m_pendingSize = 0;
    m_subcommand = 0;
    m_running = true;
    emit progressChanged(0, tr("正在连接电机…"));
    m_timeout.start();
    m_socket.connectToHost(ip, port);
}

void MotorFirmwareUpdater::stop()
{
    if (m_running) complete(false, tr("升级已停止，尚未确认升级完成。"));
}

void MotorFirmwareUpdater::sendPacket(quint8 subcommand, const QByteArray& data)
{
    m_subcommand = subcommand;
    QByteArray packet(8, '\0');
    packet[0] = char(0x5A);
    packet[1] = char(0xA5);
    packet[2] = 1;
    qToLittleEndian<quint16>(quint16(data.size() + 1), reinterpret_cast<uchar*>(packet.data() + 3));
    packet.append(char(subcommand));
    packet.append(data);
    m_timeout.start();
    qDebug() << "Motor OTA send" << subcommand << "payload bytes" << data.size();
    if (m_socket.write(packet) != packet.size())
        complete(false, tr("升级数据发送失败。"));
}

void MotorFirmwareUpdater::readReplies()
{
    m_buffer.append(m_socket.readAll());
    const QByteArray magic = QByteArray::fromHex("5AA5");
    while (m_running && m_buffer.size() >= 8) {
        if (!m_buffer.startsWith(magic)) { m_buffer.remove(0, 1); continue; }
        const auto length = qFromLittleEndian<quint16>(reinterpret_cast<const uchar*>(m_buffer.constData() + 3));
        if (m_buffer.size() < 8 + length) return;
        const auto payload = m_buffer.mid(8, length);
        m_buffer.remove(0, 8 + length);
        const auto doc = QJsonDocument::fromJson(payload);
        if (!doc.isObject()) continue;
        const auto msg = doc.object();
        int subcommand = -1, status = -1;
        if (msg.value("type").toString() == "ota_ack") {
            subcommand = msg.value("subcmd").toInt(-1);
            status = msg.value("status").toInt(-1);
        } else if (msg.value("type").toString() == "rs200_raw") {
            const auto hex = msg.value("hex").toString();
            bool subOk = false, statusOk = false;
            if (hex.size() >= 4) {
                subcommand = hex.left(2).toInt(&subOk, 16);
                status = hex.mid(2, 2).toInt(&statusOk, 16);
            }
            if (!subOk || !statusOk) continue;
        }
        if (subcommand != m_subcommand) continue;
        if (status != 1) {
            complete(false, tr("设备拒绝升级（阶段 %1，状态 %2）。").arg(subcommand).arg(status));
            return;
        }
        m_timeout.stop();
        if (m_subcommand == 3) {
            complete(true, tr("设备已确认固件校验通过，正在重启。请在重连后确认固件运行正常。"));
            return;
        }
        if (m_subcommand == 2) m_offset += m_pendingSize;
        const qsizetype total = m_package.size() - 32;
        emit progressChanged(int(m_offset * 99 / total),
                             tr("已传输 %1 / %2 字节，请勿断电…").arg(m_offset).arg(total));
        // 下一包在下一轮事件循环发送，避免把同一批接收中的重复 ACK 当作下一包确认。
        m_subcommand = 0;
        QTimer::singleShot(0, this, [this, total] {
            if (!m_running || m_subcommand != 0) return;
            if (m_offset == total) {
                emit progressChanged(99, tr("正在等待设备校验固件…"));
                sendPacket(3);
            } else {
                m_pendingSize = std::min(qsizetype(1024), total - m_offset);
                sendPacket(2, m_package.mid(32 + m_offset, m_pendingSize));
            }
        });
    }
}

void MotorFirmwareUpdater::complete(bool success, const QString& message)
{
    if (!m_running) return;
    m_running = false;
    m_timeout.stop();
    m_socket.abort();
    m_buffer.clear();
    m_package.clear();
    if (!success) qWarning() << "Motor OTA:" << message;
    emit finished(success, message);
}
