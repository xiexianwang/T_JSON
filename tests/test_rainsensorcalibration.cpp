#include <QtTest>
#include <QTcpServer>
#include <QTcpSocket>
#include <QPushButton>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QFontDatabase>
#include "ui/views/rainsensorcalibrationdialog.h"
class RainTest : public QObject {
    Q_OBJECT
private slots:
    void commands() {
        QCOMPARE(RainSensorCalibrationDialog::command(0).toHex(), QByteArray("3a0000004b"));
        QCOMPARE(RainSensorCalibrationDialog::command(1).toHex(), QByteArray("3a0100000d"));
        QCOMPARE(RainSensorCalibrationDialog::command(3, 0, true).toHex(), QByteArray("3a83000054"));
        QCOMPARE(RainSensorCalibrationDialog::command(4, 1, true).toHex(), QByteArray("3a84010043"));
        auto raw = RainSensorCalibrationDialog::command(6, 1535, true);
        QCOMPARE(quint8(raw[2]), quint8(0xFF)); QCOMPARE(quint8(raw[3]), quint8(5));
    }
    void tcpReply() {
        QFontDatabase::addApplicationFont("C:/Windows/Fonts/msyh.ttc");
        QApplication::setFont(QFont(QStringLiteral("Microsoft YaHei"), 9));
        QTcpServer server; QVERIFY(server.listen(QHostAddress::LocalHost));
        RainSensorCalibrationDialog dialog("127.0.0.1", server.serverPort()); dialog.show();
        QTRY_VERIFY(server.hasPendingConnections()); auto* peer = server.nextPendingConnection();
        QTRY_VERIFY(!dialog.findChildren<QPushButton*>().isEmpty());
        QPushButton* get = nullptr;
        for (auto* b : dialog.findChildren<QPushButton*>()) if (b->text() == QStringLiteral("获取")) { get = b; break; }
        QVERIFY(get); QTRY_VERIFY(get->isEnabled()); get->click();
        QTRY_VERIFY(peer->bytesAvailable() > 8); auto request = peer->readAll();
        QCOMPARE(request.left(3).toHex(), QByteArray("5aa504"));
        auto body = QJsonDocument::fromJson(request.mid(8)).object();
        QCOMPARE(body.value("raw_hex").toString(), QString("3A0000004B"));
        auto payload = QJsonDocument(QJsonObject{{"type", "rs200_raw"}, {"hex", QString::fromLatin1(RainSensorCalibrationDialog::command(0, 0x0102, true).toHex())}}).toJson(QJsonDocument::Compact);
        QByteArray reply(8, '\0'); reply[0]=char(0x5A); reply[1]=char(0xA5); reply[2]=char(0x80); reply[3]=char(payload.size()); reply+=payload;
        peer->write(reply.left(5)); peer->flush(); QTest::qWait(20); peer->write(reply.mid(5)); peer->flush();
        auto hasVersion = [&]{ for (auto* l : dialog.findChildren<QLabel*>()) if (l->text() == "V1.2") return true; return false; };
        QTRY_VERIFY(hasVersion());
        dialog.grab().save("build/rain-calibration-preview.png");
        peer->disconnectFromHost(); QTRY_VERIFY(!get->isEnabled());
    }
};
QTEST_MAIN(RainTest)
#include "test_rainsensorcalibration.moc"
