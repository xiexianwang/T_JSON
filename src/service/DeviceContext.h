#ifndef DEVICECONTEXT_H
#define DEVICECONTEXT_H

#include <QObject>
#include <memory>
#include <QString>
#include <QByteArray>
#include "core/DeviceState.h"
#include "core/DeviceTypes.h"
#include "core/DeviceConfig.h"
#include "infrastructure/tjsonclient.h"
#include "infrastructure/devicecontroller.h"
#include "infrastructure/rtspthread.h"
#include "infrastructure/ptzforwarder.h"
#include "infrastructure/M2508Channel.h"
#include "infrastructure/configmanager.h"
#include <QTimer>

class MotorFirmwareUpdater;

// ============================================================================
// DeviceContext - 设备运行时上下文 (聚合根)
// 代表一个真实物理设备的所有控制模块与状态。
// 只对外暴露设备业务 API 与状态，不再公开底层组件
// (TJsonClient / DeviceController / RtspThread / PtzForwarder)。
// ============================================================================
class DeviceContext : public QObject
{
    Q_OBJECT
public:
    explicit DeviceContext(const QString& deviceId, ConfigManager* cfg, const DeviceConfig& devCfg, QObject *parent = nullptr);
    ~DeviceContext() override;

    QString deviceId() const { return m_deviceId; }
    void setSessionGeneration(quint64 generation) { m_sessionGeneration = generation; }
    quint64 sessionGeneration() const { return m_sessionGeneration; }

    // PipShow 映射表：combo 索引 → 设备实际值
    static int pipShowToComboIndex(int pipShow) { return DeviceState::pipShowToComboIndex(pipShow); }

    // ================= 生命周期与状态 =================
    enum class State {
        Active,
        ShuttingDown,
        Stopped
    };
    struct ShutdownResult {
        bool alreadyStopped = false;
        bool rtspStopped = false;
        bool ptzStopped = false;
        bool motorStopped = false;
        bool networkStopped = false;
        QString error;

        bool succeeded() const
        {
            return error.isEmpty() && rtspStopped && ptzStopped
                && motorStopped && networkStopped;
        }
    };

    ShutdownResult shutdown();
    State lifecycleState() const { return m_lifecycleState; }
    bool isActive() const { return m_lifecycleState == State::Active; }

    // ================= 连接与网络 =================
    void connectDevice(const QString& ip, quint16 port);   // 建立 TCP 连接
    void disconnectDevice();                               // 完整停止（网络+视频+电机+PTZ 转发）
    void disconnectNetwork();                              // 仅断开 TCP（停止自动重连）
    bool isConnected() const;                              // TCP 是否已连接
    bool isConnecting() const;                             // 是否正在连接/重连（尚未建立）

    // ================= 视频流 =================
    void startVideo(const QString& url);
    void stopVideo();
    bool isVideoRunning() const;
    bool isVideoHealthy() const;                            // 是否在持续收帧（健康）
    RtspThread::Stats videoStats() const;                   // RTSP 会话统计快照

    // ================= 云台控制 (Pelco-D) =================
    void ptzMove(PtzDir dir);
    void ptzStop();
    void ptzMoveTo(double pan, double tilt);
    void ptzSetZero();
    void updateM2508Channel();
    void closeM2508Channel();
    M2508Channel* m2508() const { return m_m2508; }
    QString m2508AngleServerStatus() const { return m_m2508->angleServerStatus(); }
    void setM2508Jog(bool position, double value);

    // ================= 镜头控制 =================
    void lensZoomIn(int target);
    void lensZoomOut(int target);
    void lensFocusIn(int target);
    void lensFocusOut(int target);
    void lensStop();

    // ================= 48M-Tofu7 参数 =================
    void queryTofu7Params();                        // 查询 48M-Tofu7 参数 (0x0C)
    QString requestM2508RecognitionIpSync();
    void setTofu7Params(const DeviceState::TofuParams& p);   // 设置 48M-Tofu7 参数 (0x0D)

    // ================= 图像参数 / 工作模式 / 算法 / 显示 =================
    void queryImageParams();
    void setWorkMode(int mode);
    void setAlgoModel(int model);
    void setDisplayMode(int mode);
    void setLocation(const QString& lat, const QString& lon);

    // ================= 附加功能开关 =================
    void setDigitalZoom(bool enable);
    void setAutoZoom(bool enable);
    void setCaptureUpload(bool enable);
    void posReset(bool enable);
    void setLight(bool enable);

    // ================= 框选/点选跟踪 =================
    void setPointTrack(int centerX, int centerY);
    void setBoxTrack(int centerX, int centerY, int width, int height);

    // ================= 预置位 =================
    void setPreset(int preset);
    void callPreset(int preset);
    void delPreset(int preset);

    // ================= 电机通道管理 =================
    bool openMotorSerial(const QString& portName);
    void closeMotorSerial();
    bool isMotorSerialOpen() const;
    void openMotorTcp();
    void closeMotorTcp();
    bool isMotorTcpOpen() const;

    // ================= 雨刷电机控制 =================
    void motorStart();
    void motorStop();
    void motorWiperStop();
    void motorReturnZero();
    void motorJogLeft();
    void motorJogRight();
    void motorZeroCalib();
    void motorCheckMode();
    void motorReadCurrent();
    void motorToggleMode();
    void motorToggleSilentMode();
    void motorSetCurrent(int run, int hold, int delay);
    void upgradeMotorFirmware(const QString& ip, quint16 port, const QByteArray& package);
    bool isMotorFirmwareUpgrading() const;

    // ================= PTZ 转发服务 =================
    void startPtzForwarder();
    void setPtzOffsets(double panOffset, double tiltOffset);
    void flushZeroPosition();

    // ================= 设备配置 =================
    DeviceConfig& deviceConfig() { return m_devCfg; }
    const DeviceConfig& deviceConfig() const { return m_devCfg; }
    void setDeviceConfig(const DeviceConfig& cfg) { m_devCfg = cfg; }

    // ================= 状态 =================
    DeviceState* state() const { return m_state.get(); }

signals:
    void m2508AngleServerStatusChanged(const QString& status);
    // 底层电机/指令日志信号转发（经 DeviceContext 收口，View 不直连底层）
    void commandSent(const QString& serialType, const QByteArray& data);
    void motorModeResult(bool isManual);
    void motorSilentResult(bool isSilent);
    void motorCurrentResult(int run, int hold, int delay);
    void motorSerialError(const QString& msg);
    void motorTcpError(const QString& msg);
    void motorFirmwareProgress(int percent, const QString& message);
    void motorFirmwareFinished(bool success, const QString& message);
    void rtspStatsChanged(const RtspThread::Stats& stats);
    void tofu7ParamsReceived(const DeviceState::TofuParams& params);   // 48M-Tofu7 参数上报

private:
    QString m2508SyncTarget() const;
    void syncM2508RecognitionIp(const QJsonObject& params);
    QString m_m2508SyncAttempt;
    quint64 m_m2508SyncRevision = 0;
    QString m_deviceId;
    quint64 m_sessionGeneration = 0;
    ConfigManager* m_cfg;
    DeviceConfig m_devCfg;

    // 底层驱动与组件（聚合根内部持有，不对外暴露）
    State m_lifecycleState = State::Active;
    TJsonClient* m_tcp;
    DeviceController* m_motor;
    RtspThread* m_video;
    PtzForwarder* m_ptz;
    M2508Channel* m_m2508;
    bool m_m2508PositionJog = false;
    bool m_m2508ManualMove = false;
    double m_m2508JogValue = 1.0;
    QTimer* m_sysParamTimer;
    QTimer* m_aiCleanupTimer;
    MotorFirmwareUpdater* m_firmwareUpdater = nullptr;
    bool m_restoreMotorTcpAfterUpgrade = false;
    void setupTimers();

    // 设备数据状态
    std::shared_ptr<DeviceState> m_state;
};

#endif // DEVICECONTEXT_H
