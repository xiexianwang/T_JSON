#ifndef M2508TURNTABLE_H
#define M2508TURNTABLE_H

#include <QHostAddress>
#include <QObject>
#include <QUdpSocket>
#include <QTimer>

class M2508Turntable : public QObject
{
    Q_OBJECT
public:
    enum class Direction : quint8 { Left = 1, Right, Up, Down, Stop = 0x10 };

    struct Feedback {
        double pan;
        double tilt;
        double panSpeed;
        double tiltSpeed;
        quint8 panFaults;
        quint8 tiltFaults;
        quint8 mode;
    };

    explicit M2508Turntable(QObject* parent = nullptr);

    static QHostAddress localAddressFor(const QHostAddress& boardAddress, quint16 port);
    static constexpr quint16 feedbackPort = 8866;
    void open(const QString& host, quint16 port, quint16 localPort = feedbackPort, const QString& bindIp = {});
    void close();
    bool isOpen() const { return m_socket.state() == QAbstractSocket::BoundState; }
    QHostAddress localAddress() const { return m_socket.localAddress(); }
    QString status() const { return m_status; }
    void handshake();
    void setEnabled(bool enabled);
    void scan(double panSpeed);
    void point(double pan, double tilt);
    void jog(Direction direction, bool position, double value);
    void velocity(double panSpeed, double tiltSpeed);
    void stop();
    void setZero(bool panReference, bool tiltReference, bool pan, bool tilt);
    void notifyFov(double visiblePan, double visibleTilt, double infraredPan, double infraredTilt);
    void adjustTrackCenter(int camera, Direction direction);

    static constexpr double signedMaximum = 838.8607;
    static constexpr double signedMinimum = -838.8608;
    static constexpr double unsignedMaximum = 1677.7215;

signals:
    void feedbackReceived(const Feedback& feedback);
    void commandSent(const QString& type, const QByteArray& data);
    void statusChanged(const QString& message);

private:
    enum Command : quint8 {
        Enable = 0x01, Disable = 0x02, Scan = 0x03, Point = 0x07,
        PositionJog = 0x08, SpeedJog = 0x09, Velocity = 0x0D,
        Zero = 0x20, Handshake = 0x55, Fov = 0xE0, TrackCenter = 0xE1
    };

    static QByteArray frame(Command command, qsizetype size = 10);
    bool send(const QByteArray& data);
    void readFeedback();
    void setStatus(const QString& message);

    QUdpSocket m_socket;
    QTimer m_feedbackTimeout;
    QHostAddress m_host;
    quint16 m_port = 0;
    Command m_motion = Velocity;
    bool m_moving = false;
    QString m_status = tr("未连接");
};

#endif
