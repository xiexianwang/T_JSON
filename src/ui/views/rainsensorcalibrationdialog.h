#ifndef RAINSENSORCALIBRATIONDIALOG_H
#define RAINSENSORCALIBRATIONDIALOG_H
#include <QDialog>
#include <QMap>
#include <QTcpSocket>
#include <QTimer>
class QLabel;
class QPlainTextEdit;
class RainSensorCalibrationDialog : public QDialog {
public:
    RainSensorCalibrationDialog(const QString& ip, quint16 port, QWidget* parent = nullptr);
    static quint8 crc8(const QByteArray& data);
    static QByteArray command(int id, int value = 0, bool write = false);
private:
    void sendRaw(const QByteArray& raw);
    void send(int id, int value = 0, bool write = false);
    void readReplies();
    void log(const QString& text);
    QTcpSocket m_socket;
    QTimer m_timeout;
    QByteArray m_buffer;
    quint8 m_seq = 0;
    int m_pending = -1;
    QMap<int, QLabel*> m_values;
    QLabel* m_connection;
    QLabel* m_status;
    QWidget* m_controls;
    QPlainTextEdit* m_log;
};
#endif
