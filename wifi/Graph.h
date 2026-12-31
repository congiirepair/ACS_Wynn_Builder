#pragma once
#include "Lab.h"

namespace Wifi {

struct Hit { QRectF box; QString id; QString tip; int role = 0; };

int relation(const Radio &target,const Radio &r);
QColor ink(int role);
QList<Radio> leaders(const Lab *lab);
void drawBands(QPainter &, QRectF, Lab *, QList<Hit> &);
void drawTrend(QPainter &, QRectF, Lab *);
void bandPane(QPainter &, QRectF, const QList<Radio>&, const Radio &, QList<Hit>&);
void drawShape(QPainter &, QRectF, const Radio &, int, QList<Hit>&);
void drawLabels(QPainter &, QRectF, QList<Hit>&);
void graphWire(Lab *);
bool graphChecks();
void timeCursor(QPainter &, QRectF, Lab *, double);

}
