#include "Graph.h"
#include <algorithm>
namespace Wifi {
void bandGrid(QPainter &,QRectF,const QString &);
void bandPane(QPainter &p, QRectF pane, const QList<Radio> &rows, const Radio &focus, QList<Hit> &hits) {
    if (rows.isEmpty()) return;
    const QString band = rows.first().band;
    p.save();
    p.setPen(Qt::NoPen);
    p.setBrush(QColor("#101e30"));
    p.drawRoundedRect(pane, 12, 12);
    QFont f = p.font();
    f.setPixelSize(12);
    f.setBold(true);
    p.setFont(f);
    const QRectF head(pane.left() + 12, pane.top() + 5, pane.width() - 24, 18);
    p.setPen(QColor("#dbeafe"));
    p.drawText(head, Qt::AlignLeft | Qt::AlignVCenter, band + " GHz");
    p.setPen(QColor("#8ea8c3"));
    p.drawText(head, Qt::AlignRight | Qt::AlignVCenter, rows.size() == 1 ? QStringLiteral("1 radio") : QString("%1 radios").arg(rows.size()));
    const QRectF g = pane.adjusted(34, 27, -8, -20);
    bandGrid(p, g, band);
    const int startIndex = hits.size();
    QList<Radio> sorted;
    for (const Radio &r : rows) if (r.dbm > -128) sorted.append(r);
    std::sort(sorted.begin(), sorted.end(), [](const Radio &a, const Radio &b) { return a.dbm < b.dbm; });
    const int roles[] = {0, 3, 2, 1};
    for (int role : roles) for (const Radio &r : sorted) {
        int rel = relation(focus, r);
        if (rel == role) drawShape(p, g, r, rel, hits);
    }
    auto local = hits.mid(startIndex);
    const auto n = local.size();
    drawLabels(p, g, local);
    hits.append(local.mid(n));
    p.restore();
}
}
