#include "infrastructure/M2508Turntable.h"
#include "infrastructure/M2508Channel.h"
#include "infrastructure/ptzforwarder.h"

#include <QNetworkDatagram>
#include <QNetworkProxy>
#include <QtTest>

class TestM2508Turntable : public QObject
{
    Q_OBJECT

private slots:
    void forwardsWhileUiThreadIsBlocked()
    {
        const QHostAddress loopback(QHostAddress::LocalHost);
        QUdpSocket board;
        QVERIFY(board.bind(loopback, 0));
        QUdpSocket portProbe;
        QVERIFY(portProbe.bind(loopback, 0));
        const auto localPort = portProbe.localPort();
        portProbe.close();
        QTcpServer serverProbe;
        QVERIFY(serverProbe.listen(loopback, 0));
        const auto mockPort = serverProbe.serverPort();
        serverProbe.close();

        M2508Channel channel;
        int uiUpdates = 0;
        connect(&channel, &M2508Channel::feedbackReceived, this, [&] {
            QCOMPARE(QThread::currentThread(), thread());
            ++uiUpdates;
        });
        channel.open(loopback.toString(), board.localPort(), true, mockPort, 7, localPort);
        QTRY_VERIFY(channel.isOpen());
        QTRY_VERIFY(channel.angleServerStatus().contains(QStringLiteral("等待识别板")));
        QTRY_COMPARE(channel.angleServerIp(), loopback.toString());
        QCOMPARE(channel.angleServerPort(), mockPort);
        QTRY_VERIFY(board.hasPendingDatagrams());
        QCOMPARE(board.receiveDatagram().data(), QByteArray::fromHex("5a5500000000000000a5"));
        QTRY_VERIFY(board.hasPendingDatagrams());
        QCOMPARE(board.receiveDatagram().data(), QByteArray::fromHex("5a0100000000000000a5"));

        QTcpSocket recognitionBoard;
        recognitionBoard.setProxy(QNetworkProxy::NoProxy);
        recognitionBoard.connectToHost(loopback, mockPort);
        QTRY_VERIFY(channel.angleServerStatus().startsWith(QStringLiteral("已连接")));
        const auto feedback = QByteArray::fromHex("5a589effd4300085ffea00014507a5");
        QVERIFY(board.writeDatagram(feedback, loopback, localPort) > 0);

        // 仅等待识别板 socket，测试线程不处理 Qt 队列里的界面更新。
        while (recognitionBoard.bytesAvailable() < 14)
            QVERIFY(recognitionBoard.waitForReadyRead(1000));
        QCOMPARE(recognitionBoard.readAll(), QByteArray::fromHex("ff0700598ba691ff07005b007ddf"));
        QCOMPARE(uiUpdates, 0);
        QTRY_COMPARE(uiUpdates, 1);

        QVERIFY(board.writeDatagram(feedback, loopback, localPort) > 0);
        while (recognitionBoard.bytesAvailable() < 14)
            QVERIFY(recognitionBoard.waitForReadyRead(1000));
        channel.close();
        QVERIFY(!channel.isOpen());
        QVERIFY(channel.angleServerIp().isEmpty());
        QCOMPARE(channel.angleServerPort(), 0);

        QUdpSocket nextBoard;
        QVERIFY(nextBoard.bind(loopback, 0));
        channel.open(loopback.toString(), nextBoard.localPort(), true, mockPort, 7, localPort, QStringLiteral("0.0.0.0"));
        QTRY_VERIFY(channel.status().contains(QStringLiteral("指定的本机 IP 无效")));
        QVERIFY(!channel.isOpen());
        channel.open(loopback.toString(), nextBoard.localPort(), true, mockPort, 7, localPort, loopback.toString());
        QTRY_VERIFY(channel.isOpen());
        QTRY_VERIFY(channel.angleServerStatus().contains(QStringLiteral("等待识别板")));
        QTRY_VERIFY(nextBoard.hasPendingDatagrams());
        QCOMPARE(nextBoard.receiveDatagram().senderPort(), localPort);
        QCOMPARE(uiUpdates, 1);
        // 让析构负责关闭仍在运行的工作线程。
    }

    void controlsAndFeedback()
    {
        const QHostAddress loopback(QHostAddress::LocalHost);
        QUdpSocket board;
        QVERIFY(board.bind(loopback, 0, QAbstractSocket::DontShareAddress));
        QUdpSocket portProbe;
        QVERIFY(portProbe.bind(QHostAddress(QHostAddress::AnyIPv4), 0, QAbstractSocket::DontShareAddress));
        const quint16 hostPort = portProbe.localPort();
        portProbe.close();

        M2508Turntable turntable;
        QCOMPARE(M2508Turntable::localAddressFor(loopback, board.localPort()), loopback);
        turntable.open(loopback.toString(), board.localPort(), hostPort);
        QVERIFY(turntable.isOpen());
        using Direction = M2508Turntable::Direction;
        turntable.handshake();
        turntable.setEnabled(false);
        turntable.scan(-1.25);
        turntable.point(1.25, -2.5);
        turntable.jog(Direction::Left, true, 0.25);
        turntable.stop();
        turntable.jog(Direction::Up, false, 1.25);
        turntable.stop();
        turntable.velocity(-1.25, 2.0);
        turntable.setZero(true, false, true, true);
        turntable.notifyFov(1, 2, 3, 4);
        turntable.adjustTrackCenter(2, Direction::Stop);

        const QList<QByteArray> frames = {
            "5a5500000000000000a5", "5a0100000000000000a5",
            "5a5500000000000000a5", "5a0100000000000000a5", "5a0200000000000000a5",
            "5a032ccfff00000000a5", "5a07d43000589eff00a5", "5a0801c40900000000a5",
            "5a0810000000000000a5", "5a0903d43000000000a5", "5a0910000000000000a5",
            "5a0d2ccfff204e0000a5", "5a2001000101000000a5",
            "5ae0102700204e00307500409c00a5", "5ae102100000000000a5"
        };
        for (const auto& frame : frames) {
            QTRY_VERIFY(board.hasPendingDatagrams());
            const auto packet = board.receiveDatagram();
            QCOMPARE(packet.senderAddress(), loopback);
            QCOMPARE(packet.senderPort(), hostPort);
            QCOMPARE(packet.data(), QByteArray::fromHex(frame));
        }

        QList<M2508Turntable::Feedback> feedback;
        PtzForwarder forwarder;
        forwarder.startAngleServer(loopback, 0, 7);
        QVERIFY(forwarder.mockServerPort() != 0);
        QVERIFY(forwarder.angleServerStatus().startsWith(QStringLiteral("未连接")));
        QVERIFY(turntable.status().startsWith(QStringLiteral("正在连接")));
        QTcpSocket recognitionBoard;
        recognitionBoard.setProxy(QNetworkProxy::NoProxy);
        recognitionBoard.connectToHost(loopback, forwarder.mockServerPort());
        QTRY_COMPARE(recognitionBoard.state(), QAbstractSocket::ConnectedState);
        QTRY_VERIFY(forwarder.angleServerStatus().startsWith(QStringLiteral("已连接")));
        forwarder.startAngleServer(loopback, forwarder.mockServerPort(), 7);
        connect(&turntable, &M2508Turntable::feedbackReceived, &forwarder,
                [&forwarder](const M2508Turntable::Feedback& value) {
            forwarder.publishAngles(value.pan, value.tilt);
        });
        connect(&turntable, &M2508Turntable::feedbackReceived, this,
                [&feedback](const M2508Turntable::Feedback& value) { feedback.append(value); });
        QVERIFY(board.writeDatagram(QByteArray::fromHex("5a00a5"), loopback, hostPort) > 0);
        QVERIFY(board.writeDatagram(QByteArray::fromHex("5a589effd4300085ffea00014507a5"), loopback, hostPort) > 0);
        QTRY_COMPARE(feedback.size(), 1);
        QCOMPARE(turntable.status(), QStringLiteral("已连接"));
        QCOMPARE(feedback.first().pan, -2.5);
        QCOMPARE(feedback.first().tilt, 1.25);
        QCOMPARE(feedback.first().panSpeed, -1.23);
        QCOMPARE(feedback.first().tiltSpeed, 2.34);
        QCOMPARE(feedback.first().panFaults, 0x01);
        QCOMPARE(feedback.first().tiltFaults, 0x45);
        QCOMPARE(feedback.first().mode, 0x07);

        QTRY_COMPARE(recognitionBoard.bytesAvailable(), 14);
        QCOMPARE(recognitionBoard.readAll(), QByteArray::fromHex("ff0700598ba691ff07005b007ddf"));
        forwarder.publishAngles(359.9999, -0.01);
        QTRY_COMPARE(recognitionBoard.bytesAvailable(), 14);
        QCOMPARE(recognitionBoard.readAll(), QByteArray::fromHex("ff070059000060ff07005b8c9f8d"));
        forwarder.stopAngleServer();
        QTRY_COMPARE(recognitionBoard.state(), QAbstractSocket::UnconnectedState);
        QCOMPARE(forwarder.mockServerPort(), 0);
        QCOMPARE(forwarder.angleServerStatus(), QStringLiteral("未连接"));

        QTRY_VERIFY(turntable.status().contains(QStringLiteral("反馈超时")));
        QVERIFY(turntable.isOpen());
        QVERIFY(board.writeDatagram(QByteArray::fromHex("5a589effd4300085ffea00014507a5"), loopback, hostPort) > 0);
        QTRY_COMPARE(turntable.status(), QStringLiteral("已连接"));
        turntable.close();
        QVERIFY(!turntable.isOpen());
        QTRY_VERIFY(board.hasPendingDatagrams());
        QCOMPARE(board.receiveDatagram().data(), QByteArray::fromHex("5a0d00000000000000a5"));
    }
};

QTEST_GUILESS_MAIN(TestM2508Turntable)
#include "test_m2508turntable.moc"
