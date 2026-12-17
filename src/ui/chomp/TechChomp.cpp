#include "TechChomp.h"
#include <QApplication>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QRandomGenerator>
#include <QSettings>
#include <algorithm>
#include <cmath>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace {
using V = QPointF;
constexpr double pi = 3.14159265, deg = 180 / pi;
const QColor ink("#051631"), blue("#4bd9ff"), gold("#ffe465");
const V mouths[] = {{-6.8, 25}, {-1, 26}, {2.9, 23}, {0, 24}, {11, 17}, {0, 29}, {3, 23}, {5, 10}};
double clamp(double x) {
    return std::clamp(x, 0., 1.);
}
double ease(double x) {
    x = clamp(x);
    return x * x * (3 - 2 * x);
}
V mix(V a, V b, double t) {
    return a + (b - a) * t;
}
V vec(double length, double angle) {
    return V(length * cos(angle), length * sin(angle));
}
double length(V v) {
    return std::hypot(v.x(), v.y());
}
void line(QPainter &p, V a, V b, QColor color, double width) {
    p.setPen(QPen(color, width, Qt::SolidLine, Qt::RoundCap));
    p.drawLine(a, b);
}

void face(QPainter &p, const QPixmap &heads, int person, V pos, double height, double angle, double bite,
          int dir) {
    p.save();
    p.translate(pos);
    p.rotate(angle * deg);
    p.scale(height / 100, height / 100);
    const V mouth = mouths[person];
    for (bool top : {true, false}) {
        p.save();
        p.translate(mouth);
        p.translate((top ? -dir * 4 : 0) * bite, (top ? -17 : 7) * bite);
        p.rotate((top ? -.205 : .058) * dir * bite * deg);
        p.translate(-mouth);
        double seam = mouth.y();
        if (bite == 0)
            p.drawPixmap(QRectF(-64, -64, 128, 128), heads, QRectF(192 * person, 0, 192, 192));
        else {
            const double y = top ? -64 : seam, h = top ? 64 + seam : 64 - seam;
            p.drawPixmap(QRectF(-64, y, 128, h), heads, QRectF(192 * person, 1.5 * (y + 64), 192, h * 1.5));
            p.translate(mouth);
            p.scale(dir, top ? 1 : -1);
            p.setPen(QPen(ink, 1.1));
            p.setBrush(Qt::white);
            for (int x : top ? QList<int>{-18, -7, 2, 14} : QList<int>{-12, 5})
                p.drawRect(QRectF(x, 0, 6, (top ? 5 : 4) * clamp(bite * 2.15)));
        }
        p.restore();
        if (bite == 0)
            break;
    }
    p.restore();
}

// Art is laid out in 80-unit tiles at 3x. Each joint is transformed independently.
// Return the wrist launch point in workspace coordinates for the live cable.
V body(QPainter &p, const QPixmap &suit, V pos, int dir, double tilt, double scale, V target, double flight,
       double ready, double land, double wind, double after) {
    QTransform rig;
    rig.translate(pos.x(), pos.y());
    rig.scale(dir * scale, scale);
    rig.rotate(tilt * deg);
    const V s(23, 49), back(-22, 49), delta = target - rig.map(s);
    const double aim = std::clamp(atan2(delta.y(), dir * delta.x()) - tilt, -1.14, 1.02);
    const double arm = (1.1 + (aim - 1.1) * ready) * (1 - land) + land * .54;
    const double bend = 1.03 - .89 * ready + .22 * flight + .27 * land;
    const V elbow = s + vec(31, arm + bend), wrist = elbow + vec(34, arm - bend);
    const V other = back + vec(31, 2.1 + flight * .94 + .4 * wind);
    const V hand = other + vec(30, 1.05 + flight * 1.46 + wind * .54 + after * 1.55);
    const V l(-8, 90), r(8, 90);
    const V knee = l + vec(36, 2.24 + flight * .68 + wind * .4 - land * .55),
            foot = knee + vec(33, 1.55 + .74 * flight + land * .62);
    const V knee2 = r + vec(36, .17 + .26 * flight - .35 * wind + .76 * land),
            foot2 = knee2 + vec(33, 1.92 + .72 * flight - .49 * land);
    p.save();
    p.setTransform(rig, true);
    for (int row : {0, 1}) {
        auto part = [&](int index, V center, double rot, double sx = 1, double sy = 1) {
            p.save();
            p.translate(center);
            p.rotate(rot * deg);
            p.scale(sx, sy);
            p.drawPixmap(QRectF(-40, -40, 80, 80), suit, QRectF(index * 240, row * 240, 240, 240));
            p.restore();
        };
        auto link = [&](V a, V b, double width, int type) {
            V d = b - a;
            part(type, (a + b) * .5, atan2(-d.x(), d.y()), width / 16, length(d) / 32);
        };
        link(back, other, 16, 0);
        link(other, hand, 16, 1);
        part(4, hand, 2);
        link(l, knee, 21, 0);
        link(knee, foot, 17, 2);
        part(3, foot, .2 + flight * .9);
        link(r, knee2, 21, 0);
        link(knee2, foot2, 17, 2);
        part(3, foot2, -.2 + flight * .4);
        part(6, {0, 62}, 0);
        link(s, elbow, 17, 0);
        link(elbow, wrist, 17, 1);
        part(ready > .32 ? 5 : 4, wrist, arm);
    }
    p.restore();
    return rig.map(wrist + vec(12, arm));
}

void cable(QPainter &p, const QPixmap &suit, V from, V target, double a) {
    const double span = length(target - from);
    if (span < 2 || a <= .57 || a >= 1.90)
        return;
    const V tip = mix(from, target, ease((a - .57) / .32)), aim = (target - from) / span;
    const double scale =
        clamp(length(tip - from) / 99) * (1 + .09 * ease((a - .88) / .09) * (1 - ease((a - .97) / .12)));
    if (scale <= 0)
        return;
    const V end = tip - aim * (65 * scale);
    const double d = length(end - from), slack = clamp(d / 340) * (1 - ease((a - .89) / .2));
    QPainterPath path(from);
    for (int j = 1; j <= 48; ++j) {
        double k = j / 48., env = sin(k * pi) * sin(k * pi);
        double sag = clamp(d / 450) * (12 + 45 * slack + 5 * cos(13 * a));
        double whip = slack * (sin(9 * k - 19 * a) * 19 + cos(16 * k - 11 * a) * 6);
        path.lineTo(mix(from, end, k) + (V(0, sag) + V(-aim.y(), aim.x()) * whip) * env);
    }
    p.save();
    p.setOpacity(1 - ease((a - 1.64) / .26));
    p.setBrush(Qt::NoBrush);
    auto jacket = [&](QColor col, double w, double shift) {
        p.setPen(QPen(col, w, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(path.translated(0, shift));
    };
    jacket(ink, 8.5, 0);
    jacket("#de8005", 6, 0);
    jacket("#ffcb11", 4.8, -.56);
    jacket("#fff59a", 1.45, -1.45);
    const bool left = aim.x() < 0;
    p.translate(tip);
    p.rotate(atan2(aim.y(), aim.x()) * deg - (left ? 180 : 0));
    p.scale(scale, scale);
    p.drawPixmap(QRectF(left ? -4 : -76, -40, 80, 80), suit, QRectF(left ? 240 : 0, 480, 240, 240));
    p.restore();
}

void burst(QPainter &p, V at, double t) {
    if (t < 0 || t >= 1)
        return;
    p.save();
    p.translate(at);
    p.setOpacity(1 - t);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(blue, 2));
    p.drawEllipse(V(), 11 + t * 55, 11 + t * 55);
    for (int i = 0; i < 11; i++) {
        V q = vec(20 + i % 4 * 6 + 55 * sin(t * pi / 2), i * 2 * pi / 11);
        QColor color = i % 3 == 0 ? gold : i % 3 == 1 ? blue : QColor(Qt::white);
        double r = (i % 2) != 0 ? 4 : 8;
        line(p, q - V(0, r), q + V(0, r), color, 2);
        line(p, q - V(.7 * r, 0), q + V(.7 * r, 0), color, 2);
    }
    p.restore();
}

void caption(QPainter &p, QSize size, QString text, V pos, double t, int dir) {
    if (t < 0 || t > 1)
        return;
    p.save();
    p.translate(qBound(84., pos.x(), size.width() - 84.), qBound(34., pos.y(), size.height() - 19.));
    p.rotate(-6 * dir);
    p.setOpacity(1 - ease((t - .72) / .28));
    QFont font("Arial");
    font.setPixelSize(28);
    font.setWeight(QFont::Black);
    font.setItalic(true);
    QPainterPath shape;
    shape.addText(0, 0, font, text);
    p.translate(-shape.boundingRect().center().x(), 0);
    p.setBrush(ink);
    p.setPen(QPen(ink, 8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPath(shape);
    p.setPen(QPen(Qt::white, 4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPath(shape);
    p.fillPath(shape, ink);
    p.restore();
}
} // namespace

TechChomp::TechChomp(QWidget *workspace, QLabel *label, std::function<bool()> blocked,
                     const QList<QWidget *> &skip)
    : QWidget(workspace), version(label), busy(std::move(blocked)), heads(":/chomp/portraits.png"),
      suit(":/chomp/suit.png") {
    setObjectName("techChomp");
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_NoSystemBackground);
    setFocusPolicy(Qt::NoFocus);
    hide();
    for (auto *w : skip)
        if (w)
            excluded.append(w);
    version->setCursor(Qt::PointingHandCursor);
    version->setToolTip("Tech Chomp settings");
    version->setAccessibleName("Tech Chomp settings");
    version->setFocusPolicy(Qt::TabFocus);
    version->setText(version->text() + "  ·  Tech Chomp");
    mode = Mode(qBound(0, QSettings("ACS", "ACS Tool").value("techChomp/mode", int(Cable)).toInt(), 2));
    timer.setTimerType(Qt::PreciseTimer);
    connect(&timer, &QTimer::timeout, this, &TechChomp::tick);
    qApp->installEventFilter(this);
}

TechChomp::~TechChomp() {
    qApp->removeEventFilter(this);
    restorePointer();
}

void TechChomp::setMode(Mode value) {
    stop();
    count = 0;
    mode = value;
    QSettings("ACS", "ACS Tool").setValue("techChomp/mode", int(value));
}

void TechChomp::showMenu() {
    stop();
    if (!version)
        return;
    auto *menu = new QMenu(window());
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->setObjectName("techChompMenu");
    menu->addSection("Tech Chomp · Every 3 clicks");
    for (auto choice : {Cable, Chase, Off}) {
        auto *option = menu->addAction(choice == Cable   ? "Cat 5 swing"
                                       : choice == Chase ? "Head chase"
                                                         : "Off");
        option->setCheckable(true);
        option->setChecked(choice == mode);
        connect(option, &QAction::triggered, this, [this, choice] {
            setMode(choice);
        });
    }
    menu->popup(version->mapToGlobal(QPoint(0, 0)) - QPoint(0, menu->sizeHint().height()));
}

bool TechChomp::eligible(QWidget *w) const {
    if (!w || !parentWidget()->isVisible() || w->window() != window() || w == version || mode == Off ||
        QApplication::activeModalWidget() || QApplication::activePopupWidget() || busy())
        return false;
    for (auto *ancestor = w; ancestor; ancestor = ancestor->parentWidget()) {
        if (excluded.contains(ancestor))
            return false;
        if (ancestor == parentWidget())
            return true;
    }
    return false;
}

bool TechChomp::eventFilter(QObject *obj, QEvent *ev) {
    const auto type = ev->type();
    if (type == QEvent::WindowDeactivate || type == QEvent::Hide || type == QEvent::Leave) {
        if ((obj == window() || obj == parentWidget()) &&
            (type != QEvent::Leave ||
             !parentWidget()->rect().contains(parentWidget()->mapFromGlobal(QCursor::pos())))) {
            pressed = false;
            stop();
        }
    } else if (type == QEvent::KeyPress) {
        int key = static_cast<QKeyEvent *>(ev)->key();
        if (obj == version && (key == Qt::Key_Return || key == Qt::Key_Space)) {
            showMenu();
            return true;
        }
        if (running())
            stop();
    } else if (type == QEvent::MouseButtonPress || type == QEvent::MouseButtonDblClick) {
        const auto *mouse = static_cast<QMouseEvent *>(ev);
        auto *w = qobject_cast<QWidget *>(obj);
        if (!w || pressed)
            return false;
        if (mouse->button() != Qt::LeftButton) {
            stop();
            return false;
        }
        pressed = true;
        if (obj == version) {
            stop();
            return false;
        }
        if (!eligible(w)) {
            stop();
            return false;
        }
        if (++count == 3) {
            count = 0;
            play();
        }
    } else if (type == QEvent::MouseButtonRelease) {
        if (static_cast<QMouseEvent *>(ev)->button() == Qt::LeftButton) {
            const bool versionClick = pressed && obj == version;
            pressed = false;
            if (versionClick)
                showMenu();
        }
    }
    return false;
}

void TechChomp::play() {
    stop();
    if (mode == Off || heads.isNull() || suit.isNull() || busy())
        return;
#ifdef Q_OS_WIN
    BOOL animations = TRUE;
    if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animations, 0) && !animations)
        return;
#endif
    auto *rng = QRandomGenerator::global();
    if (bag.isEmpty()) {
        bag = {0, 1, 2, 3, 4, 5, 6, 7};
        std::shuffle(bag.begin(), bag.end(), *rng);
        if (bag.last() == person)
            bag.swapItemsAt(0, 7);
    }
    person = bag.takeLast();
    corner = rng->bounded(4);
    setGeometry(parentWidget()->rect());
    anchor = pointer = home = mapFromGlobal(QCursor::pos());
    dir = mode == Cable ? ((corner % 2) != 0 ? -1 : 1) : (pointer.x() > width() / 2 ? 1 : -1);
    head = V(dir == 1 ? -56 : width() + 56, qBound(60., pointer.y(), height() - 60.));
    hit = -1;
    last = 0;
    locked = false;
    elapsed.start();
    show();
    raise();
    timer.start(16);
}

void TechChomp::restorePointer() {
    if (!masked)
        return;
    if (masked->cursor().shape() == Qt::BlankCursor) {
        if (hadCursor)
            masked->setCursor(previous);
        else
            masked->unsetCursor();
    }
    masked = nullptr;
}

void TechChomp::stop() {
    timer.stop();
    restorePointer();
    hide();
}

void TechChomp::updateTarget(double t, V point) {
    pointer = point;
    if (mode == Cable) {
        if (!locked) {
            anchor = point;
            locked = t >= 1.92;
        }
        hit = 2.04;
    } else if (hit < 0) {
        if ((point.x() - head.x()) * dir < -12)
            dir = -dir;
        const V delta = point - mouths[person] + V(0, 4) - head;
        const double gap = length(delta), step = std::min(.05, t - last) * std::min(2300., 1100 + 340 * t);
        if (gap <= step + 3) {
            head += delta;
            hit = t;
            anchor = point;
        } else
            head += delta * (step / gap);
    }
    last = t;
}

void TechChomp::tick() {
    advance(elapsed.elapsed() / 1000., QCursor::pos());
}

void TechChomp::advance(double t, QPoint here) {
    auto *area = parentWidget();
    auto *under = area->childAt(area->mapFromGlobal(here));
    if (area->rect() != geometry())
        setGeometry(area->rect());
    if (!window()->isActiveWindow() || !area->rect().contains(area->mapFromGlobal(here)) ||
        !eligible(area) || (mode == Cable ? t >= 3.5 : (hit < 0 ? t >= 5 : t - hit >= 1.5))) {
        stop();
        return;
    }
    updateTarget(t, mapFromGlobal(here));
    // Never set a global cursor override. Release the local cursor on movement,
    // focus loss or interruption, even if the animation stops mid-bite.
    const double dt = t - hit;
    if (hit >= 0 && dt >= (mode == Cable ? -.18 : 0) && dt < .48 && length(anchor - pointer) < 2 &&
        eligible(under ? under : area) && !QApplication::overrideCursor()) {
        QWidget *w = under ? under : area;
        if (w != masked) {
            restorePointer();
            masked = w;
            previous = w->cursor();
            hadCursor = w->testAttribute(Qt::WA_SetCursor);
            w->setCursor(Qt::BlankCursor);
        }
    } else
        restorePointer();
    update();
}

void TechChomp::paintEvent(QPaintEvent *) {
    if (!running())
        return;
    QPainter p(this);
    renderFrame(p, last, pointer);
}

void TechChomp::renderFrame(QPainter &p, double t, V target) {
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    if (t < .28) {
        p.setPen(QPen(blue, 2));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(home, 4 + t * 110, 4 + t * 110);
    }
    const double q = t - hit;
    V pos = head;
    double height = 91, angle = 0, open = 0;
    if (mode == Cable) {
        const V stage(dir == 1 ? 107 : width() - 107, corner < 2 ? 64 : this->height() - 163);
        const V outside(dir == 1 ? -115 : width() + 115, corner < 2 ? -129 : this->height() + 105);
        const double enter = 1 - pow(1 - clamp(t / .46), 3),
                     cock = ease((t - .22) / .24) * (1 - ease((t - .51) / .22));
        const double land = ease((t - 1.57) / .45), rise = ease((t - 1.03) / .93), flight = sin(pi * rise);
        const double reel = ease((t - .92) / .13) * (1 - ease((t - 1.06) / .3)),
                     exit = ease((t - 3.03) / .47);
        const V bite = anchor - mouths[person] * .97 + V(0, 5);
        const V finish(qBound(56., bite.x(), width() - 56.), qBound(78., bite.y(), this->height() - 66.));
        const V origin = mix(outside, stage, enter) +
                         V(-dir * (12 * cock + 10 * reel), sin(t * 8) * 2 * enter + 11 * cock + 7 * reel);
        pos = mix(origin, finish, rise);
        pos +=
            V(dir * (corner < 2 ? -24 : 18), corner < 2 ? std::min(145., .2 * length(stage - finish))
                                                        : -std::min(125., .21 * length(stage - finish))) *
            flight;
        pos += V(dir * (17 * exit - 7 * ease((q - .3) / .37)),
                 7 * sin(clamp(q / .34) * pi) - 11 * sin(clamp((q - .43) / .62) * pi) +
                     exit * (this->height() + 145 - finish.y()));
        double tilt = .21 + .49 * flight - .18 * land - .23 * cock + .06 * sin(t * 6) + exit * .37;
        height = 84 + 13 * land + 5 * flight - 6 * ease((q - .1) / .24);
        open = .68 * ease((t - .23) / .25) * (1 - ease((t - .5) / .28)) +
               ease((t - 1.34) / .5) * (1 - ease((t - 2.035) / .19));
        angle = dir * ((.095 + .11 * sin(t * 6)) * (1 - land) + .15 * ease((q - .23) / .39) + .26 * exit);
        if (flight > .18)
            for (int i = 0; i < 4; ++i) {
                const V a = pos + V(-dir * (39 + i * 9), 50 + (i - 1) * 15);
                line(p, a, a + V(-dir * (41 + 15 * i), corner < 2 ? -9 : 10) * flight,
                     (i % 2) != 0 ? QColor(Qt::white) : blue, 2);
            }
        burst(p, anchor, (q - .1) / .52);
        const V from = body(p, suit, pos, dir, tilt, .91 + .1 * flight - .06 * exit, anchor, flight,
                            ease((t - .42) / .21) * (1 - land), land, cock, ease((q - .15) / .4));
        cable(p, suit, from, anchor, t);
        burst(p, anchor, (t - .87) / .32);
        caption(p, size(), "CLICK!", anchor + V(0, anchor.y() < 84 ? 76 : -57), (t - .88) / .54, dir);
    } else if (hit < 0) {
        const V mouth = head + mouths[person] - V(0, 4);
        const double gap = length(target - mouth);
        for (int j = 1; j <= 16 && j * 49 < gap - 17; ++j) {
            p.setPen(Qt::NoPen);
            p.setBrush(blue);
            p.drawEllipse(mix(target, mouth, j * 49 / gap), 3., 3.);
        }
        for (int i = 0; i < 3; i++) {
            V a = head + V(-dir * 49, (i - 1) * 12);
            line(p, a, a - V(dir * (i == 1 ? 41 : 24), 0), i == 1 ? QColor(Qt::white) : blue, 2);
        }
        height += 10 * ease(1 - gap / 200);
        angle = (.21 * dir + .11 * sin(10 * t)) * ease(gap / 135);
        open = 1 - ease(gap / 175) * (1 - ease((.5 + .5 * sin(2 * pi * t * 2.15) - .23) / .61));
    } else {
        burst(p, anchor, q / .45);
        height += 10 * (1 - ease(q / .23));
        angle = -.13 + .1 * sin(4.5 * q) + ease((q - 1.1) / .39) * .28;
        open = 1 - ease((q - .043) / .15);
        pos +=
            V(0, -14 * sin(clamp(q / .7) * pi) + (this->height() + 140 - head.y()) * ease((q - 1.1) / .39));
    }
    face(p, heads, person, pos, height, angle, open, dir);
    if (hit < 0)
        return;
    if (masked && q < .16) {
        const double pull = mode == Cable ? ease((q + .18) / .16) : 1;
        p.save();
        p.translate(mix(anchor, pos + mouths[person] * (height / 100) - V(3, 9), pull));
        const double s = (1 - .52 * pull) * (1 - ease(q / .16));
        p.scale(s, s);
        p.rotate(-dir * 30 * pull);
        p.setBrush(Qt::white);
        p.setPen(QPen(ink, 2));
        p.drawPolygon(QPolygonF{{0, 0}, {0, 25}, {7, 19}, {13, 31}, {18, 28}, {12, 17}, {22, 17}});
        p.restore();
    }
    if (q > .09)
        caption(p, size(), "CHOMP!", pos + V(0, pos.y() < 132 ? 97 : -87), (q - .09) / .64, dir);
    if (q > .42 && q < 1.07) {
        const double r = sin(pi * (q - .42) / .65);
        for (int side : {-1, 1}) {
            const V a = pos + V(side * 48, -21);
            const QColor col = side > 0 ? blue : gold;
            line(p, a - V(0, 11 * r), a + V(0, 11 * r), col, 3);
            line(p, a - V(7 * r, 0), a + V(7 * r, 0), col, 3);
        }
    }
}
