#include "Graph.h"
namespace Wifi {
void drawLabels(QPainter &p, QRectF g, QList<Hit> &hits) {
    p.save();
    QList<QRectF> placed;
    QList<Hit> pills;
    QFont f = p.font(); f.setPixelSize(11); f.setWeight(QFont::DemiBold); p.setFont(f);
    const QFontMetrics fm(f);
    for (int i = int(hits.size()) - 1; i >= 0 && placed.size() < 6; --i) {
        const Hit &hit = hits.at(i);
        const QString text = fm.elidedText(hit.tip.section(QLatin1Char('\n'), 0, 0), Qt::ElideRight, 112);
        const qreal w = qMin(112, fm.horizontalAdvance(text)) + 12, h = 18;
        if (w > g.width() || h > g.height()) continue;
        QRectF r(hit.box.center().x() - w / 2, hit.box.top() - h - 4, w, h);
        r.moveLeft(qBound(g.left(), r.left(), g.right() - w));
        r.moveTop(qBound(g.top(), r.top(), g.bottom() - h));
        bool drawn = false;
        QRectF c;
        auto tryPlace = [&](const QRectF &candidate) -> bool {
            if (!g.contains(candidate)) return false;
            for (const QRectF &u : placed) if (u.intersects(candidate)) return false;
            c = candidate;
            placed.append(c);
            return true;
        };
        for (int step = 0; step < 3 && !drawn; ++step) {
            drawn = tryPlace(r.translated(0, -step * (h + 2)));
        }
        if (!drawn) {
            QRectF below(hit.box.center().x() - w / 2, hit.box.bottom() + 4, w, h);
            below.moveLeft(qBound(g.left(), below.left(), g.right() - w));
            below.moveTop(qBound(g.top(), below.top(), g.bottom() - h));
            for (int step = 0; step < 3 && !drawn; ++step) {
                drawn = tryPlace(below.translated(0, step * (h + 2)));
            }
        }
        if (!drawn) continue;
        const bool roleStyle = hit.role >= 1 && hit.role <= 3;
        const QColor accent = roleStyle ? ink(hit.role) : QColor(148, 163, 184);
        p.setPen(QPen(accent, 1));
        p.setBrush(QColor(15, 23, 42));
        p.drawRoundedRect(c, 6, 6);
        p.setPen(accent);
        p.drawText(c, Qt::AlignCenter, text);
        pills.append(Hit{c, hit.id, hit.tip, hit.role});
    }
    hits.append(pills);
    p.restore();
}
}
