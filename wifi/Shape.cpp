#include "Graph.h"
#include <QLinearGradient>
#include <QPainterPath>

namespace Wifi {
double graphX(QRectF, QString, double);

void drawShape(QPainter &p, QRectF g, const Radio &r, int role, QList<Hit> &hits) {
    if (r.dbm <= -128) return;
    const bool focus = role == 1, shared = role == 2, partial = role == 3, fp = r.center > 0 && r.width > 0;
    const QColor c = ink(role);
    QPen pen(c, focus ? 2.3 : (shared || partial) ? 1.9 : 1.0);
    pen.setJoinStyle(Qt::RoundJoin); pen.setCapStyle(Qt::RoundCap);
    if (shared) pen.setStyle(Qt::DashLine); else if (partial) pen.setStyle(Qt::DashDotLine);
    const double yTop = g.top() + qBound(0.0, (-20.0 - r.dbm) / 80.0, 1.0) * g.height();
    double x1 = graphX(g, r.band, fp ? r.center - r.width / 2.0 : r.mhz);
    double x2 = fp ? graphX(g, r.band, r.center + r.width / 2.0) : x1;
    if (x1 > x2) { const double t = x1; x1 = x2; x2 = t; }
    if (x2 < g.left() || x1 > g.right()) return;
    p.save(); p.setClipRect(g);
    if (fp) {
        const double w = x2 - x1, in = qMin(4.0, w * 0.12);
        QPainterPath path;
        path.moveTo(x1, g.bottom()); path.lineTo(x1 + in, yTop); path.lineTo(x2 - in, yTop);
        path.lineTo(x2, g.bottom()); path.closeSubpath();
        QLinearGradient gr(0, yTop, 0, g.bottom());
        QColor top = c, bottom = c; top.setAlpha(focus ? 95 : 90); bottom.setAlpha(0);
        gr.setColorAt(0, top); gr.setColorAt(1, bottom);
        p.setPen(pen); p.setBrush(gr); p.drawPath(path);
    } else { pen.setStyle(Qt::DashLine); p.setPen(pen); p.drawLine(QPointF(x1, yTop), QPointF(x1, g.bottom())); }
    p.restore();
    double left = qMax(x1, g.left()), right = qMin(x2, g.right());
    if (right < left) left = right = (x1 + x2) / 2.0;
    if (right - left < 6.0) { const double cx = (left + right) / 2.0; left = cx - 3.0; right = cx + 3.0; }
    if (left < g.left()) { left = g.left(); right = left + 6.0; }
    if (right > g.right()) { right = g.right(); left = right - 6.0; }
    const QRectF box(QPointF(left, qBound(g.top(), yTop, g.bottom())), QPointF(right, g.bottom()));
    const QString rel = focus ? "focus" : shared ? "shared" : partial ? "partial" : "other";
    QString tip = (r.ssid.isEmpty() ? QStringLiteral("(hidden)") : r.ssid) + QLatin1Char('\n') + r.bssid + QLatin1Char('\n');
    tip += QStringLiteral("Ch ") + (r.channel > 0 ? QString::number(r.channel) : QStringLiteral("?")) + QStringLiteral("  /  ") + (r.width > 0 ? QString::number(r.width) : QStringLiteral("?")) + QStringLiteral(" MHz");
    tip += QLatin1Char('\n') + QString::number(r.dbm) + QStringLiteral(" dBm ") + rel;
    hits.append(Hit{box, r.bssid, tip, role});
}
}
