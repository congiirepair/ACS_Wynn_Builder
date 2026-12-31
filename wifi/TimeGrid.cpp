#include "Graph.h"

#include <QColor>
#include <QDateTime>
#include <QFont>
#include <QFontMetricsF>
#include <QPainter>
#include <QPen>
#include <QPointF>
#include <QRectF>
#include <QString>

namespace Wifi {

void timeGrid(QPainter &p, QRectF g, qint64 lo, qint64 hi)
{
    if (!g.isValid())
        return;

    p.save();

    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);

    const QColor gridColor(0x26, 0x39, 0x4E);
    const QColor dividerColor(0x2E, 0x42, 0x57);
    const QColor labelColor(0x8F, 0xA0, 0xB3);
    const QColor timeColor(0xB9, 0xC7, 0xD8);

    QPen gridPen(gridColor);
    gridPen.setWidthF(1.0);
    gridPen.setCosmetic(true);

    QFont labelFont = p.font();
    labelFont.setPixelSize(11);
    p.setFont(labelFont);
    const QFontMetricsF labelMetrics(labelFont);

    const int step = g.height() < 100.0 ? 40 : 20;
    for (int value = -20; value >= -100; value -= step) {
        const qreal t = static_cast<qreal>(-20 - value) / 80.0;
        const qreal y = g.top() + g.height() * t;

        p.setPen(gridPen);
        p.drawLine(QPointF(g.left(), y), QPointF(g.right(), y));

        const QString text = QString::number(value);
        const qreal textWidth = labelMetrics.horizontalAdvance(text);
        const QRectF labelRect(g.left() - textWidth - 8.0,
                               y - labelMetrics.height() / 2.0,
                               textWidth,
                               labelMetrics.height());
        p.setPen(labelColor);
        p.drawText(labelRect, Qt::AlignRight | Qt::AlignVCenter, text);
    }

    QPen dividerPen(dividerColor);
    dividerPen.setWidthF(1.0);
    dividerPen.setCosmetic(true);
    p.setPen(dividerPen);
    for (int i = 1; i <= 3; ++i) {
        const qreal x = g.left() + g.width() * (static_cast<qreal>(i) / 4.0);
        p.drawLine(QPointF(x, g.top()), QPointF(x, g.bottom()));
    }

    QFont timeFont = p.font();
    timeFont.setPixelSize(11);
    p.setFont(timeFont);
    p.setPen(timeColor);

    const QFontMetricsF timeMetrics(timeFont);
    const qreal timeTop = g.bottom() + 4.0;
    const QRectF timeRect(g.left(), timeTop, g.width(), timeMetrics.height());

    auto formatTime = [](qint64 msecs) {
        return QDateTime::fromMSecsSinceEpoch(msecs)
            .toLocalTime()
            .toString(QStringLiteral("HH:mm:ss"));
    };

    if (hi == lo) {
        p.drawText(timeRect, Qt::AlignHCenter | Qt::AlignTop, formatTime(lo));
    } else {
        const qint64 mid = lo + (hi - lo) / 2;
        p.drawText(timeRect, Qt::AlignLeft | Qt::AlignTop, formatTime(lo));
        p.drawText(timeRect, Qt::AlignHCenter | Qt::AlignTop, formatTime(mid));
        p.drawText(timeRect, Qt::AlignRight | Qt::AlignTop, formatTime(hi));
    }

    p.restore();
}

} // namespace Wifi
