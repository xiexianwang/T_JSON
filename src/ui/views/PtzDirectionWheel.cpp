#include "PtzDirectionWheel.h"
#include "infrastructure/pelcodprotocol.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QtMath>
#include <array>
#include <cmath>

namespace {
constexpr int diameter = 124;
constexpr double center = diameter / 2.0;
constexpr double outerRadius = center - 2.0;
constexpr double innerRadius = 22.0;
constexpr std::array directions = {
    PtzDir::Right, PtzDir::DownRight, PtzDir::Down, PtzDir::DownLeft,
    PtzDir::Left, PtzDir::UpLeft, PtzDir::Up, PtzDir::UpRight
};
const std::array arrows = {"→", "↘", "↓", "↙", "←", "↖", "↑", "↗"};

QRectF ring(double radius)
{
    return {center - radius, center - radius, radius * 2, radius * 2};
}
}

PtzDirectionWheel::PtzDirectionWheel(QWidget* parent)
    : QWidget(parent)
{
    setFixedSize(diameter, diameter);
    setAttribute(Qt::WA_Hover);
    setAccessibleName(tr("云台方向盘"));
    auto* stop = new QPushButton(this);
    stop->setObjectName(QStringLiteral("btnM2508Stop"));
    stop->setAccessibleName(tr("停止"));
    stop->setCursor(Qt::PointingHandCursor);
    stop->setToolTip(tr("立即停止转台运动"));
    stop->setIcon(QIcon(QStringLiteral(":/qss/stop.svg")));
    stop->setIconSize(QSize(16, 16));
    stop->setFixedSize(28, 28);
    stop->move((diameter - stop->width()) / 2, (diameter - stop->height()) / 2);
    connect(stop, &QPushButton::clicked, this, &PtzDirectionWheel::stopRequested);
}

void PtzDirectionWheel::setDiagonalEnabled(bool enabled)
{
    if (m_diagonalEnabled == enabled) return;
    releaseDirection();
    m_diagonalEnabled = enabled;
    setHoveredSector(underMouse() ? availableSectorAt(mapFromGlobal(QCursor::pos())) : -1);
    setToolTip(enabled ? QString() : tr("M2508 点动支持上、下、左、右。"));
    update();
}

void PtzDirectionWheel::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    QFont arrowFont = font();
    arrowFont.setPixelSize(18);
    painter.setFont(arrowFont);
    for (int index = 0; index < int(directions.size()); ++index) {
        const double angle = index * 45.0;
        QPainterPath sector;
        sector.arcMoveTo(ring(outerRadius), -angle + 21.0);
        sector.arcTo(ring(outerRadius), -angle + 21.0, -42.0);
        sector.arcTo(ring(innerRadius), -angle - 21.0, 42.0);
        sector.closeSubpath();

        const bool available = m_diagonalEnabled || index % 2 == 0;
        const bool hovered = available && index == m_hovered;
        painter.setPen(QColor(hovered ? "#8a8a8a" : available ? "#525252" : "#424242"));
        painter.setBrush(QColor(index == m_pressed ? "#626262" : hovered ? "#505050" : available ? "#383838" : "#333333"));
        painter.drawPath(sector);
        const double radians = qDegreesToRadians(angle);
        const double labelRadius = (outerRadius + innerRadius) / 2.0;
        const double x = center + labelRadius * std::cos(radians);
        const double y = center + labelRadius * std::sin(radians);
        painter.setPen(QColor(available ? "#f0f0f0" : "#626262"));
        painter.drawText(QRectF(x - 15, y - 15, 30, 30), Qt::AlignCenter, QString::fromUtf8(arrows[index]));
    }
}

void PtzDirectionWheel::mousePressEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton || m_pressed >= 0) return;
    const int index = availableSectorAt(event->position());
    if (index < 0) return;
    m_pressed = index;
    update();
    emit directionPressed(static_cast<int>(directions[index]));
}

int PtzDirectionWheel::availableSectorAt(const QPointF& position) const
{
    const QPointF delta = position - QPointF(center, center);
    const double distance = std::hypot(delta.x(), delta.y());
    if (distance < innerRadius || distance > outerRadius) return -1;
    const double angle = qRadiansToDegrees(std::atan2(delta.y(), delta.x()));
    const int sector = qRound(angle / 45.0);
    if (std::abs(angle - sector * 45.0) > 21.0) return -1;
    const int index = (sector + 8) % 8;
    return m_diagonalEnabled || index % 2 == 0 ? index : -1;
}

void PtzDirectionWheel::setHoveredSector(int index)
{
    if (m_hovered == index) return;
    m_hovered = index;
    if (index >= 0) setCursor(Qt::PointingHandCursor);
    else unsetCursor();
    update();
}

void PtzDirectionWheel::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton) releaseDirection();
}

bool PtzDirectionWheel::event(QEvent* event)
{
    if (event->type() == QEvent::HoverEnter || event->type() == QEvent::HoverMove)
        setHoveredSector(availableSectorAt(static_cast<QHoverEvent*>(event)->position()));
    else if (event->type() == QEvent::HoverLeave || event->type() == QEvent::Hide ||
             event->type() == QEvent::WindowDeactivate)
        setHoveredSector(-1);
    if (event->type() == QEvent::UngrabMouse || event->type() == QEvent::Hide ||
        event->type() == QEvent::WindowDeactivate)
        releaseDirection();
    return QWidget::event(event);
}

void PtzDirectionWheel::releaseDirection()
{
    if (m_pressed < 0) return;
    m_pressed = -1;
    update();
    emit directionReleased();
}
