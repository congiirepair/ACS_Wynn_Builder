#include "Graph.h"
#include <QMouseEvent>
#include <QPainter>
#include <QToolTip>

namespace Wifi {

QWidget *makePlot(Lab *lab, bool trend) {
    struct Canvas final : QWidget {
        Lab *lab; bool time; QList<Hit> hits; double hoverX = -1;
        Canvas(Lab *l, bool t) : QWidget(nullptr), lab(l), time(t) {
            setMouseTracking(true); setMinimumHeight(154);
        }
        void paintEvent(QPaintEvent *) override {
            QPainter p(this); p.setRenderHint(QPainter::Antialiasing);
            p.setPen(QPen(QColor("#293C51"), 1)); p.setBrush(QColor("#0C1726"));
            p.drawRoundedRect(QRectF(rect()).adjusted(.5, .5, -.5, -.5), 10, 10);
            hits.clear(); const QRectF r = QRectF(rect()).adjusted(10, 7, -10, -7);
            if (time) {
                drawTrend(p, r, lab);
                if (hoverX >= 0) timeCursor(p, r, lab, hoverX);
            } else drawBands(p, r, lab, hits);
        }
        void mouseMoveEvent(QMouseEvent *e) override {
            if (time) { hoverX = e->position().x(); update(); return; }
            for (int i = int(hits.size()); i-- > 0;)
                if (hits[i].box.contains(e->position())) {
                    QToolTip::showText(e->globalPosition().toPoint(), hits[i].tip.toHtmlEscaped(), this);
                    setCursor(Qt::PointingHandCursor);
                    return;
                }
            QToolTip::hideText(); unsetCursor();
        }
        void leaveEvent(QEvent *) override { hoverX = -1; update(); }
        void mousePressEvent(QMouseEvent *e) override {
            if (e->button() != Qt::LeftButton) return;
            for (int i = int(hits.size()); i-- > 0;) {
                if (!hits[i].box.contains(e->position())) continue;
                for (int row = 0; row < lab->net->rowCount(); ++row) {
                    auto *it = lab->net->item(row, 0);
                    if (it && it->data(Qt::UserRole).toString() == hits[i].id) {
                        lab->net->setCurrentCell(row, 0); lab->net->selectRow(row);
                        lab->focusRadio();
                        update();
                        return;
                    }
                }
            }
        }
    };
    return new Canvas(lab, trend);
}

} // namespace Wifi
