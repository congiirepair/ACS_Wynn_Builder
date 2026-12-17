#pragma once
#include <QElapsedTimer>
#include <QPointer>
#include <QTimer>
#include <QWidget>
#include <functional>

class QLabel;

// Paint only over the main workspace. Input stays with the original widgets.
class TechChomp final : public QWidget {
    Q_OBJECT
public:
    TechChomp(QWidget *workspace, QLabel *version, std::function<bool()> busy,
              const QList<QWidget *> &excluded);
    ~TechChomp() override;
    enum Mode { Off, Cable, Chase };
    void setMode(Mode value);
    void stop();
    void play();
    bool running() const {
        return timer.isActive();
    }
    void renderFrame(QPainter &p, double t, QPointF target);
#ifdef ACS_FORM_CHECKS
    friend struct ChompChecks;
#endif
private:
    bool eventFilter(QObject *, QEvent *) override;
    void paintEvent(QPaintEvent *) override;
    void tick();
    void advance(double t, QPoint global);
    void restorePointer();
    void showMenu();
    bool eligible(QWidget *w) const;
    void updateTarget(double t, QPointF point);
    QPointer<QLabel> version;
    std::function<bool()> busy;
    QList<QPointer<QWidget>> excluded;
    QPointer<QWidget> masked;
    QCursor previous;
    bool hadCursor = false;
    QTimer timer;
    QElapsedTimer elapsed;
    QPixmap heads, suit;
    Mode mode = Cable;
    int count = 0, person = -1, corner = 0, dir = 1;
    QList<int> bag;
    bool pressed = false, locked = false;
    QPointF pointer, anchor, home, head;
    double hit = -1, last = 0;
};
