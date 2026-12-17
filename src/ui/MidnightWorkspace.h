#pragma once
#include <QElapsedTimer>
#include <QImage>
#include <QTimer>
#include <QWidget>

class QFrame;
class QGridLayout;
class QLabel;
class QVBoxLayout;

// The two windows share one panel geometry, including when the user switches
// sites or the controls either side of the title change visibility.
class MidnightWorkspace final : public QWidget {
public:
    explicit MidnightWorkspace(QWidget *parent);
    QVBoxLayout *navigation;
    QVBoxLayout *content;
    QFrame *header;
    QLabel *title;
    void setHeaderAction(QWidget *action, Qt::Alignment side);

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void showEvent(QShowEvent *) override;
    void hideEvent(QHideEvent *) override;
    bool eventFilter(QObject *, QEvent *) override;

private:
    void animate();
    void syncTimer();
    void prepareImage();
    void renderWaves();
    QWidget *surface = nullptr;
    QFrame *sidebar;
    QGridLayout *heading;
    QTimer timer;
    QElapsedTimer elapsed;
    QElapsedTimer activity;
    QPointF lastTarget;
    QImage waves;
    QPointF pointer;
    double seconds = 0;
};
