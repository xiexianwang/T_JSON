#include "M2508Controls.h"
#include "service/DeviceContext.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QLabel>
#include <QPushButton>
#include <QToolButton>
#include <QVBoxLayout>

namespace {
QDoubleSpinBox* numberField(double minimum, double maximum, const QString& unit)
{
    auto* field = new QDoubleSpinBox;
    field->setDecimals(4);
    field->setRange(minimum, maximum);
    field->setSingleStep(0.1);
    field->setSuffix(unit);
    return field;
}

class CommandDialog : public QDialog
{
public:
    CommandDialog(const QString& title, QWidget* parent)
        : QDialog(parent), m_form(new QFormLayout(this))
    {
        setWindowTitle(title);
    }

    void add(const QString& label, QWidget* field) { m_form->addRow(label, field); }

    bool confirm()
    {
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        buttons->button(QDialogButtonBox::Ok)->setText(tr("发送"));
        connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        m_form->addRow(buttons);
        return exec() == Accepted;
    }

private:
    QFormLayout* m_form;
};

bool canSend(const DeviceContext* device)
{
    return device && device->isActive() && device->deviceConfig().usesM2508()
        && device->deviceConfig().turntableIpEnabled;
}

QString faults(quint8 value, bool tilt)
{
    QStringList result;
    const QStringList labels = {QObject::tr("编码器"), QObject::tr("陀螺"), QObject::tr("驱动器"),
                                QObject::tr("超速保护"), QObject::tr("停转保护"),
                                QObject::tr("上限位"), QObject::tr("下限位")};
    const int count = tilt ? 7 : 5;
    for (int bit = 0; bit < count; ++bit)
        if (value & (1 << bit)) result.append(labels[bit]);
    if (value >> count)
        result.append(QStringLiteral("0x%1").arg(value & (0xFF << count), 2, 16, QLatin1Char('0')));
    return QStringLiteral("0x%1  %2").arg(value, 2, 16, QLatin1Char('0'))
        .arg(result.isEmpty() ? QObject::tr("无") : result.join(QStringLiteral("、")));
}
}

M2508Controls::M2508Controls(QWidget* parent)
    : QWidget(parent), m_commands(new QWidget(this)), m_jogSettings(new QWidget(this)), m_jogValueLabel(new QLabel),
      m_jogMode(new QComboBox), m_jogValue(numberField(0.0001, M2508Turntable::unsignedMaximum, tr(" °/s")))
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* toggle = new QToolButton(this);
    toggle->setText(tr("M2508 转台控制"));
    toggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    toggle->setArrowType(Qt::RightArrow);
    toggle->setCheckable(true);
    toggle->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    layout->addWidget(toggle);

    auto* details = new QWidget(this);
    auto* detailsLayout = new QVBoxLayout(details);
    detailsLayout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(details);
    details->hide();
    connect(toggle, &QToolButton::toggled, details, &QWidget::setVisible);
    connect(toggle, &QToolButton::toggled, this, [toggle](bool expanded) {
        toggle->setArrowType(expanded ? Qt::DownArrow : Qt::RightArrow);
    });
    detailsLayout->addWidget(m_commands);
    auto* commandLayout = new QVBoxLayout(m_commands);
    commandLayout->setContentsMargins(0, 0, 0, 0);
    auto* jog = new QVBoxLayout(m_jogSettings);
    m_jogSettings->setMaximumWidth(108);
    jog->setContentsMargins(0, 0, 0, 0);
    jog->setSpacing(5);
    auto* jogModeLabel = new QLabel(tr("点动模式"));
    jogModeLabel->setBuddy(m_jogMode);
    m_jogValueLabel->setBuddy(m_jogValue);
    m_jogMode->addItems({tr("速度点动"), tr("位置点动")});
    m_jogValue->setValue(1.0);
    m_jogValue->setToolTip(tr("方向键点动速度或步长"));
    jog->addWidget(jogModeLabel);
    jog->addWidget(m_jogMode);
    jog->addSpacing(3);
    jog->addWidget(m_jogValueLabel);
    jog->addWidget(m_jogValue);
    connect(m_jogMode, &QComboBox::currentIndexChanged, this, &M2508Controls::applyJog);
    connect(m_jogValue, &QDoubleSpinBox::valueChanged, this, &M2508Controls::applyJog);
    applyJog();

    auto* buttons = new QGridLayout;
    commandLayout->addLayout(buttons);
    auto add = [this, buttons](int row, int column, const QString& label, auto action) {
        auto* button = new QPushButton(label);
        buttons->addWidget(button, row, column);
        connect(button, &QPushButton::clicked, this, [this, action] {
            if (canSend(m_device)) action();
        });
    };
    add(0, 0, tr("握手"), [this] {
        if (m_device->m2508()->isOpen()) m_device->m2508()->send(&M2508Turntable::handshake);
        else m_device->updateM2508Channel();
    });
    add(0, 1, tr("停止"), [this] { m_device->m2508()->send(&M2508Turntable::stop); });
    add(1, 0, tr("使能"), [this] { m_device->m2508()->send(&M2508Turntable::setEnabled, true); });
    add(1, 1, tr("禁能"), [this] { m_device->m2508()->send(&M2508Turntable::setEnabled, false); });
    add(2, 0, tr("周扫搜索"), [this] { scan(); });
    add(2, 1, tr("速度模式"), [this] { velocity(); });
    add(3, 0, tr("设置零位"), [this] { setZero(); });
    add(3, 1, tr("通知视场角"), [this] { notifyFov(); });
    add(4, 0, tr("跟踪中心"), [this] { adjustTrackCenter(); });

    setDevice(nullptr);
}

void M2508Controls::setDevice(DeviceContext* device)
{
    if (m_device) {
        disconnect(m_device->m2508(), nullptr, this, nullptr);
    }
    m_device = device && device->deviceConfig().usesM2508() ? device : nullptr;
    m_commands->setEnabled(canSend(m_device));
    m_jogSettings->setEnabled(canSend(m_device));
    if (!m_device) return;

    auto* channel = m_device->m2508();
    emit feedbackStatusChanged(m_device->deviceConfig().turntableIpEnabled ? channel->status() : tr("转台 IP 已禁用"));
    connect(channel, &M2508Channel::statusChanged, this, &M2508Controls::feedbackStatusChanged);
    connect(channel, &M2508Channel::feedbackReceived, this, [this](const M2508Turntable::Feedback& state) {
        const QString code = QStringLiteral("0x%1").arg(state.mode, 2, 16, QLatin1Char('0'));
        QString modeName;
        switch (state.mode) {
        case 0x01: modeName = tr("使能模式"); break;
        case 0x02: modeName = tr("禁能模式"); break;
        case 0x03: modeName = tr("周扫搜索模式"); break;
        case 0x07: modeName = tr("位置指向模式"); break;
        case 0x08: modeName = tr("位置点动模式"); break;
        case 0x09: modeName = tr("速度点动模式"); break;
        default: modeName = tr("未知模式"); break;
        }
        const DisplayFeedback feedback {
            tr("%1°").arg(state.pan, 0, 'f', 4),
            tr("%1°").arg(state.tilt, 0, 'f', 4),
            tr("%1°/s").arg(state.panSpeed, 0, 'f', 2),
            tr("%1°/s").arg(state.tiltSpeed, 0, 'f', 2),
            faults(state.panFaults, false),
            faults(state.tiltFaults, true),
            tr("%1（%2）").arg(modeName, code)
        };
        emit feedbackDisplayed(feedback);
    });
    applyJog();
}

void M2508Controls::applyJog()
{
    const bool position = m_jogMode->currentIndex() == 1;
    m_jogValueLabel->setText(position ? tr("点动步长") : tr("点动速度"));
    m_jogValue->setSuffix(position ? tr(" °") : tr(" °/s"));
    if (m_device) m_device->setM2508Jog(position, m_jogValue->value());
}

void M2508Controls::scan()
{
    const auto device = m_device;
    CommandDialog dialog(tr("周扫搜索"), this);
    auto* speed = numberField(M2508Turntable::signedMinimum, M2508Turntable::signedMaximum, tr(" °/s"));
    speed->setValue(1.0);
    dialog.add(tr("方位速度"), speed);
    if (dialog.confirm() && device == m_device && canSend(device))
        device->m2508()->send(&M2508Turntable::scan, speed->value());
}

void M2508Controls::velocity()
{
    const auto device = m_device;
    CommandDialog dialog(tr("速度模式"), this);
    auto* pan = numberField(M2508Turntable::signedMinimum, M2508Turntable::signedMaximum, tr(" °/s"));
    auto* tilt = numberField(M2508Turntable::signedMinimum, M2508Turntable::signedMaximum, tr(" °/s"));
    dialog.add(tr("方位速度"), pan);
    dialog.add(tr("俯仰速度"), tilt);
    if (dialog.confirm() && device == m_device && canSend(device))
        device->m2508()->send(&M2508Turntable::velocity, pan->value(), tilt->value());
}

void M2508Controls::setZero()
{
    const auto device = m_device;
    CommandDialog dialog(tr("设置零位"), this);
    auto* panReference = new QCheckBox(tr("方位基准置零"));
    auto* tiltReference = new QCheckBox(tr("俯仰基准置零"));
    auto* pan = new QCheckBox(tr("方位置零"));
    auto* tilt = new QCheckBox(tr("左俯仰置零"));
    for (auto* field : {panReference, tiltReference, pan, tilt}) dialog.add({}, field);
    if (dialog.confirm() && device == m_device && canSend(device) &&
        (panReference->isChecked() || tiltReference->isChecked() || pan->isChecked() || tilt->isChecked()))
        device->m2508()->send(&M2508Turntable::setZero, panReference->isChecked(), tiltReference->isChecked(),
                             pan->isChecked(), tilt->isChecked());
}

void M2508Controls::notifyFov()
{
    const auto device = m_device;
    CommandDialog dialog(tr("通知视场角"), this);
    auto* visiblePan = numberField(0, 360, tr(" °"));
    auto* visibleTilt = numberField(0, 360, tr(" °"));
    auto* infraredPan = numberField(0, 360, tr(" °"));
    auto* infraredTilt = numberField(0, 360, tr(" °"));
    dialog.add(tr("白光方位"), visiblePan);
    dialog.add(tr("白光俯仰"), visibleTilt);
    dialog.add(tr("红外方位"), infraredPan);
    dialog.add(tr("红外俯仰"), infraredTilt);
    if (dialog.confirm() && device == m_device && canSend(device))
        device->m2508()->send(&M2508Turntable::notifyFov, visiblePan->value(), visibleTilt->value(),
                             infraredPan->value(), infraredTilt->value());
}

void M2508Controls::adjustTrackCenter()
{
    const auto device = m_device;
    CommandDialog dialog(tr("跟踪中心"), this);
    auto* camera = new QComboBox;
    camera->addItem(tr("白光"), 1);
    camera->addItem(tr("红外"), 2);
    auto* direction = new QComboBox;
    using Direction = M2508Turntable::Direction;
    direction->addItem(tr("居中"), static_cast<int>(Direction::Stop));
    direction->addItem(tr("左"), static_cast<int>(Direction::Left));
    direction->addItem(tr("右"), static_cast<int>(Direction::Right));
    direction->addItem(tr("上"), static_cast<int>(Direction::Up));
    direction->addItem(tr("下"), static_cast<int>(Direction::Down));
    dialog.add(tr("通道"), camera);
    dialog.add(tr("调整方向"), direction);
    if (dialog.confirm() && device == m_device && canSend(device))
        device->m2508()->send(&M2508Turntable::adjustTrackCenter, camera->currentData().toInt(),
                             static_cast<Direction>(direction->currentData().toInt()));
}
