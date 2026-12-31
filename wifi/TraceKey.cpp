#include "Graph.h"
#include <QFontMetrics>

namespace Wifi {
void traceKey(QPainter &p, QRectF a, const QList<Radio> &peers) {
    if (peers.isEmpty()) return;
    p.save(); p.setClipRect(a);
    const double w = a.width() / peers.size();
    QFont f = p.font(); f.setPixelSize(11); p.setFont(f);
    QFontMetrics fm(f);
    for (int i = 0; i < peers.size(); ++i) {
        const Radio &r = peers.at(i); const double x = a.left() + i * w, y = a.top() + 13;
        const int role = relation(peers.first(), r);
        QPen line(ink(role), 2);
        line.setStyle(role == 2 ? Qt::DashLine : role == 3 ? Qt::DashDotLine : Qt::SolidLine);
        p.setPen(line); p.drawLine(QPointF(x + 4, y), QPointF(x + 18, y));
        bool dup = false; for (const Radio &q : peers) dup |= (&q != &r && q.ssid == r.ssid);
        QString name = r.ssid.isEmpty() ? QStringLiteral("hidden") : r.ssid;
        if (dup) name = r.bssid.right(5) + QLatin1Char(' ') + name;
        const QString dbm = r.dbm == -128 ? QStringLiteral("-") : QString::number(r.dbm);
        const QString suffix = QStringLiteral("  ") + dbm + (w < 155.0 ? QString() : QStringLiteral(" dBm"));
        const double tw = w - 26.0;
        const QString shown = fm.elidedText(name, Qt::ElideRight, qMax(0.0, tw - fm.horizontalAdvance(suffix)));
        p.setPen(QColor(220, 228, 236));
        p.drawText(QRectF(x + 22, a.top(), tw, 26.0), Qt::AlignVCenter | Qt::AlignLeft, shown + suffix);
    }
    p.restore();
}
}
