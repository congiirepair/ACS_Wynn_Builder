#include "Graph.h"
#include <QFontMetrics>

namespace Wifi {
double graphX(QRectF g, QString band, double mhz)
{
    double lo = 2397, hi = 2499;
    if (band == "5") { lo = 4900; hi = 5925; }
    else if (band == "6") { lo = 5925; hi = 7125; }
    return g.left() + (mhz - lo) * g.width() / (hi - lo);
}

void bandGrid(QPainter &p, QRectF g, const QString &band)
{
    p.save();
    QFont f = p.font();
    f.setPixelSize(11);
    f.setWeight(QFont::Normal);
    p.setFont(f);
    const QColor labelColor(QStringLiteral("#9CB4CC"));
    const QColor gridColor(QStringLiteral("#293F56"));
    p.setPen(labelColor);
    const int step = g.height() < 95 ? 40 : 20;
    for (int dbm = -20; dbm >= -100; dbm -= step) {
        const double y = g.top() + (-20.0 - dbm) * g.height() / 80.0;
        p.setPen(gridColor);
        p.drawLine(QPointF(g.left(), y), QPointF(g.right(), y));
        p.setPen(labelColor);
        p.drawText(QRectF(g.left() - 32, y - 7, 28, 14), Qt::AlignRight | Qt::AlignVCenter, QString::number(dbm));
    }
    const QList<int> ch = band == "5" ? QList<int>{36,52,100,116,132,149,165}
        : band == "6" ? QList<int>{1,37,69,101,133,165,197,233}
                      : QList<int>{1,3,6,9,11,14};
    const QFontMetrics fm(p.font());
    double last = -1e9;
    for (int c : ch) {
        const double mhz = band == "5" ? 5000.0 + 5*c : band == "6" ? 5950.0 + 5*c : (c == 14 ? 2484.0 : 2407.0 + 5*c);
        const double x = graphX(g, band, mhz);
        p.setPen(gridColor);
        p.drawLine(QPointF(x, g.bottom()), QPointF(x, g.bottom() + 4));
        p.setPen(labelColor);
        const QString label = QString::number(c);
        const double w = fm.horizontalAdvance(label);
        if (x - w / 2 >= last) {
            p.drawText(QRectF(x - w / 2, g.bottom() + 5, w, 14), Qt::AlignHCenter | Qt::AlignTop, label);
            last = x + w / 2 + 4;
        }
    }
    p.restore();
}
}
