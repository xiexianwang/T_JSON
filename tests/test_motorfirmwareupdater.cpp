#include <QtTest>
#include <QTcpServer>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtEndian>
#include "infrastructure/MotorFirmwareUpdater.h"

class TestMotorFirmwareUpdater : public QObject
{
    Q_OBJECT
    QByteArray package() const {
        QByteArray result(32, '\0');
        qToLittleEndian<quint32>(1025, reinterpret_cast<uchar*>(result.data()));
        // 从参考脚本 ota_pack.py 独立计算，覆盖非 4 字节对齐的 CRC 填充。
        qToLittleEndian<quint32>(0x89078150, reinterpret_cast<uchar*>(result.data() + 4));
        return result + QByteArray(1025, char(0xAB));
    }
private slots:
    void invalidPackage() {
        QString error;
        QVERIFY(MotorFirmwareUpdater::validatePackage(package(), &error));
        QVERIFY(!MotorFirmwareUpdater::validatePackage(QByteArray(32, '\0'), &error));
        auto damaged = package();
        damaged[40] = 0;
        QVERIFY(!MotorFirmwareUpdater::validatePackage(damaged, &error));
        QVERIFY(!MotorFirmwareUpdater::validatePackage(package().chopped(1), &error));
        MotorFirmwareUpdater updater;
        QSignalSpy finished(&updater, &MotorFirmwareUpdater::finished);
        updater.start("127.0.0.1", 1, damaged);
        QCOMPARE(finished.count(), 1);
        QVERIFY(!finished.first()[0].toBool());
        QVERIFY(!updater.isRunning());
    }
    void transfer_data() {
        QTest::addColumn<bool>("legacy");
        QTest::addColumn<bool>("rejectFinish");
        QTest::newRow("modern-fragmented") << false << false;
        QTest::newRow("legacy-fragmented") << true << false;
        QTest::newRow("finish-rejected") << false << true;
    }
    void transfer() {
        QFETCH(bool, legacy);
        QFETCH(bool, rejectFinish);
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QByteArray rx, firmware;
        QList<int> commands;
        connect(&server, &QTcpServer::newConnection, this, [&] {
            auto* peer = server.nextPendingConnection();
            connect(peer, &QTcpSocket::readyRead, this, [&, peer] {
                rx += peer->readAll();
                while (rx.size() >= 8) {
                    QCOMPARE(rx.left(3), QByteArray::fromHex("5AA501"));
                    QCOMPARE(rx.mid(5, 3), QByteArray(3, '\0'));
                    const auto length = qFromLittleEndian<quint16>(reinterpret_cast<const uchar*>(rx.constData() + 3));
                    if (rx.size() < 8 + length) return;
                    const auto payload = rx.mid(8, length);
                    rx.remove(0, 8 + length);
                    const int command = quint8(payload[0]);
                    commands.append(command);
                    if (command == 1) QCOMPARE(payload.mid(1), package().left(32));
                    if (command == 2) {
                        QVERIFY(payload.size() <= 1025);
                        firmware += payload.mid(1);
                    }
                    const int status = command == 3 && rejectFinish ? 0 : 1;
                    QJsonObject ack;
                    if (legacy) {
                        ack = {{"type", "rs200_raw"},
                               {"hex", QString("%1%2").arg(command, 2, 16, QLatin1Char('0')).arg(status, 2, 16, QLatin1Char('0')).toUpper()}};
                    } else {
                        ack = {{"type", "ota_ack"}, {"subcmd", command}, {"status", status}};
                    }
                    const auto json = QJsonDocument(ack).toJson(QJsonDocument::Compact);
                    QByteArray frame(8, '\0');
                    frame[0] = char(0x5A); frame[1] = char(0xA5); frame[2] = char(0x81);
                    qToLittleEndian<quint16>(quint16(json.size()), reinterpret_cast<uchar*>(frame.data() + 3));
                    frame += json;
                    peer->write("noise" + frame.left(6));
                    QTimer::singleShot(5, peer, [peer, frame] { peer->write(frame.mid(6)); });
                }
            });
        });
        MotorFirmwareUpdater updater;
        QSignalSpy finished(&updater, &MotorFirmwareUpdater::finished);
        QSignalSpy progress(&updater, &MotorFirmwareUpdater::progressChanged);
        updater.start("127.0.0.1", server.serverPort(), package());
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 3000);
        QCOMPARE(finished.first()[0].toBool(), !rejectFinish);
        QCOMPARE(commands, QList<int>({1, 2, 2, 3}));
        QCOMPARE(firmware, package().mid(32));
        QVERIFY(!updater.isRunning());
        QVERIFY(!progress.isEmpty());
    }
    void disconnection() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        connect(&server, &QTcpServer::newConnection, this, [&] {
            server.nextPendingConnection()->abort();
        });
        MotorFirmwareUpdater updater;
        QSignalSpy finished(&updater, &MotorFirmwareUpdater::finished);
        updater.start("127.0.0.1", server.serverPort(), package());
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 3000);
        QVERIFY(!finished.first()[0].toBool());
    }
    void ackTimeout() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        // 接收连接但不返回 ACK，验证不会把发送完成误报为升级成功。
        MotorFirmwareUpdater updater;
        QSignalSpy finished(&updater, &MotorFirmwareUpdater::finished);
        updater.start("127.0.0.1", server.serverPort(), package());
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 17000);
        QVERIFY(!finished.first()[0].toBool());
        QVERIFY(!updater.isRunning());
    }
};

QTEST_GUILESS_MAIN(TestMotorFirmwareUpdater)
#include "test_motorfirmwareupdater.moc"
