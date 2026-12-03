#ifndef M2508CONTROLS_H
#define M2508CONTROLS_H

#include <QPointer>
#include <QWidget>

class DeviceContext;
class QComboBox;
class QDoubleSpinBox;
class QLabel;

class M2508Controls : public QWidget
{
    Q_OBJECT
public:
    explicit M2508Controls(QWidget* parent = nullptr);
    void setDevice(DeviceContext* device);
    QWidget* jogSettings() const { return m_jogSettings; }

    struct DisplayFeedback {
        QString pan;
        QString tilt;
        QString panSpeed;
        QString tiltSpeed;
        QString panFaults;
        QString tiltFaults;
        QString mode;
    };

signals:
    void feedbackDisplayed(const DisplayFeedback& feedback);
    void feedbackStatusChanged(const QString& status);

private:
    void applyJog();
    void scan();
    void velocity();
    void setZero();
    void notifyFov();
    void adjustTrackCenter();

    QPointer<DeviceContext> m_device;
    QWidget* m_commands;
    QWidget* m_jogSettings;
    QLabel* m_jogValueLabel;
    QComboBox* m_jogMode;
    QDoubleSpinBox* m_jogValue;
};

#endif
