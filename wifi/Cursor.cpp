#include "Graph.h"
#include <QDateTime>
#include <limits>

namespace Wifi {
void timeCursor(QPainter &p, QRectF a, Lab *lab, double x)
{
    const QRectF g = a.adjusted(34, 28, -10, -48);
    if (!lab || g.width() <= 0 || x < g.left() || x > g.right()) return;
    const QList<Radio> peers = leaders(lab);
    qint64 lo = std::numeric_limits<qint64>::max(), hi = std::numeric_limits<qint64>::min();
    for (const Radio &r : peers)
        for (const auto &s : lab->history.value(r.bssid)) {
            lo = qMin(lo, s.first); hi = qMax(hi, s.first);
        }
    if (hi <= lo) return;
    const qint64 t = lo + qint64((x - g.left()) / g.width() * (hi - lo));
    p.save();
    p.setPen(QPen(QColor(210, 215, 225, 140), 1, Qt::DotLine));
    p.drawLine(QPointF(x, g.top()), QPointF(x, g.bottom()));
    QFont f = p.font(); f.setPixelSize(11); p.setFont(f);
    const QFontMetrics fm(f);
    const int lh = fm.height() + 2;
    const qreal pw = 94, ph = lh * (peers.size() + 1) + 10;
    qreal px = x + 10 + pw <= g.right() ? x + 10 : x - 10 - pw;
    px = qMax(g.left(), qMin(px, g.right() - pw));
    qreal py = g.top() + 6;
    if (py + ph > g.bottom()) py = qMax(g.top(), g.bottom() - ph);
    const QRectF panel(px, py, pw, ph);
    p.setPen(QPen(QColor(255, 255, 255, 50)));
    p.setBrush(QColor(16, 20, 26, 235));
    p.drawRoundedRect(panel, 6, 6);
    qreal ty = panel.top() + 5 + fm.ascent();
    p.setPen(Qt::white);
    p.drawText(QPointF(panel.left() + 6, ty), QDateTime::fromMSecsSinceEpoch(t).toString("HH:mm:ss"));
    for (const Radio &r : peers) {
        const auto &h = lab->history.value(r.bssid);
        qint64 best = std::numeric_limits<qint64>::max(); int val = 0;
        for (const auto &s : h) {
            const qint64 d = qAbs(t - s.first);
            if (d < best) { best = d; val = s.second; }
        }
        ty += lh;
        p.setPen(ink(relation(peers.first(), r)));
        p.drawText(QPointF(panel.left() + 6, ty), best <= 8000 ? QString("%1 dBm").arg(val) : QString(QChar(0x2014)));
    }
    p.restore();
}
} // namespace Wifi