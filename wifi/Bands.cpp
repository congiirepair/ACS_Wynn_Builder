#include "Graph.h"
#include <QtGui>
namespace Wifi {
namespace {
QString bandOf(const Radio &r) {
    return r.band;
}
}
void drawBands(QPainter &p, QRectF a, Lab *lab, QList<Hit> &hits) {
    if (!lab || a.width() < 1 || a.height() < 1) return;
    p.save(); p.setRenderHint(QPainter::Antialiasing); p.fillRect(a, QColor(14, 19, 28));
    const QRectF head(a.left(), a.top(), a.width(), qMin(22.0, a.height()));
    QFont f = p.font(); f.setPixelSize(12); f.setWeight(QFont::DemiBold); p.setFont(f); p.setPen(Qt::white);
    p.drawText(head.adjusted(8, 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("Channel overlap   /   dBm"));
    const char *names[] = {"Focus", "Shared", "Partial", "Other"};
    const QColor dots[] = {ink(1), ink(2), ink(3), ink(0)};
    QFont lf = p.font(); lf.setPixelSize(12); lf.setWeight(QFont::Normal); p.setFont(lf);
    const QFontMetrics fm = p.fontMetrics();
    double total = 12.0 * 3.0;
    for (const char *name : names) total += 12.0 + fm.horizontalAdvance(QString::fromLatin1(name));
    double x = head.right() - 8.0 - total, cy = head.center().y();
    for (int i = 0; i < 4; ++i) {
        const QString t = QString::fromLatin1(names[i]); const double tw = fm.horizontalAdvance(t);
        p.setPen(Qt::NoPen); p.setBrush(dots[i]); p.drawEllipse(QPointF(x + 3.5, cy), 3.5, 3.5);
        x += 12.0; p.setPen(QColor(218, 226, 238)); p.drawText(QRectF(x, head.top(), tw, head.height()), Qt::AlignLeft | Qt::AlignVCenter, t);
        x += tw + 12.0;
    }
    const QRectF body(a.left(), a.top() + 22.0, a.width(), qMax(0.0, a.height() - 22.0));
    QList<Radio> groups[3];
    for (const Radio &r : lab->filtered) { const QString b = bandOf(r); if (b == QLatin1String("2.4")) groups[0].append(r); else if (b == QLatin1String("5")) groups[1].append(r); else if (b == QLatin1String("6")) groups[2].append(r); }
    QList<int> present; for (int i = 0; i < 3; ++i) if (!groups[i].isEmpty()) present.append(i);
    if (present.isEmpty()) { p.setPen(QColor(190, 200, 215)); p.drawText(body, Qt::AlignCenter, lab->data.rows.isEmpty() ? QStringLiteral("Choose Scan now or Sample data") : QStringLiteral("Clear filters to see channels")); p.restore(); return; }
    Radio focus; if (!lab->selected.isEmpty()) for (const Radio &r : lab->filtered) if (r.bssid == lab->selected) { focus = r; break; }
    const double gap = 8.0, pw = qMax(0.0, (body.width() - gap * (present.size() - 1)) / present.size());
    for (int i = 0; i < present.size(); ++i) bandPane(p, QRectF(body.left() + i * (pw + gap), body.top(), pw, body.height()), groups[present.at(i)], focus, hits);
    p.restore();
}
} // namespace Wifi
