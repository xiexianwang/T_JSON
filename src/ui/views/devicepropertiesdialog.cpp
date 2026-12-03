#include "devicepropertiesdialog.h"
#include "rainsensorcalibrationdialog.h"
#include "wheelredirectfilter.h"
#include "service/DeviceContext.h"
#include "infrastructure/M2508Turntable.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QFormLayout>
#include <QGroupBox>
#include <QComboBox>
#include <QLineEdit>
#include <QRegularExpression>
#include <QRegularExpressionValidator>
#include <QSpinBox>
#include <QDoubleSpinBox>
#include <QAbstractSpinBox>
#include <QEvent>
#include <QCheckBox>
#include <QMessageBox>
#include <QPushButton>
#include <QDialogButtonBox>
#include <QLabel>
#include <QScrollArea>
#include <QSerialPortInfo>
#include <QFileDialog>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QNetworkInterface>
#include <QProgressDialog>
#include <QPointer>

namespace {
// 协议无取消指令；升级过程中禁止 Esc/关闭进度窗口中断传输。
class FirmwareProgressDialog : public QProgressDialog {
public:
    explicit FirmwareProgressDialog(QWidget* parent) : QProgressDialog(parent) {
        setCancelButton(nullptr);
        setWindowFlag(Qt::WindowCloseButtonHint, false);
        setWindowModality(Qt::ApplicationModal);
        setMinimumDuration(0);
        setAutoClose(false);
        setAutoReset(false);
        setRange(0, 100);
        setWindowTitle(QStringLiteral("电机固件升级"));
    }
    void reject() override {}
};
}

DevicePropertiesDialog::DevicePropertiesDialog(const QString& deviceIp, DeviceConfig* cfg,
                                               DeviceContext* ctx, QWidget* parent)
    : QDialog(parent)
    , m_deviceIp(deviceIp)
    , m_cfg(cfg)
    , m_ctx(ctx)
{
    setWindowTitle(QStringLiteral("设备属性 - %1").arg(deviceIp));
    setMinimumWidth(460);
    setWindowFlags(windowFlags() & ~Qt::WindowContextHelpButtonHint);
    setupUi();
    loadFromConfig();
    // 滚轮只作用于滚动区域：悬停在任意输入控件上时，滚轮滚动面板而非改值。
    WheelRedirectFilter::install(m_scroll, this);
    connect(m_comboMotorProtocol, &QComboBox::currentTextChanged, this, &DevicePropertiesDialog::updateProtocolControls);
    // 48M-Tofu7 参数：已连接则查询设备并回填（弹窗事件循环期间异步到达）
    if (m_ctx) {
        connect(m_ctx, &DeviceContext::tofu7ParamsReceived, this,
                [this](const DeviceState::TofuParams& p) { fillTofuFields(p); });
        if (m_ctx->isConnected())
            m_ctx->queryTofu7Params();
    }
    updateProtocolControls();
}

void DevicePropertiesDialog::fillTofuFields(const DeviceState::TofuParams& p)
{
    m_spinTofu7PixSize->setValue(p.pixSize7);
    m_spinTofu7MinFocal->setValue(p.minFocal7);
    m_spinTofu6PixSize->setValue(p.pixSize6);
    m_spinTofu6MinFocal->setValue(p.minFocal6);
    m_spinTofu6ExpectedSize->setValue(p.expectedSize6);
    m_spinTofu6ZeroOffsetX->setValue(p.zeroOffsetX6);
    m_spinTofu6ZeroOffsetY->setValue(p.zeroOffsetY6);
    m_editPtzSerialIp->setText(p.ptzSerialServerAddr);
    if (!p.tofu6Ip.isEmpty()) m_editTofu6Ip->setText(p.tofu6Ip);
}

DeviceState::TofuParams DevicePropertiesDialog::tofuFieldsToParams() const
{
    DeviceState::TofuParams p;
    p.pixSize7 = m_spinTofu7PixSize->value();
    p.minFocal7 = m_spinTofu7MinFocal->value();
    p.pixSize6 = m_spinTofu6PixSize->value();
    p.minFocal6 = m_spinTofu6MinFocal->value();
    p.expectedSize6 = m_spinTofu6ExpectedSize->value();
    p.zeroOffsetX6 = m_spinTofu6ZeroOffsetX->value();
    p.zeroOffsetY6 = m_spinTofu6ZeroOffsetY->value();
    p.ptzSerialServerAddr = m_editPtzSerialIp->text().trimmed();
    p.tofu6Ip = m_editTofu6Ip->text().trimmed();
    return p;
}

void DevicePropertiesDialog::setupUi()
{
    auto* mainLayout = new QVBoxLayout(this);

    // 把内容放进滚动区域，避免弹窗过高
    auto* scroll = new QScrollArea(this);
    m_scroll = scroll;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setStyleSheet(QStringLiteral("background: transparent;"));
    auto* content = new QWidget();
    content->setStyleSheet(QStringLiteral("background: transparent;"));
    auto* contentLayout = new QVBoxLayout(content);
    contentLayout->setContentsMargins(0, 0, 0, 0);
    scroll->setWidget(content);
    mainLayout->addWidget(scroll);

    // ── 电机配置 ──
    auto* motorGroup = new QGroupBox(QStringLiteral("电机配置"));
    auto* motorLayout = new QFormLayout(motorGroup);

    m_checkMotorSerialEnabled = new QCheckBox(QStringLiteral("启用串口"));
    motorLayout->addRow(m_checkMotorSerialEnabled);

    m_checkMotorIpEnabled = new QCheckBox(QStringLiteral("启用 TCP"));
    motorLayout->addRow(m_checkMotorIpEnabled);

    m_comboMotorProtocol = new QComboBox();
    m_comboMotorProtocol->addItems({"Pelco-D", "MODBUS-RTU", "STM32-TCP-V4.0"});
    motorLayout->addRow(QStringLiteral("协议:"), m_comboMotorProtocol);

    m_comboMotorCommandChannel = new QComboBox();
    m_comboMotorCommandChannel->addItems({"Pelco-D", "串口"});
    motorLayout->addRow(QStringLiteral("指令通道:"), m_comboMotorCommandChannel);

    m_comboMotorComPort = new QComboBox();
    for (const auto& info : QSerialPortInfo::availablePorts())
        m_comboMotorComPort->addItem(info.portName());
    motorLayout->addRow(QStringLiteral("串口号:"), m_comboMotorComPort);

    m_editMotorTcpIp = new QLineEdit();
    motorLayout->addRow(QStringLiteral("TCP IP:"), m_editMotorTcpIp);

    m_spinMotorTcpPort = new QSpinBox();
    m_spinMotorTcpPort->setRange(1, 65535);
    motorLayout->addRow(QStringLiteral("TCP 端口:"), m_spinMotorTcpPort);

    m_buttonMotorFirmware = new QPushButton(QStringLiteral("电机固件升级…"));
    m_buttonMotorFirmware->setObjectName(QStringLiteral("buttonMotorFirmwareUpgrade"));
    m_buttonMotorFirmware->setToolTip(QStringLiteral("通过电机 TCP 地址上传 ota_pack.py 生成的升级包"));
    motorLayout->addRow(m_buttonMotorFirmware);
    connect(m_buttonMotorFirmware, &QPushButton::clicked,
            this, &DevicePropertiesDialog::onUpgradeMotorFirmware);

    auto* rainCalibration = new QPushButton(QStringLiteral("雨量传感器校准…"));
    rainCalibration->setObjectName(QStringLiteral("buttonRainSensorCalibration"));
    motorLayout->addRow(rainCalibration);
    connect(rainCalibration, &QPushButton::clicked, this, [this] {
        if (m_ctx && m_ctx->isMotorFirmwareUpgrading()) {
            QMessageBox::warning(this, tr("雨量传感器校准"), tr("电机正在升级，请在升级完成后重试。"));
            return;
        }
        QHostAddress address;
        const auto ip = m_editMotorTcpIp->text().trimmed();
        if (!address.setAddress(ip) || address.protocol() != QAbstractSocket::IPv4Protocol
            || address.isNull() || address.isMulticast() || ip == QStringLiteral("255.255.255.255")) {
            QMessageBox::warning(this, tr("雨量传感器校准"), tr("请输入有效的电机 TCP IPv4 地址。"));
            return;
        }
        RainSensorCalibrationDialog dialog(ip, quint16(m_spinMotorTcpPort->value()), this);
        dialog.exec();
    });

    contentLayout->addWidget(motorGroup);

    // ── 转台配置 ──
    auto* ptzGroup = new QGroupBox(QStringLiteral("转台配置"));
    auto* ptzLayout = new QFormLayout(ptzGroup);

    m_comboPtzProtocol = new QComboBox();
    m_comboPtzProtocol->addItems({"Pelco-D", "LPP", "N-MD", "M2508"});
    ptzLayout->addRow(tr("协议"), m_comboPtzProtocol);

    m_checkTurntableIpEnabled = new QCheckBox(QStringLiteral("启用转台 IP"));
    auto* turntableStatus = new QLabel(tr("未连接"));
    turntableStatus->setWordWrap(true);
    ptzLayout->addRow(m_checkTurntableIpEnabled, turntableStatus);

    m_editM2508Host = new QLineEdit;
    m_spinM2508Port = new QSpinBox;
    m_spinM2508Port->setRange(1, 65535);
    ptzLayout->addRow(tr("转台 IP"), m_editM2508Host);
    ptzLayout->addRow(tr("转台端口"), m_spinM2508Port);

    m_checkSerialServerEnabled = new QCheckBox(QStringLiteral("启用串口服务器"));
    auto* mockServerStatus = new QLabel(tr("未连接"));
    mockServerStatus->setWordWrap(true);
    ptzLayout->addRow(m_checkSerialServerEnabled, mockServerStatus);

    m_comboM2508BindIp = new QComboBox;
    m_comboM2508BindIp->addItem(tr("自动（优先同网段有线网卡）"), QString());
    for (const auto& nic : QNetworkInterface::allInterfaces()) {
        if (!nic.flags().testFlag(QNetworkInterface::IsUp) || nic.flags().testFlag(QNetworkInterface::IsLoopBack))
            continue;
        for (const auto& addr : nic.addressEntries()) {
            if (addr.ip().protocol() != QAbstractSocket::IPv4Protocol) continue;
            const QString ip = addr.ip().toString();
            m_comboM2508BindIp->addItem(QStringLiteral("%1 — %2").arg(nic.humanReadableName(), ip), ip);
        }
    }
    ptzLayout->addRow(tr("通信网卡"), m_comboM2508BindIp);

    auto* localIpDisplay = new QLineEdit;
    localIpDisplay->setReadOnly(true);
    localIpDisplay->setToolTip(tr("模拟串口服务器和 M2508 通信使用同一个本机 IP。"));
    ptzLayout->addRow(tr("模拟串口服务器 IP"), localIpDisplay);

    m_editSerialIp = new QLineEdit();
    ptzLayout->addRow(QStringLiteral("串口服务器 IP:"), m_editSerialIp);

    m_spinSerialPort = new QSpinBox();
    m_spinSerialPort->setRange(1, 65535);
    ptzLayout->addRow(QStringLiteral("串口服务器端口:"), m_spinSerialPort);

    m_spinMockServerPort = new QSpinBox();
    m_spinMockServerPort->setRange(1, 65535);
    ptzLayout->addRow(QStringLiteral("Mock 端口:"), m_spinMockServerPort);
    m_spinM2508MockPort = new QSpinBox;
    m_spinM2508MockPort->setRange(1, 65535);
    ptzLayout->addRow(tr("模拟串口服务器端口"), m_spinM2508MockPort);

    m_spinPtzAddress = new QSpinBox();
    m_spinPtzAddress->setRange(1, 255);
    ptzLayout->addRow(tr("地址"), m_spinPtzAddress);

    m_spinPtzPanOffset = new QDoubleSpinBox();
    m_spinPtzPanOffset->setRange(-360.0, 360.0);
    m_spinPtzPanOffset->setDecimals(2);
    m_spinPtzPanOffset->setSingleStep(0.5);
    ptzLayout->addRow(QStringLiteral("Pan 偏移 (°):"), m_spinPtzPanOffset);

    m_spinPtzTiltOffset = new QDoubleSpinBox();
    m_spinPtzTiltOffset->setRange(-360.0, 360.0);
    m_spinPtzTiltOffset->setDecimals(2);
    m_spinPtzTiltOffset->setSingleStep(0.5);
    ptzLayout->addRow(QStringLiteral("Tilt 偏移 (°):"), m_spinPtzTiltOffset);

    m_checkSoftwarePtzCalibration = new QCheckBox(QStringLiteral("软件标定"));
    ptzLayout->addRow(m_checkSoftwarePtzCalibration);

    m_spinPanSpeed = new QSpinBox();
    m_spinPanSpeed->setRange(0, 63);
    ptzLayout->addRow(QStringLiteral("水平速度:"), m_spinPanSpeed);

    m_spinTiltSpeed = new QSpinBox();
    m_spinTiltSpeed->setRange(0, 63);
    ptzLayout->addRow(QStringLiteral("垂直速度:"), m_spinTiltSpeed);

    const auto updateLocalIp = [this, localIpDisplay] {
        if (m_comboPtzProtocol->currentText() != QStringLiteral("M2508")) return;
        const QString bindIp = m_comboM2508BindIp->currentData().toString();
        const auto ip = bindIp.isEmpty()
            ? M2508Turntable::localAddressFor(QHostAddress(m_editM2508Host->text().trimmed()),
                                             static_cast<quint16>(m_spinM2508Port->value()))
            : QHostAddress(bindIp);
        localIpDisplay->setText(ip.isNull() ? tr("未检测到") : ip.toString());
    };
    connect(m_comboPtzProtocol, &QComboBox::currentTextChanged, this, updateLocalIp);
    connect(m_editM2508Host, &QLineEdit::textChanged, this, updateLocalIp);
    connect(m_spinM2508Port, &QSpinBox::valueChanged, this, updateLocalIp);
    connect(m_comboM2508BindIp, &QComboBox::currentIndexChanged, this, updateLocalIp);
    const QList<QWidget*> m2508Fields = {m_editM2508Host, m_spinM2508Port, m_comboM2508BindIp, localIpDisplay,
                                         m_spinM2508MockPort};
    const QList<QWidget*> legacyFields = {m_editSerialIp, m_spinSerialPort, m_spinMockServerPort, m_spinPanSpeed, m_spinTiltSpeed,
                                          m_spinPtzPanOffset, m_spinPtzTiltOffset, m_checkSoftwarePtzCalibration};
    const auto updatePtzFields = [this, ptzLayout, m2508Fields, legacyFields, turntableStatus, mockServerStatus]() {
        const bool m2508 = m_comboPtzProtocol->currentText() == QStringLiteral("M2508");
        for (auto* field : m2508Fields) ptzLayout->setRowVisible(field, m2508);
        for (auto* field : legacyFields) ptzLayout->setRowVisible(field, !m2508);
        turntableStatus->setVisible(m2508);
        mockServerStatus->setVisible(m2508);
        m_checkSerialServerEnabled->setText(m2508 ? tr("启用模拟串口服务器")
                                                 : tr("启用串口服务器"));
        qobject_cast<QLabel*>(ptzLayout->labelForField(m_spinPtzAddress))
            ->setText(m2508 ? tr("Pelco-D 反馈地址") : tr("地址"));
    };
    if (m_ctx && m_ctx->deviceConfig().usesM2508()) {
        turntableStatus->setText(m_ctx->m2508()->status());
        mockServerStatus->setText(m_ctx->m2508AngleServerStatus());
        connect(m_ctx->m2508(), &M2508Channel::statusChanged, turntableStatus, &QLabel::setText);
        connect(m_ctx, &DeviceContext::m2508AngleServerStatusChanged, mockServerStatus, &QLabel::setText);
    }
    connect(m_comboPtzProtocol, &QComboBox::currentTextChanged, this, updatePtzFields);
    updatePtzFields();
    contentLayout->addWidget(ptzGroup);

    // ── 镜头配置 ──
    auto* lensGroup = new QGroupBox(QStringLiteral("镜头配置"));
    auto* lensLayout = new QFormLayout(lensGroup);

    m_comboVisProtocol = new QComboBox();
    m_comboVisProtocol->addItems({"VISCA", "Pelco-D"});
    lensLayout->addRow(QStringLiteral("可见光协议:"), m_comboVisProtocol);

    m_spinVisAddress = new QSpinBox();
    m_spinVisAddress->setRange(1, 255);
    lensLayout->addRow(QStringLiteral("可见光地址:"), m_spinVisAddress);

    m_comboIrProtocol = new QComboBox();
    m_comboIrProtocol->addItems({"Pelco-D", "IRAY"});
    lensLayout->addRow(QStringLiteral("红外协议:"), m_comboIrProtocol);

    m_spinIrAddress = new QSpinBox();
    m_spinIrAddress->setRange(1, 255);
    lensLayout->addRow(QStringLiteral("红外地址:"), m_spinIrAddress);

    m_spinZoomSpeed = new QSpinBox();
    m_spinZoomSpeed->setRange(0, 255);
    lensLayout->addRow(QStringLiteral("镜头速度:"), m_spinZoomSpeed);

    contentLayout->addWidget(lensGroup);

    // ── 光学与相机参数 ──
    auto* camGroup = new QGroupBox(QStringLiteral("光学与相机参数"));
    auto* camLayout = new QFormLayout(camGroup);

    m_editVisResolution = new QLineEdit();
    m_editVisResolution->setPlaceholderText(QStringLiteral("2688x1520"));
    m_editVisResolution->setValidator(
        new QRegularExpressionValidator(QRegularExpression(QStringLiteral("^\\d{1,5}x\\d{1,5}$")),
                                        m_editVisResolution));
    camLayout->addRow(QStringLiteral("可见光分辨率:"), m_editVisResolution);

    m_spinIrPixelSize = new QDoubleSpinBox();
    m_spinIrPixelSize->setRange(0.1, 50.0);
    m_spinIrPixelSize->setDecimals(2);
    m_spinIrPixelSize->setSuffix(QStringLiteral(" μm"));
    camLayout->addRow(QStringLiteral("红外像元尺寸:"), m_spinIrPixelSize);

    m_editIrResolution = new QLineEdit();
    m_editIrResolution->setPlaceholderText(QStringLiteral("640x512"));
    m_editIrResolution->setValidator(
        new QRegularExpressionValidator(QRegularExpression(QStringLiteral("^\\d{1,5}x\\d{1,5}$")),
                                        m_editIrResolution));
    camLayout->addRow(QStringLiteral("红外分辨率:"), m_editIrResolution);

    m_spinIrMinFocal = new QDoubleSpinBox();
    m_spinIrMinFocal->setRange(1.0, 1000.0);
    m_spinIrMinFocal->setSuffix(QStringLiteral(" mm"));
    camLayout->addRow(QStringLiteral("红外最小焦距:"), m_spinIrMinFocal);
    m_spinTofu6MinFocalOverride = new QDoubleSpinBox;
    m_spinTofu6MinFocalOverride->setRange(0.0, 1000.0);
    m_spinTofu6MinFocalOverride->setDecimals(2);
    m_spinTofu6MinFocalOverride->setSingleStep(0.1);
    m_spinTofu6MinFocalOverride->setSuffix(QStringLiteral(" mm"));
    m_spinTofu6MinFocalOverride->setSpecialValueText(tr("自动"));
    m_spinTofu6MinFocalOverride->setToolTip(tr("用于上位机计算，自动模式使用设备上报或默认值。"));
    camLayout->addRow(tr("Tofu6 本地最小焦距"), m_spinTofu6MinFocalOverride);

    contentLayout->addWidget(camGroup);

    // ── 48M-Tofu7 参数（设备上报 / 下发） ──
    auto* tofuGroup = new QGroupBox(QStringLiteral("48M-Tofu7 参数"));
    auto* tofuLayout = new QFormLayout(tofuGroup);

    m_comboVisCameraModel = new QComboBox();
    m_comboVisCameraModel->addItems({"Tofu6", "Tofu7"});
    tofuLayout->addRow(QStringLiteral("可见光相机型号:"), m_comboVisCameraModel);

    auto* ipValidator = new QRegularExpressionValidator(
        QRegularExpression(QStringLiteral("^\\d{1,3}(\\.\\d{1,3}){3}$")), this);
    m_editM2508Host->setValidator(ipValidator);

    m_spinTofu7PixSize = new QDoubleSpinBox();
    m_spinTofu7PixSize->setRange(0.1, 50.0);
    m_spinTofu7PixSize->setDecimals(1);
    m_spinTofu7PixSize->setSuffix(QStringLiteral(" μm"));
    tofuLayout->addRow(QStringLiteral("Tofu7 像元尺寸:"), m_spinTofu7PixSize);

    m_spinTofu7MinFocal = new QSpinBox();
    m_spinTofu7MinFocal->setRange(1, 1000);
    m_spinTofu7MinFocal->setSuffix(QStringLiteral(" mm"));
    tofuLayout->addRow(QStringLiteral("Tofu7 最小焦距:"), m_spinTofu7MinFocal);

    m_spinTofu6PixSize = new QDoubleSpinBox();
    m_spinTofu6PixSize->setRange(0.1, 50.0);
    m_spinTofu6PixSize->setDecimals(1);
    m_spinTofu6PixSize->setSuffix(QStringLiteral(" μm"));
    tofuLayout->addRow(QStringLiteral("Tofu6 像元尺寸:"), m_spinTofu6PixSize);

    m_spinTofu6MinFocal = new QSpinBox();
    m_spinTofu6MinFocal->setRange(1, 1000);
    m_spinTofu6MinFocal->setSuffix(QStringLiteral(" mm"));
    tofuLayout->addRow(QStringLiteral("Tofu6 最小焦距:"), m_spinTofu6MinFocal);

    m_spinTofu6ExpectedSize = new QSpinBox();
    m_spinTofu6ExpectedSize->setRange(0, 100000);
    tofuLayout->addRow(QStringLiteral("Tofu6 期望像素:"), m_spinTofu6ExpectedSize);

    m_spinTofu6ZeroOffsetX = new QDoubleSpinBox();
    m_spinTofu6ZeroOffsetX->setRange(-180.0, 180.0);
    m_spinTofu6ZeroOffsetX->setDecimals(1);
    m_spinTofu6ZeroOffsetX->setSuffix(QStringLiteral(" °"));
    tofuLayout->addRow(QStringLiteral("Tofu6 零位水平偏移:"), m_spinTofu6ZeroOffsetX);

    m_spinTofu6ZeroOffsetY = new QDoubleSpinBox();
    m_spinTofu6ZeroOffsetY->setRange(-180.0, 180.0);
    m_spinTofu6ZeroOffsetY->setDecimals(1);
    m_spinTofu6ZeroOffsetY->setSuffix(QStringLiteral(" °"));
    tofuLayout->addRow(QStringLiteral("Tofu6 零位垂直偏移:"), m_spinTofu6ZeroOffsetY);

    m_editPtzSerialIp = new QLineEdit();
    m_editPtzSerialIp->setPlaceholderText(tr("未读到识别板地址"));
    m_editPtzSerialIp->setValidator(ipValidator);
    auto* syncIpButton = new QPushButton(tr("立即同步"));
    auto* ipRow = new QHBoxLayout;
    ipRow->addWidget(m_editPtzSerialIp, 1);
    ipRow->addWidget(syncIpButton);
    tofuLayout->addRow(QStringLiteral("云台串口服务器 IP:"), ipRow);
    connect(syncIpButton, &QPushButton::clicked, this, [this] {
        const QString error = m_ctx ? m_ctx->requestM2508RecognitionIpSync()
                                    : tr("请先连接识别板的 T-JSON 通道。");
        if (!error.isEmpty()) QMessageBox::warning(this, tr("同步串口服务器 IP"), error);
        else QMessageBox::information(this, tr("同步串口服务器 IP"),
            tr("已发起同步，请查看此栏读回的识别板地址。"));
    });
    const auto updateRecognitionIpField = [this, syncIpButton] {
        const bool automatic = m_comboPtzProtocol->currentText() == QStringLiteral("M2508") &&
            m_checkTurntableIpEnabled->isChecked() && m_checkSerialServerEnabled->isChecked() &&
            m_spinM2508MockPort->value() == DeviceConfig::recognitionBoardPort;
        m_editPtzSerialIp->setReadOnly(automatic);
        syncIpButton->setVisible(automatic);
        m_editPtzSerialIp->setToolTip(automatic ? tr("TCP 26 监听成功后自动同步，显示识别板上报的地址。") : QString());
    };
    connect(m_comboPtzProtocol, &QComboBox::currentTextChanged, this, updateRecognitionIpField);
    connect(m_checkTurntableIpEnabled, &QCheckBox::toggled, this, updateRecognitionIpField);
    connect(m_checkSerialServerEnabled, &QCheckBox::toggled, this, updateRecognitionIpField);
    connect(m_spinM2508MockPort, &QSpinBox::valueChanged, this, updateRecognitionIpField);
    updateRecognitionIpField();

    m_editTofu6Ip = new QLineEdit();
    m_editTofu6Ip->setPlaceholderText(QStringLiteral("192.168.1.200"));
    m_editTofu6Ip->setValidator(ipValidator);
    tofuLayout->addRow(QStringLiteral("Tofu6 相机 IP:"), m_editTofu6Ip);

    contentLayout->addWidget(tofuGroup);

    // ── 视觉测距参考尺寸 ──
    auto* refGroup = new QGroupBox(QStringLiteral("视觉测距参考尺寸"));
    auto* refLayout = new QFormLayout(refGroup);
    auto makeRefSpin = []() {
        auto* s = new QDoubleSpinBox();
        s->setRange(0.1, 100.0);
        s->setDecimals(2);
        s->setSingleStep(0.05);
        s->setSuffix(QStringLiteral(" m"));
        return s;
    };
    m_spinRef_2_161 = makeRefSpin(); refLayout->addRow(QStringLiteral("人:"), m_spinRef_2_161);
    m_spinRef_2_162 = makeRefSpin(); refLayout->addRow(QStringLiteral("车:"), m_spinRef_2_162);
    m_spinRef_3_163 = makeRefSpin(); refLayout->addRow(QStringLiteral("船:"), m_spinRef_3_163);
    m_spinRef_4_164 = makeRefSpin(); refLayout->addRow(QStringLiteral("无人机:"), m_spinRef_4_164);
    m_spinRef_5_161 = makeRefSpin(); refLayout->addRow(QStringLiteral("飞机:"), m_spinRef_5_161);
    m_spinRef_5_162 = makeRefSpin(); refLayout->addRow(QStringLiteral("直升机:"), m_spinRef_5_162);
    m_spinRef_6_163 = makeRefSpin(); refLayout->addRow(QStringLiteral("鸟:"), m_spinRef_6_163);

    contentLayout->addWidget(refGroup);

    // ── 附加功能开关 ──
    auto* switchesGroup = new QGroupBox(QStringLiteral("附加功能开关"));
    auto* switchesLayout = new QGridLayout(switchesGroup);
    m_checkDigitalZoom = new QCheckBox(QStringLiteral("数字变倍"));
    m_checkAutoZoom = new QCheckBox(QStringLiteral("自动变倍"));
    m_checkCaptureUpload = new QCheckBox(QStringLiteral("抓拍上传"));
    m_checkPosReset = new QCheckBox(QStringLiteral("位置复位"));
    switchesLayout->addWidget(m_checkDigitalZoom, 0, 0);
    switchesLayout->addWidget(m_checkAutoZoom, 0, 1);
    switchesLayout->addWidget(m_checkCaptureUpload, 1, 0);
    switchesLayout->addWidget(m_checkPosReset, 1, 1);

    contentLayout->addWidget(switchesGroup);

    // ── 按钮 ──
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, this, &DevicePropertiesDialog::onAccepted);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    mainLayout->addWidget(buttons);
}

void DevicePropertiesDialog::loadFromConfig()
{
    m_checkMotorSerialEnabled->setChecked(m_cfg->motorSerialEnabled);
    m_checkMotorIpEnabled->setChecked(m_cfg->motorIpEnabled);
    m_comboMotorProtocol->setCurrentText(m_cfg->motorProtocol);
    m_comboMotorCommandChannel->setCurrentText(m_cfg->motorCommandChannel);
    m_comboMotorComPort->setCurrentText(m_cfg->motorComPort);
    m_editMotorTcpIp->setText(m_cfg->motorTcpIp);
    m_spinMotorTcpPort->setValue(m_cfg->motorTcpPort);

    m_checkSerialServerEnabled->setChecked(m_cfg->serialServerEnabled);
    m_checkTurntableIpEnabled->setChecked(m_cfg->turntableIpEnabled);
    m_editSerialIp->setText(m_cfg->serialIp);
    m_spinSerialPort->setValue(m_cfg->serialPort);
    m_spinMockServerPort->setValue(m_cfg->mockServerPort);
    m_spinM2508MockPort->setValue(m_cfg->m2508MockPort);
    m_spinPtzPanOffset->setValue(m_cfg->ptzPanOffset);
    m_spinPtzTiltOffset->setValue(m_cfg->ptzTiltOffset);
    m_checkSoftwarePtzCalibration->setChecked(m_cfg->softwarePtzCalibrationEnabled);

    m_comboPtzProtocol->setCurrentText(m_cfg->ptzProtocol);
    m_editM2508Host->setText(m_cfg->m2508Host);
    m_spinM2508Port->setValue(m_cfg->m2508Port);
    int nicIndex = m_comboM2508BindIp->findData(m_cfg->m2508BindIp);
    if (nicIndex < 0) {
        m_comboM2508BindIp->addItem(tr("%1（当前不可用）").arg(m_cfg->m2508BindIp), m_cfg->m2508BindIp);
        nicIndex = m_comboM2508BindIp->count() - 1;
    }
    m_comboM2508BindIp->setCurrentIndex(nicIndex);
    m_spinPtzAddress->setValue(m_cfg->ptzAddress);
    m_spinPanSpeed->setValue(m_cfg->panSpeed);
    m_spinTiltSpeed->setValue(m_cfg->tiltSpeed);

    m_comboVisProtocol->setCurrentText(m_cfg->visProtocol);
    m_spinVisAddress->setValue(m_cfg->visAddress);
    m_comboIrProtocol->setCurrentText(m_cfg->irProtocol);
    m_spinIrAddress->setValue(m_cfg->irAddress);
    m_spinZoomSpeed->setValue(m_cfg->zoomSpeed);

    m_editVisResolution->setText(QString("%1x%2").arg(m_cfg->visResX).arg(m_cfg->visResY));
    m_spinIrPixelSize->setValue(m_cfg->irPixelSize);
    m_editIrResolution->setText(QString("%1x%2").arg(m_cfg->irResX).arg(m_cfg->irResY));
    m_spinIrMinFocal->setValue(m_cfg->irMinFocal);
    m_spinTofu6MinFocalOverride->setValue(m_cfg->tofu6MinFocalOverride);

    // 48M-Tofu7 参数：优先显示设备最近上报值，否则用缺省
    m_comboVisCameraModel->setCurrentText(m_cfg->visCameraModel);
    if (m_ctx && m_ctx->state() && m_ctx->state()->hasTofuParams)
        fillTofuFields(m_ctx->state()->tofuParams);
    else
        fillTofuFields(DeviceState::TofuParams{});

    m_spinRef_2_161->setValue(m_cfg->targetRefSize(2, 0xA1));
    m_spinRef_2_162->setValue(m_cfg->targetRefSize(2, 0xA2));
    m_spinRef_3_163->setValue(m_cfg->targetRefSize(3, 0xA3));
    m_spinRef_4_164->setValue(m_cfg->targetRefSize(4, 0xA4));
    m_spinRef_5_161->setValue(m_cfg->targetRefSize(5, 0xA1));
    m_spinRef_5_162->setValue(m_cfg->targetRefSize(5, 0xA2));
    m_spinRef_6_163->setValue(m_cfg->targetRefSize(6, 0xA3));
    m_checkDigitalZoom->setChecked(m_cfg->digitalZoom);
    m_checkAutoZoom->setChecked(m_cfg->autoZoom);
    m_checkCaptureUpload->setChecked(m_cfg->captureUpload);
    m_checkPosReset->setChecked(m_cfg->posReset);
}

void DevicePropertiesDialog::saveToConfig()
{
    m_cfg->motorSerialEnabled = m_checkMotorSerialEnabled->isChecked();
    m_cfg->motorIpEnabled = m_checkMotorIpEnabled->isChecked();
    m_cfg->motorProtocol = m_comboMotorProtocol->currentText();
    m_cfg->motorCommandChannel = m_comboMotorCommandChannel->currentText();
    m_cfg->motorComPort = m_comboMotorComPort->currentText();
    m_cfg->motorTcpIp = m_editMotorTcpIp->text();
    m_cfg->motorTcpPort = static_cast<quint16>(m_spinMotorTcpPort->value());

    m_cfg->serialServerEnabled = m_checkSerialServerEnabled->isChecked();
    m_cfg->turntableIpEnabled = m_checkTurntableIpEnabled->isChecked();
    m_cfg->serialIp = m_editSerialIp->text();
    m_cfg->serialPort = static_cast<quint16>(m_spinSerialPort->value());
    m_cfg->mockServerPort = static_cast<quint16>(m_spinMockServerPort->value());
    m_cfg->m2508MockPort = static_cast<quint16>(m_spinM2508MockPort->value());
    m_cfg->ptzPanOffset = m_spinPtzPanOffset->value();
    m_cfg->ptzTiltOffset = m_spinPtzTiltOffset->value();
    m_cfg->softwarePtzCalibrationEnabled = m_checkSoftwarePtzCalibration->isChecked();

    m_cfg->ptzProtocol = m_comboPtzProtocol->currentText();
    m_cfg->m2508Host = m_editM2508Host->text().trimmed();
    m_cfg->m2508Port = static_cast<quint16>(m_spinM2508Port->value());
    m_cfg->m2508BindIp = m_comboM2508BindIp->currentData().toString();
    m_cfg->ptzAddress = static_cast<quint8>(m_spinPtzAddress->value());
    m_cfg->panSpeed = static_cast<quint8>(m_spinPanSpeed->value());
    m_cfg->tiltSpeed = static_cast<quint8>(m_spinTiltSpeed->value());

    m_cfg->visProtocol = m_comboVisProtocol->currentText();
    m_cfg->visAddress = static_cast<quint8>(m_spinVisAddress->value());
    m_cfg->irProtocol = m_comboIrProtocol->currentText();
    m_cfg->irAddress = static_cast<quint8>(m_spinIrAddress->value());
    m_cfg->zoomSpeed = static_cast<quint8>(m_spinZoomSpeed->value());

    m_cfg->visCameraModel = m_comboVisCameraModel->currentText();
    auto setRes = [](const QString& text, int& x, int& y) {
        auto p = text.split('x');
        if (p.size() == 2) { x = p[0].toInt(); y = p[1].toInt(); }
    };
    setRes(m_editVisResolution->text(), m_cfg->visResX, m_cfg->visResY);
    m_cfg->irPixelSize = m_spinIrPixelSize->value();
    m_cfg->irMinFocal = m_spinIrMinFocal->value();
    m_cfg->tofu6MinFocalOverride = m_spinTofu6MinFocalOverride->value();
    setRes(m_editIrResolution->text(), m_cfg->irResX, m_cfg->irResY);

    auto saveRef = [&](QDoubleSpinBox* s, int ml, int cc) {
        m_cfg->targetRefMap[(ml << 8) | cc] = s->value();
    };
    saveRef(m_spinRef_2_161, 2, 0xA1);
    saveRef(m_spinRef_2_162, 2, 0xA2);
    saveRef(m_spinRef_3_163, 3, 0xA3);
    saveRef(m_spinRef_4_164, 4, 0xA4);
    saveRef(m_spinRef_5_161, 5, 0xA1);
    saveRef(m_spinRef_5_162, 5, 0xA2);
    saveRef(m_spinRef_6_163, 6, 0xA3);

    m_cfg->digitalZoom = m_checkDigitalZoom->isChecked();
    m_cfg->autoZoom = m_checkAutoZoom->isChecked();
    m_cfg->captureUpload = m_checkCaptureUpload->isChecked();
    m_cfg->posReset = m_checkPosReset->isChecked();
}

void DevicePropertiesDialog::onAccepted()
{
    if (m_comboPtzProtocol->currentText() == QStringLiteral("M2508")) {
        const QHostAddress address(m_editM2508Host->text().trimmed());
        if (address.protocol() != QAbstractSocket::IPv4Protocol || address == QHostAddress::AnyIPv4 ||
            address == QHostAddress::Broadcast || address.isMulticast()) {
            QMessageBox::warning(this, tr("输入错误"), tr("请输入有效的控制板 IPv4 地址。"));
            m_editM2508Host->setFocus();
            return;
        }
    }
    // 提交期复校验：分辨率必须是 "宽x高" 形式（QValidator 允许空中间态）
    for (QLineEdit* le : {m_editVisResolution, m_editIrResolution}) {
        if (!le->hasAcceptableInput()) {
            QMessageBox::warning(this, QStringLiteral("输入错误"),
                                 QStringLiteral("分辨率格式应为 “宽x高”，例如 2688x1520。"));
            le->setFocus();
            return;
        }
    }
    saveToConfig();
    // 已连接时把 48M-Tofu7 参数下发设备（0x0D）
    if (m_ctx && m_ctx->isConnected()) {
        auto params = tofuFieldsToParams();
        if (!m_editPtzSerialIp->isReadOnly()) {
            m_ctx->setTofu7Params(params);
        } else if (m_ctx->state()->hasTofuParams) {
            const auto& oldConfig = m_ctx->deviceConfig();
            const auto* channel = m_ctx->m2508();
            const bool sameListener = channel->angleServerPort() == DeviceConfig::recognitionBoardPort &&
                oldConfig.m2508Host == m_cfg->m2508Host && oldConfig.m2508Port == m_cfg->m2508Port &&
                oldConfig.m2508BindIp == m_cfg->m2508BindIp;
            params.ptzSerialServerAddr = sameListener ? channel->angleServerIp()
                                                     : m_ctx->state()->tofuParams.ptzSerialServerAddr;
            m_ctx->setTofu7Params(params);
        }
    }
    accept();
}

void DevicePropertiesDialog::updateProtocolControls()
{
    QString protocol = m_comboMotorProtocol->currentText();
    bool isModbus = (protocol == "MODBUS-RTU");
    bool isTcp = (protocol == "STM32-TCP-V4.0");

    m_comboMotorComPort->setEnabled(isModbus);
    m_comboMotorCommandChannel->setEnabled(isModbus);
    m_editMotorTcpIp->setEnabled(isTcp);
    m_spinMotorTcpPort->setEnabled(isTcp);
    findChild<QPushButton*>(QStringLiteral("buttonRainSensorCalibration"))->setEnabled(isTcp);
    m_buttonMotorFirmware->setEnabled(isTcp && m_ctx && m_ctx->isActive()
                                      && !m_ctx->isMotorFirmwareUpgrading());
}

void DevicePropertiesDialog::onUpgradeMotorFirmware()
{
    QPointer<DeviceContext> context = m_ctx;
    if (!context || !context->isActive() || context->isMotorFirmwareUpgrading()) return;
    const QString ip = m_editMotorTcpIp->text().trimmed();
    QHostAddress address;
    if (!address.setAddress(ip) || address.protocol() != QAbstractSocket::IPv4Protocol
        || address.isNull() || address.isMulticast() || ip == QStringLiteral("255.255.255.255")) {
        QMessageBox::warning(this, tr("电机固件升级"), tr("请输入有效的电机 TCP IPv4 地址。"));
        return;
    }
    const quint16 port = quint16(m_spinMotorTcpPort->value());
    const QString path = QFileDialog::getOpenFileName(this, tr("选择电机固件升级包"), {},
                                                     tr("固件升级包 (*.bin)"));
    if (path.isEmpty() || !context) return;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() <= 32 || file.size() > 65568) {
        QMessageBox::warning(this, tr("电机固件升级"),
                             tr("无法读取升级包或文件大小不正确。请选择包含 32 字节文件头的 OTA 升级包。"));
        return;
    }
    const QByteArray package = file.readAll();
    if (QMessageBox::question(this, tr("确认电机固件升级"),
            tr("将向电机 %1:%2 上传 %3。\n升级期间电机会停止，成功后自动重启。请保持供电和网络连接。\n是否开始升级？")
                .arg(ip).arg(port).arg(QFileInfo(path).fileName()),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes || !context)
        return;

    FirmwareProgressDialog progress(this);
    bool success = false;
    QString result;
    const auto progressConnection = connect(context, &DeviceContext::motorFirmwareProgress, &progress,
        [&progress](int percent, const QString& message) {
            progress.setLabelText(message);
            progress.setValue(percent);
        });
    const auto finishConnection = connect(context, &DeviceContext::motorFirmwareFinished, &progress,
        [&](bool ok, const QString& message) {
            success = ok;
            result = message;
            progress.done(QDialog::Accepted);
        });
    const auto destroyConnection = connect(context, &QObject::destroyed, &progress, [&] {
        m_ctx = nullptr;
        result = tr("设备已移除，升级连接已关闭。");
        progress.done(QDialog::Rejected);
    });
    // 先进入弹窗事件循环，再启动，确保本地校验失败也能正常关闭进度窗口。
    QTimer::singleShot(0, &progress, [context, ip, port, package] {
        if (context) context->upgradeMotorFirmware(ip, port, package);
    });
    progress.exec();
    disconnect(progressConnection);
    disconnect(finishConnection);
    disconnect(destroyConnection);
    updateProtocolControls();
    if (success) QMessageBox::information(this, tr("电机固件升级"), result);
    else QMessageBox::warning(this, tr("电机固件升级"), result);
}
