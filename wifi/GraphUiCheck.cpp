#include "Graph.h"
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>

namespace Wifi {
bool graphUiCheck(Lab &w) {
    if (!w.plot || !w.net || !w.mini) return false;
    const QRectF area = QRectF(w.plot->rect()).adjusted(10, 7, -10, -7);
    QPixmap canvas(w.plot->size());
    canvas.fill(Qt::transparent);
    QPainter painter(&canvas);
    QList<Hit> hits;
    drawBands(painter, area, &w, hits);
    const bool bandTests = [&]() -> bool {
        const QList<Radio> top = leaders(&w);
        if (top.isEmpty()) return false;
        const Radio target = top.first();
        if (w.selected != target.bssid) return false;
        for (const Radio &r : w.filtered) {
            const int role = relation(target, r);
            bool seen = false;
            for (const Hit &hit : hits) {
                if (hit.id != r.bssid) continue;
                seen = true;
                if (hit.role != role) return false;
            }
            if (!seen) return false;
        }
        return hits.size() > w.filtered.size();
    }();
    painter.end();
    if (!bandTests) return false;
    const Hit *pick = nullptr;
    for (qsizetype i = 0; i < hits.size() && !pick; ++i) {
        if (hits[i].id == w.selected) continue;
        const QPointF c = hits[i].box.center();
        bool covered = false;
        for (qsizetype j = i + 1; j < hits.size(); ++j)
            if (hits[j].box.contains(c)) { covered = true; break; }
        if (!covered) pick = &hits[i];
    }
    if (!pick) return false;
    const QString wanted = pick->id, oldFocus = w.focusKey;
    const QPoint pt = pick->box.center().toPoint();
    w.plot->grab();
    QMouseEvent press(QEvent::MouseButtonPress, pt, w.plot->mapToGlobal(pt), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(w.plot, &press);
    const bool matched = w.selected == wanted && !w.focusKey.isEmpty() && w.focusKey != oldFocus;
    w.net->setCurrentCell(0, 0); w.net->selectRow(0); w.focusRadio();
    const QPoint miniPt = w.mini->rect().center();
    QMouseEvent move(QEvent::MouseMove, miniPt, w.mini->mapToGlobal(miniPt), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(w.mini, &move);
    if (!w.mini->grab().save("cursor.png")) return false;
    QEvent leave(QEvent::Leave);
    QCoreApplication::sendEvent(w.mini, &leave);
    return matched;
}
}
