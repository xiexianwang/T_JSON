#ifndef PTZDIRECTIONWHEEL_H
#define PTZDIRECTIONWHEEL_H

#include <QWidget>

class PtzDirectionWheel : public QWidget
{
    Q_OBJECT
public:
    explicit PtzDirectionWheel(QWidget* parent = nullptr);
    void setDiagonalEnabled(bool enabled);

signals:
    void directionPressed(int direction);
    void directionReleased();
    void stopRequested();

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    bool event(QEvent* event) override;

private:
    int availableSectorAt(const QPointF& position) const;
    void setHoveredSector(int index);
    void releaseDirection();
    int m_pressed = -1;
    int m_hovered = -1;
    bool m_diagonalEnabled = true;
};

#endif
