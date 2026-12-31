#include "Graph.h"
namespace Wifi {
void timeGrid(QPainter &, QRectF, qint64, qint64);
void trace(QPainter &, QRectF, const Lab *, const Radio &, int, qint64, qint64);
void traceKey(QPainter &, QRectF, const QList<Radio> &);
void drawTrend(QPainter &p, QRectF a, Lab *lab) {
    p.save();
    auto peers = leaders(lab);
    qint64 lo = 0, hi = 0;
    bool any = false;
    for (const Radio &peer : peers)
        for (const auto &s : lab->history.value(peer.bssid)) {
            if (!any) lo = hi = s.first;
            else { lo = qMin(lo, s.first); hi = qMax(hi, s.first); }
            any = true;
        }
    p.setPen(Qt::white);
    QFont f = p.font();
    f.setPixelSize(12);
    f.setWeight(QFont::DemiBold);
    p.setFont(f);
    const QRectF h(a.left() + 4, a.top(), a.width() - 8, 20);
    p.drawText(h, Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("Signal history   /   dBm"));
    if (any) {
        p.setPen(QColor("#A0BCD4"));
        p.drawText(h, Qt::AlignRight | Qt::AlignVCenter, QDateTime::fromMSecsSinceEpoch(hi).toString("HH:mm:ss"));
        p.setPen(Qt::white);
    }
    f.setWeight(QFont::Normal);
    p.setFont(f);
    const QRectF g = a.adjusted(34, 28, -10, -48);
    if (!any) {
        p.setPen(QColor(150, 173, 195));
        p.drawText(g, Qt::AlignCenter, QStringLiteral("Select a radio and enable Live"));
    } else {
        timeGrid(p, g, lo, hi);
        for (int i = int(peers.size()) - 1; i >= 0; --i) {
            const Radio &peer = peers.at(i);
            trace(p, g, lab, peer, relation(peers.first(), peer), lo, hi);
        }
        traceKey(p, QRectF(a.left(), a.bottom() - 26, a.width(), 26), peers);
    }
    p.restore();
}
} // namespace Wifi