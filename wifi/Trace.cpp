#include "Graph.h"

namespace Wifi {

void trace(QPainter &p, QRectF g, const Lab *lab, const Radio &r, int role, qint64 lo, qint64 hi)
{
    if (!lab) return;
    p.save();
    p.setClipRect(g.adjusted(-3, -3, 3, 3));
    const auto pts = lab->history.value(r.bssid);
    if (pts.isEmpty()) { p.restore(); return; }
    auto xAt = [&](qint64 t) { return lo == hi ? g.center().x() : g.left() + double(t - lo) * g.width() / double(hi - lo); };
    auto yAt = [&](int dbm) { return g.top() + (-20.0 - dbm) * g.height() / 80.0; };
    QPainterPath path;
    QVector<QPointF> dots;
    QPointF prev(xAt(pts[0].first), yAt(pts[0].second));
    path.moveTo(prev); dots << prev;
    for (int i = 1; i < pts.size(); ++i) {
        const QPointF cur(xAt(pts[i].first), yAt(pts[i].second));
        if (pts[i].first - pts[i - 1].first > 45000) { dots << prev << cur; path.moveTo(cur); }
        else path.lineTo(cur);
        prev = cur;
    }
    dots << prev;
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(ink(role), role == 1 ? 2.4 : 1.9, role == 1 ? Qt::SolidLine : role == 2 ? Qt::DashLine : Qt::DashDotLine));
    p.drawPath(path);
    p.setPen(Qt::NoPen); p.setBrush(ink(role));
    for (const QPointF &pt : dots) p.drawEllipse(pt, 2.2, 2.2);
    p.setPen(QPen(Qt::white, 1.4));
    p.drawEllipse(prev, 3.3, 3.3);
    p.restore();
}

} // namespace Wifi
