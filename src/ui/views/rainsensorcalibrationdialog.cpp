#include "rainsensorcalibrationdialog.h"
#include <QVBoxLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkProxy>
#include <QRegularExpression>
#include <QTime>
#include <QtEndian>

quint8 RainSensorCalibrationDialog::crc8(const QByteArray& data)
{
    quint8 crc = 0xFF;
    for (unsigned char byte : data) {
        crc ^= byte;
        for (int i = 0; i < 8; ++i)
            crc = (crc & 0x80) ? quint8((crc << 1) ^ 0x31) : quint8(crc << 1);
    }
    return crc;
}
QByteArray RainSensorCalibrationDialog::command(int id, int value, bool write)
{
    QByteArray raw;
    raw.append(char(0x3A)); raw.append(char(id | (write ? 0x80 : 0)));
    raw.append(char(value & 255)); raw.append(char((value >> 8) & 255));
    raw.append(char(crc8(raw.mid(1))));
    return raw;
}
RainSensorCalibrationDialog::RainSensorCalibrationDialog(const QString& ip, quint16 port, QWidget* parent)
    : QDialog(parent)
{
    setWindowTitle(tr("雨量传感器校准 · RS200"));
    resize(1060, 720);
    auto* root = new QVBoxLayout(this);
    m_connection = new QLabel(tr("正在连接 %1:%2…").arg(ip).arg(port));
    root->addWidget(m_connection);
    auto* hint = new QLabel(tr("光学校准前请保持玻璃清洁、干燥、无遮挡，尽量避免外部光源干扰。配置与校准会保存到传感器，请保持供电稳定。"));
    hint->setWordWrap(true); root->addWidget(hint);
    m_controls = new QWidget(this);
    auto* grid = new QGridLayout(m_controls); root->addWidget(m_controls);
    auto button = [this](QGridLayout* l, const QString& text, int row, int col, auto action) {
        auto* b = new QPushButton(text); l->addWidget(b, row, col);
        connect(b, &QPushButton::clicked, this, action); return b;
    };
    auto* sys = new QGroupBox(tr("系统状态")); auto* sl = new QGridLayout(sys);
    grid->addWidget(sys, 0, 0, 2, 1);
    auto value = [this](QGridLayout* l, int id, const QString& title, int row) {
        l->addWidget(new QLabel(title), row, 0);
        auto* label = new QLabel(tr("未读取")); label->setMinimumWidth(70);
        m_values[id] = label; l->addWidget(label, row, 1);
    };
    value(sl, 0, tr("固件版本"), 0); button(sl, tr("获取"), 0, 2, [this]{ send(0); });
    value(sl, 3, tr("光学校准值"), 1); button(sl, tr("获取"), 1, 2, [this]{ send(3); });
    button(sl, tr("执行光学校准"), 2, 0, [this]{ send(3, 0, true); });
    button(sl, tr("进入睡眠"), 3, 0, [this]{ send(17, 1, true); });
    button(sl, tr("退出睡眠"), 3, 1, [this]{ send(17, 0, true); });
    button(sl, tr("获取系统状态"), 4, 0, [this]{ send(2); });
    m_status = new QLabel(tr("状态未读取")); m_status->setWordWrap(true); sl->addWidget(m_status, 5, 0, 1, 3);
    auto* errors = new QLabel(tr("状态说明：\n系统正常\n内部通信错误\nLEDA 损坏 / LEDB 损坏\n光学校准不理想\n光学参数写入失败\n串口数据校验错误\n低压警告（≤2.8 V）"));
    sl->addWidget(errors, 6, 0, 1, 3); sl->setRowStretch(7, 1);
    const QStringList levels{tr("无雨 → 小雨"), tr("小雨 → 中雨"), tr("中雨 → 大雨")};
    for (int group = 0; group < 3; ++group) {
        auto* box = new QGroupBox(group == 0 ? tr("V 阈值（动态雨滴）") : group == 1 ? tr("S 阈值（静态雨滴）") : tr("N 阈值（10 次判定次数）"));
        auto* l = new QGridLayout(box);
        grid->addWidget(box, group == 1 ? 1 : 0, group == 2 ? 2 : 1);
        for (int i = 0; i < 3; ++i) {
            // N1/N2/N3 分别对应大雨、中雨、小雨，不能按 V/S 标签排序。
            int id = (group == 0 ? 6 : group == 1 ? 9 : 12) + i;
            l->addWidget(new QLabel(group == 2 ? QStringList{tr("大雨 N1"), tr("中雨 N2"), tr("小雨 N3")}[i] : levels[i]), i, 0);
            auto* input = new QSpinBox; input->setRange(group == 2 ? 1 : 0, group == 2 ? 10 : 65535);
            input->setValue(group == 2 ? 2 : (i == 0 ? 30 : i == 1 ? 255 : 1535)); l->addWidget(input, i, 1);
            button(l, tr("配置"), i, 2, [this, id, input]{ send(id, input->value(), true); });
            auto* current = new QLabel(tr("未读取")); m_values[id] = current; l->addWidget(current, i, 3);
            button(l, tr("获取"), i, 4, [this, id]{ send(id); });
        }
        auto* note = new QLabel(group == 2 ? tr("N3 ≥ N1 且 N3 ≥ N2") : tr("阈值需满足：第 3 项 > 第 2 项 > 第 1 项"));
        l->addWidget(note, 3, 0, 1, 5);
    }
    auto* other = new QGroupBox(tr("其他")); auto* ol = new QGridLayout(other); grid->addWidget(other, 1, 2);
    value(ol, 5, tr("反馈周期档位"), 0);
    auto* frequency = new QSpinBox; frequency->setRange(0, 9); frequency->setValue(1); ol->addWidget(frequency, 0, 2);
    button(ol, tr("配置"), 0, 3, [this, frequency]{ send(5, frequency->value(), true); });
    button(ol, tr("获取"), 0, 4, [this]{ send(5); });
    ol->addWidget(new QLabel(tr("0 禁用输出；1～9：每档 50 ms")), 1, 0, 1, 5);
    value(ol, 1, tr("雨量等级"), 2); button(ol, tr("获取"), 2, 2, [this]{ send(1); });
    value(ol, 4, tr("实时雨量（原始值）"), 3);
    button(ol, tr("进入"), 3, 2, [this]{ send(4, 1, true); });
    button(ol, tr("退出"), 3, 3, [this]{ send(4, 0, true); });
    value(ol, 15, tr("环境光（原始值）"), 4);
    button(ol, tr("进入"), 4, 2, [this]{ send(15, 1, true); });
    button(ol, tr("退出"), 4, 3, [this]{ send(15, 0, true); });
    value(ol, 16, tr("温度（原始值）"), 5); button(ol, tr("获取"), 5, 2, [this]{ send(16); });
    auto* row = new QHBoxLayout; auto* raw = new QLineEdit; raw->setPlaceholderText(tr("5 字节十六进制指令，例如 3A 00 00 00 4B（含 CRC8）"));
    auto* sendButton = new QPushButton(tr("发送原始指令")); row->addWidget(raw); row->addWidget(sendButton); root->addLayout(row);
    connect(sendButton, &QPushButton::clicked, this, [this, raw]{
        QString hex = raw->text(); hex.remove(QRegularExpression("\\s+"));
        if (!QRegularExpression("^[0-9A-Fa-f]{10}$").match(hex).hasMatch()) { log(tr("请输入完整的 5 字节十六进制指令。")); return; }
        sendRaw(QByteArray::fromHex(hex.toLatin1()));
    });
    m_log = new QPlainTextEdit; m_log->setReadOnly(true); m_log->setMaximumBlockCount(2000); root->addWidget(m_log, 1);
    auto* clear = new QPushButton(tr("清空收发记录")); root->addWidget(clear); connect(clear, &QPushButton::clicked, m_log, &QPlainTextEdit::clear);
    m_controls->setEnabled(false); sendButton->setEnabled(false);
    m_socket.setProxy(QNetworkProxy::NoProxy); m_timeout.setSingleShot(true); m_timeout.setInterval(5000);
    connect(&m_timeout, &QTimer::timeout, this, [this]{ log(tr("等待传感器响应超时，请检查连接或重试。")); m_pending = -1; });
    connect(&m_socket, &QTcpSocket::connected, this, [this, sendButton]{ m_timeout.stop(); m_connection->setText(tr("已连接电机 RS200 透传通道")); m_controls->setEnabled(true); sendButton->setEnabled(true); });
    connect(&m_socket, &QTcpSocket::disconnected, this, [this, sendButton]{ m_timeout.stop(); m_pending = -1; m_controls->setEnabled(false); sendButton->setEnabled(false); m_connection->setText(tr("连接已断开，请关闭窗口后重新打开。")); });
    connect(&m_socket, &QTcpSocket::errorOccurred, this, [this](QAbstractSocket::SocketError){ m_connection->setText(m_socket.errorString()); log(m_socket.errorString()); });
    connect(&m_socket, &QTcpSocket::readyRead, this, &RainSensorCalibrationDialog::readReplies);
    m_timeout.start(); m_socket.connectToHost(ip, port);
}
void RainSensorCalibrationDialog::log(const QString& text)
{ m_log->appendPlainText(QTime::currentTime().toString("HH:mm:ss.zzz") + "  " + text); }
void RainSensorCalibrationDialog::send(int id, int value, bool write) { sendRaw(command(id, value, write)); }
void RainSensorCalibrationDialog::sendRaw(const QByteArray& raw)
{
    if (m_socket.state() != QAbstractSocket::ConnectedState) { log(tr("未连接电机。")); return; }
    if (m_pending >= 0) { log(tr("请等待上一条指令返回或超时后重试。")); return; }
    if (raw.size() != 5 || quint8(raw[0]) != 0x3A || crc8(raw.mid(1, 3)) != quint8(raw[4])) { log(tr("原始指令帧头或 CRC8 校验不正确。")); return; }
    auto payload = QJsonDocument(QJsonObject{{"query_id", int(++m_seq)}, {"raw_hex", QString::fromLatin1(raw.toHex().toUpper())}}).toJson(QJsonDocument::Compact);
    QByteArray frame(8, '\0'); frame[0] = char(0x5A); frame[1] = char(0xA5); frame[2] = 4; frame[5] = char(m_seq);
    qToLittleEndian<quint16>(quint16(payload.size()), reinterpret_cast<uchar*>(frame.data() + 3)); frame += payload;
    if (m_socket.write(frame) != frame.size()) { log(tr("发送失败。")); return; }
    m_pending = quint8(raw[1]) & 0x7F; m_timeout.start();
    log(tr("发送：%1（等待传感器返回）").arg(QString::fromLatin1(raw.toHex(' ').toUpper())));
}
void RainSensorCalibrationDialog::readReplies()
{
    m_buffer += m_socket.readAll();
    while (m_buffer.size() >= 8) {
        if (!m_buffer.startsWith(QByteArray::fromHex("5AA5"))) { m_buffer.remove(0, 1); continue; }
        int len = qFromLittleEndian<quint16>(reinterpret_cast<const uchar*>(m_buffer.constData() + 3));
        if (len > 1088) { m_buffer.remove(0, 1); continue; }
        if (m_buffer.size() < 8 + len) return;
        auto type = quint8(m_buffer[2]); auto data = m_buffer.mid(8, len); m_buffer.remove(0, 8 + len);
        if (type != 0x80) continue;
        auto obj = QJsonDocument::fromJson(data).object();
        if (obj.value("type").toString() == "error") {
            log(tr("设备错误：%1").arg(obj.value("msg").toString()));
            if (obj.value("query_id").toInt(-1) == m_seq || obj.value("msg").toString() == "device_in_ota_mode") { m_timeout.stop(); m_pending = -1; }
            continue;
        }
        if (obj.value("type").toString() != "rs200_raw") continue;
        QString hex = obj.value("hex").toString();
        if (!QRegularExpression("^[0-9A-Fa-f]{10}$").match(hex).hasMatch()) { log(tr("收到无效传感器帧：%1").arg(hex)); continue; }
        auto raw = QByteArray::fromHex(hex.toLatin1());
        if (quint8(raw[0]) != 0x3A || crc8(raw.mid(1, 3)) != quint8(raw[4]) || !(quint8(raw[1]) & 0x80)) { log(tr("收到帧头、方向或 CRC8 错误的传感器帧：%1").arg(hex)); continue; }
        int id = quint8(raw[1]) & 0x7F; int v = quint8(raw[2]) | (quint8(raw[3]) << 8);
        if (id == m_pending) { m_timeout.stop(); m_pending = -1; }
        log(tr("接收：%1；数据值：%2").arg(hex.toUpper()).arg(v));
        if (m_values.contains(id)) {
            QString text = QString::number(v);
            if (id == 0) text = QString("V%1.%2").arg(v >> 8).arg(v & 255);
            if (id == 1 && v < 4) text = QStringList{tr("无雨"), tr("小雨"), tr("中雨"), tr("大雨")}[v];
            m_values[id]->setText(text);
        }
        if (id == 2) {
            QStringList states{tr("系统正常"), tr("内部通信错误"), tr("LEDA 损坏"), tr("LEDB 损坏"), tr("光学校准不理想"), tr("光学参数写入失败"), tr("串口数据校验错误"), tr("低压警告（≤2.8 V）")};
            m_status->setText(v < states.size() ? states[v] : tr("未知状态：%1").arg(v));
        }
    }
}
