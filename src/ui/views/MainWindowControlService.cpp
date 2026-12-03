#include "MainWindowControlService.h"
#include "../main/MainPresenter.h"
#include "../../infrastructure/pelcodprotocol.h"
#include "../../infrastructure/configmanager.h"
#include "../../service/DeviceManager.h"
#include "../../service/DeviceContext.h"
#include <QSlider>
#include <QSpinBox>
#include <QPushButton>
#include <QCheckBox>
#include <QLineEdit>
#include <QComboBox>
#include <QTextEdit>
#include <QPlainTextEdit>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QKeyEvent>
#include <QIntValidator>
#include <QMessageBox>
#include <QStatusBar>
#include <QStyle>
#include <QTimer>

namespace {
// 电机电流显示文本：
//   STM32(TMC)：上报值 0-31 为电流档位，按 (level+1)/32*IFS_RMS 换算为 mA
//   MODBUS：上报值本身即 mA
QString motorCurrentText(int level, bool tmc)
{
    if (!tmc)
        return QString::number(level) + QStringLiteral(" mA");
    constexpr double kIfsRms = 1.77;   // A，按驱动板改；不确定就实测校准
    const double ma = (level + 1) / 32.0 * kIfsRms * 1000.0;
    return QString::number(qRound(ma)) + QStringLiteral(" mA");
}
} // namespace

MainWindowControlService::MainWindowControlService(QObject* parent)
    : QObject(parent)
{
}

void MainWindowControlService::setup(const ControlWidgets& widgets, ConfigManager* cfg,
                                     MainPresenter* presenter,
                                     std::function<bool()> requireConnected,
                                     std::function<bool()> requireMotorReady)
{
    m_w = widgets;
    m_cfg = cfg;
    m_presenter = presenter;
    m_requireConnected = requireConnected;
    m_requireMotorReady = requireMotorReady;

    qApp->installEventFilter(this);

    // ── 云台速度控制 ──
    auto currentDevCfg = [this]() -> DeviceConfig* {
        auto* ctx = DeviceManager::instance().getDevice(m_presenter->currentDeviceId());
        return ctx ? &ctx->deviceConfig() : nullptr;
    };
    m_w.sliderSpeed->setValue(currentDevCfg() ? currentDevCfg()->panSpeed : 63);
    m_w.spinSpeed->setValue(currentDevCfg() ? currentDevCfg()->panSpeed : 63);
    connect(m_w.sliderSpeed, &QSlider::valueChanged, m_w.spinSpeed, &QSpinBox::setValue);
    connect(m_w.spinSpeed, QOverload<int>::of(&QSpinBox::valueChanged), m_w.sliderSpeed, &QSlider::setValue);
    connect(m_w.spinSpeed, QOverload<int>::of(&QSpinBox::valueChanged), this, [this, currentDevCfg](int val) {
        if (auto* cfg = currentDevCfg()) {
            cfg->panSpeed = static_cast<quint8>(val);
            cfg->tiltSpeed = static_cast<quint8>(val);
        }
    });

    // ── 镜头控制 ──
    auto connectLensBtn = [&](QPushButton* btn, int op) {
        connect(btn, &QPushButton::pressed, this, [this, op]() {
            if (!m_requireConnected()) return;
            m_presenter->lensMove(op);
        });
        connect(btn, &QPushButton::released, this, [this]() {
            if (!m_presenter->isDeviceConnected()) return;
            m_presenter->lensStop();
        });
    };
    connectLensBtn(m_w.zoomIn, 0);
    connectLensBtn(m_w.zoomOut, 1);
    connectLensBtn(m_w.focusIn, 2);
    connectLensBtn(m_w.focusOut, 3);

    // ── 镜头速度控制 ──
    m_w.sliderZoomSpeed->setValue(currentDevCfg() ? currentDevCfg()->zoomSpeed : 5);
    m_w.spinZoomSpeed->setValue(currentDevCfg() ? currentDevCfg()->zoomSpeed : 5);
    connect(m_w.sliderZoomSpeed, &QSlider::valueChanged, m_w.spinZoomSpeed, &QSpinBox::setValue);
    connect(m_w.spinZoomSpeed, QOverload<int>::of(&QSpinBox::valueChanged), m_w.sliderZoomSpeed, &QSlider::setValue);
    connect(m_w.spinZoomSpeed, QOverload<int>::of(&QSpinBox::valueChanged), this, [this, currentDevCfg](int val) {
        if (auto* cfg = currentDevCfg())
            cfg->zoomSpeed = static_cast<quint8>(val);
    });

    // ── 预置位控制 ──
    connect(m_w.callPreset, &QPushButton::clicked, m_presenter, &MainPresenter::on_btnCallPreset_clicked);
    connect(m_w.setPreset, &QPushButton::clicked, m_presenter, &MainPresenter::on_btnSetPreset_clicked);
    connect(m_w.delPreset, &QPushButton::clicked, m_presenter, &MainPresenter::on_btnDelPreset_clicked);
    connect(m_w.ptzReset, &QPushButton::clicked, m_presenter, &MainPresenter::on_btnPtzReset_clicked);

    // ── 附加功能开关 ──
    connect(m_w.checkDigitalZoom, &QCheckBox::toggled, m_presenter, &MainPresenter::onCheckDigitalZoomToggled);
    connect(m_w.checkAutoZoom, &QCheckBox::toggled, m_presenter, &MainPresenter::onCheckAutoZoomToggled);
    connect(m_w.checkCaptureUpload, &QCheckBox::toggled, m_presenter, &MainPresenter::onCheckCaptureUploadToggled);
    connect(m_w.checkPosReset, &QCheckBox::toggled, m_presenter, &MainPresenter::onCheckPosResetToggled);

    // ── 雨刷电机控制 ──
    connect(m_w.btnWiperStart, &QPushButton::clicked, m_presenter, &MainPresenter::onWiperStart);
    connect(m_w.btnWiperStop, &QPushButton::clicked, m_presenter, &MainPresenter::onWiperStop);

    connect(m_w.btnWiperLeft, &QPushButton::pressed, m_presenter, &MainPresenter::onWiperJogLeft);
    connect(m_w.btnWiperLeft, &QPushButton::released, m_presenter, &MainPresenter::onWiperJogStop);
    connect(m_w.btnWiperRight, &QPushButton::pressed, m_presenter, &MainPresenter::onWiperJogRight);
    connect(m_w.btnWiperRight, &QPushButton::released, m_presenter, &MainPresenter::onWiperJogStop);

    connect(m_w.btnWiperZeroCalib, &QPushButton::clicked, m_presenter, &MainPresenter::onWiperZeroCalib);
    connect(m_w.btnWiperMode, &QPushButton::clicked, m_presenter, &MainPresenter::onWiperMode);
    connect(m_w.btnWiperSilent, &QPushButton::clicked, m_presenter, &MainPresenter::onWiperSilent);
    const auto onWiperCurrentEdited = [this]() {
        if (!m_requireMotorReady()) return;
        // 提交期复校验：QValidator 允许为空中间态，需在真正下发前拦住非法/空值
        const auto acceptable = [](QLineEdit* le) {
            return le && le->isEnabled() && le->hasAcceptableInput();
        };
        QString inputError;
        QLineEdit* invalidEdit = nullptr;
        if (!acceptable(m_w.editWiperRunCurrent)) {
            invalidEdit = m_w.editWiperRunCurrent;
            inputError = m_motorProtocol == "STM32-TCP-V4.0"
                ? QStringLiteral("运行电流请输入 0～31 的整数。")
                : QStringLiteral("运行电流请输入 0～2000 的整数（mA）。");
        } else if (m_motorProtocol == "STM32-TCP-V4.0") {
            if (!acceptable(m_w.editWiperHoldCurrent)) {
                invalidEdit = m_w.editWiperHoldCurrent;
                inputError = QStringLiteral("保持电流不能为空，请输入 0～31 的整数。三个参数需填写完整后一起提交。");
            } else if (!acceptable(m_w.editWiperHoldDelay)) {
                invalidEdit = m_w.editWiperHoldDelay;
                inputError = QStringLiteral("保持延迟不能为空，请输入 0～15 的整数。三个参数需填写完整后一起提交。");
            }
        }
        if (!inputError.isEmpty()) {
            QMessageBox::warning(m_w.editWiperRunCurrent->window(), QStringLiteral("输入错误"),
                                 inputError);
            if (invalidEdit) invalidEdit->setFocus();
            return;
        }
        m_presenter->onWiperCurrentSet();
        // MODBUS：下发固化后回读实际电流刷新仪表盘
        if (m_motorProtocol == "MODBUS-RTU")
            QTimer::singleShot(200, this, [this]() { m_presenter->readMotorCurrent(); });
        const QString msg = (m_motorProtocol == "STM32-TCP-V4.0")
            ? QString("正在下发电流: 运行%1 保持%2 延迟%3")
                  .arg(m_w.editWiperRunCurrent->text())
                  .arg(m_w.editWiperHoldCurrent->text())
                  .arg(m_w.editWiperHoldDelay->text())
            : QString("正在下发电流: 运行%1 mA")
                  .arg(m_w.editWiperRunCurrent->text());
        m_w.statusbar->showMessage(msg, 3000);
    };
    // 电流设置：仅回车确认才下发（编辑途中失焦不发送）
    connect(m_w.editWiperRunCurrent, &QLineEdit::returnPressed, this, onWiperCurrentEdited);
    connect(m_w.editWiperHoldCurrent, &QLineEdit::returnPressed, this, onWiperCurrentEdited);
    connect(m_w.editWiperHoldDelay, &QLineEdit::returnPressed, this, onWiperCurrentEdited);

    // ── 电机信号转发 ──
    connect(m_presenter, &MainPresenter::motorModeChanged, this, [this](bool isManual) {
        m_motorManual = isManual;
        updateMotorModeLabel();
    });
    connect(m_presenter, &MainPresenter::motorSerialErrorOccurred, this, [this](const QString& msg) {
        if (m_w.editMotorMode) m_w.editMotorMode->setText("故障");
        qWarning() << "电机串口错误:" << msg;
    });
    connect(m_presenter, &MainPresenter::motorTcpErrorOccurred, this, [this](const QString& msg) {
        if (m_w.editMotorMode) m_w.editMotorMode->setText("故障");
        qWarning() << "电机TCP错误:" << msg;
    });
    connect(m_presenter, &MainPresenter::motorSilentChanged, this, [this](bool isSilent) {
        // 设备每次 motor_ack 都带 silent，仅在真正变化时才更新按钮并提示，避免刷屏
        if (m_motorSilent == isSilent) return;
        m_w.btnWiperSilent->setText(isSilent ? "狂暴模式" : "静音模式");
        m_motorSilent = isSilent;
        updateMotorModeLabel();
        m_w.statusbar->showMessage(isSilent
            ? "电机已切换为：静音模式 (StealthChop)"
            : "电机已切换为：狂暴模式 (SpreadCycle)", 3000);
    });
    // 仪表盘电机参数：电机上报 motor_ack(run/hold/iholddelay) → 只读显示
    // STM32(TMC) 上报的是电流档位，换算为 mA 显示；MODBUS 上报的已是 mA。
    connect(m_presenter, &MainPresenter::motorCurrentChanged, this,
            [this](int run, int hold, int delay) {
        const bool tmc = (m_motorProtocol == "STM32-TCP-V4.0");
        if (m_w.editMotorRunCurrent && run >= 0)
            m_w.editMotorRunCurrent->setText(motorCurrentText(run, tmc));
        // hold/delay 为负表示协议不适用（如 MODBUS 仅运行电流），保持原样
        if (m_w.editMotorHoldCurrent && hold >= 0)
            m_w.editMotorHoldCurrent->setText(motorCurrentText(hold, tmc));
        if (m_w.editMotorHoldDelay && delay >= 0)
            m_w.editMotorHoldDelay->setText(QString::number(delay) + QStringLiteral(" 档"));
    });
}

void MainWindowControlService::updateMotorModeLabel()
{
    if (!m_w.editMotorMode) return;
    m_w.editMotorMode->setText(m_motorManual
        ? (m_motorSilent ? "手动/静音" : "手动/狂暴")
        : (m_motorSilent ? "自动/静音" : "自动/狂暴"));
}

void MainWindowControlService::updateMotorButtons()
{
    // 从当前设备获取协议（未连接也可用其配置），否则用全局默认
    QString protocol = m_cfg->motorProtocol();
    DeviceContext* ctx = DeviceManager::instance().getDevice(m_presenter->currentDeviceId());
    if (ctx) {
        protocol = ctx->deviceConfig().motorProtocol;
    }
    bool isModbus = (protocol == "MODBUS-RTU");
    bool isTcp = (protocol == "STM32-TCP-V4.0");
    bool isPelco = (protocol == "Pelco-D");

    m_motorProtocol = protocol;
    const bool holdSupported = isTcp;
    if (m_w.editWiperHoldCurrent) m_w.editWiperHoldCurrent->setEnabled(holdSupported);
    if (m_w.editWiperHoldDelay) m_w.editWiperHoldDelay->setEnabled(holdSupported);
    if (m_w.editWiperRunCurrent) {
        m_w.editWiperRunCurrent->setPlaceholderText(holdSupported ? QStringLiteral("0-31")
                                                                  : QStringLiteral("0-2000"));
        // 运行电流范围随协议变化：STM32 → 0-31，其它 → 0-2000
        // 复用已有 validator（避免每次重建泄漏），仅在缺失时新建
        const int lo = 0;
        const int hi = holdSupported ? 31 : 2000;
        if (auto* iv = qobject_cast<QIntValidator*>(
                const_cast<QValidator*>(m_w.editWiperRunCurrent->validator()))) {
            iv->setRange(lo, hi);
        } else {
            m_w.editWiperRunCurrent->setValidator(new QIntValidator(lo, hi, m_w.editWiperRunCurrent));
        }
        if (!holdSupported) {
            if (m_w.editWiperHoldCurrent) m_w.editWiperHoldCurrent->clear();
            if (m_w.editWiperHoldDelay) m_w.editWiperHoldDelay->clear();
        }
    }

    bool othersEnabled = !isPelco;
    m_w.btnWiperLeft->setEnabled(othersEnabled);
    m_w.btnWiperRight->setEnabled(othersEnabled);
    m_w.btnWiperZeroCalib->setEnabled(othersEnabled);
    m_w.btnWiperMode->setEnabled(othersEnabled);
    m_w.btnWiperSilent->setEnabled(isTcp);

    if (isModbus && m_presenter->isMotorSerialOpen()) {
        m_presenter->checkMotorMode();
        // 切到 MODBUS 协议时读取实际电流（寄存器 0x000D）刷新仪表盘
        m_presenter->readMotorCurrent();
    }
}

void MainWindowControlService::refreshStyle(QWidget* w)
{
    w->style()->unpolish(w);
    w->style()->polish(w);
}

// ============================================================================
// 键盘快捷键过滤器
// 依照界面快捷键方案响应云台上下左右、变焦/聚焦、预置位、AI模式、速度与补光
// ============================================================================
bool MainWindowControlService::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease) {
        auto* ke = static_cast<QKeyEvent*>(event);
        if (handleKeyEvent(ke)) {
            return true;
        }
    } else if (event->type() == QEvent::WindowDeactivate) {
        // 窗口失焦时重置按键状态并停止运动，防止失控
        if (!m_pressedPtzKeys.isEmpty()) {
            m_pressedPtzKeys.clear();
            if (m_presenter) m_presenter->ptzStop();
        }
        if (!m_pressedLensKeys.isEmpty()) {
            m_pressedLensKeys.clear();
            if (m_presenter) m_presenter->lensStop();
        }
    }
    return QObject::eventFilter(watched, event);
}

bool MainWindowControlService::handleKeyEvent(QKeyEvent* ke)
{
    // 活动模态对话框时不拦截快捷键
    if (QApplication::activeModalWidget()) {
        return false;
    }

    // 输入框聚焦时不拦截快捷键，保证正常文本输入
    QWidget* focusW = QApplication::focusWidget();
    if (focusW && (focusW->inherits("QLineEdit") ||
                   focusW->inherits("QTextEdit") ||
                   focusW->inherits("QPlainTextEdit") ||
                   focusW->inherits("QAbstractSpinBox"))) {
        return false;
    }

    const int key = ke->key();
    const bool isPress = (ke->type() == QEvent::KeyPress);
    const bool isRelease = (ke->type() == QEvent::KeyRelease);

    // ── 1. 云台方向控制：W/S/A/D 及 方向键 (W:↑, S:↓, A:←, D:→) ──
    if (key == Qt::Key_W || key == Qt::Key_S || key == Qt::Key_A || key == Qt::Key_D ||
        key == Qt::Key_Up || key == Qt::Key_Down || key == Qt::Key_Left || key == Qt::Key_Right) {
        if (ke->isAutoRepeat()) return true;

        if (isPress) {
            m_pressedPtzKeys.insert(key);
        } else if (isRelease) {
            m_pressedPtzKeys.remove(key);
        }
        updatePtzDirection();
        return true;
    }

    // ── 2. 镜头变焦控制：Q: 变焦+, E: 变焦- ──
    if (key == Qt::Key_Q || key == Qt::Key_E) {
        if (ke->isAutoRepeat()) return true;

        if (isPress) {
            if (!m_requireConnected()) return true;
            m_pressedLensKeys.insert(key);
            m_presenter->lensMove(key == Qt::Key_Q ? 0 : 1);
        } else if (isRelease) {
            m_pressedLensKeys.remove(key);
            if (m_pressedLensKeys.isEmpty()) {
                m_presenter->lensStop();
            }
        }
        return true;
    }

    // ── 3. 镜头聚焦控制：F: 聚焦+, G: 聚焦- ──
    if (key == Qt::Key_F || key == Qt::Key_G) {
        if (ke->isAutoRepeat()) return true;

        if (isPress) {
            if (!m_requireConnected()) return true;
            m_pressedLensKeys.insert(key);
            m_presenter->lensMove(key == Qt::Key_F ? 2 : 3);
        } else if (isRelease) {
            m_pressedLensKeys.remove(key);
            if (m_pressedLensKeys.isEmpty()) {
                m_presenter->lensStop();
            }
        }
        return true;
    }

    // 以下为单次触发操作：仅响应按下且非自动重发
    if (!isPress || ke->isAutoRepeat()) {
        return false;
    }

    // ── 4. 1-4 快捷预置位 (F1 ~ F4) ──
    if (key >= Qt::Key_F1 && key <= Qt::Key_F4) {
        int preset = key - Qt::Key_F1 + 1;
        m_presenter->callPresetDirect(preset);
        return true;
    }

    // ── 5. AI 工作模式切换快捷键 ──
    // U: 关闭AI, Z: 目标识别, X: 自动跟踪, T: 点选跟踪, R: 框选跟踪
    int targetMode = -1;
    if (key == Qt::Key_U) targetMode = 0;      // 关闭AI
    else if (key == Qt::Key_Z) targetMode = 1; // 目标识别
    else if (key == Qt::Key_X) targetMode = 2; // 自动跟踪
    else if (key == Qt::Key_T) targetMode = 3; // 点选跟踪
    else if (key == Qt::Key_R) targetMode = 4; // 框选跟踪

    if (targetMode != -1) {
        if (m_w.comboWorkMode) {
            m_w.comboWorkMode->setCurrentIndex(targetMode);
        }
        return true;
    }

    // ── 6. 云台速度微调：C: 速度-, V: 速度+ ──
    if (key == Qt::Key_C) {
        if (m_w.spinSpeed) {
            int val = qMax(m_w.spinSpeed->minimum(), m_w.spinSpeed->value() - 5);
            m_w.spinSpeed->setValue(val);
        }
        return true;
    }
    if (key == Qt::Key_V) {
        if (m_w.spinSpeed) {
            int val = qMin(m_w.spinSpeed->maximum(), m_w.spinSpeed->value() + 5);
            m_w.spinSpeed->setValue(val);
        }
        return true;
    }

    // ── 7. 补光控制：J: 补光开, K: 补光关 ──
    if (key == Qt::Key_J) {
        m_presenter->setLight(true);
        return true;
    }
    if (key == Qt::Key_K) {
        m_presenter->setLight(false);
        return true;
    }

    return false;
}

void MainWindowControlService::updatePtzDirection()
{
    if (!m_presenter->requirePtzReady()) {
        m_pressedPtzKeys.clear();
        return;
    }

    bool up = m_pressedPtzKeys.contains(Qt::Key_W) || m_pressedPtzKeys.contains(Qt::Key_Up);
    bool down = m_pressedPtzKeys.contains(Qt::Key_S) || m_pressedPtzKeys.contains(Qt::Key_Down);
    bool left = m_pressedPtzKeys.contains(Qt::Key_A) || m_pressedPtzKeys.contains(Qt::Key_Left);
    bool right = m_pressedPtzKeys.contains(Qt::Key_D) || m_pressedPtzKeys.contains(Qt::Key_Right);

    // 抵消冲突按键（如同时按 W 和 S）
    if (up && down) { up = false; down = false; }
    if (left && right) { left = false; right = false; }

    // 组合对角线与正向移动
    if (up && left) {
        m_presenter->ptzMove(static_cast<int>(PtzDir::UpLeft));
    } else if (up && right) {
        m_presenter->ptzMove(static_cast<int>(PtzDir::UpRight));
    } else if (down && left) {
        m_presenter->ptzMove(static_cast<int>(PtzDir::DownLeft));
    } else if (down && right) {
        m_presenter->ptzMove(static_cast<int>(PtzDir::DownRight));
    } else if (up) {
        m_presenter->ptzMove(static_cast<int>(PtzDir::Up));
    } else if (down) {
        m_presenter->ptzMove(static_cast<int>(PtzDir::Down));
    } else if (left) {
        m_presenter->ptzMove(static_cast<int>(PtzDir::Left));
    } else if (right) {
        m_presenter->ptzMove(static_cast<int>(PtzDir::Right));
    } else {
        m_presenter->ptzStop();
    }
}
