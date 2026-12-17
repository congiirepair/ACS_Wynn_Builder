#pragma once
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QProgressDialog>
#include <QEvent>
#include <QApplication>
#include <QDialogButtonBox>
#include <QWizard>
#include <QSet>
namespace ActionButtons {
enum Action { Neutral, Negative, Positive, Deploy, Navigation };
enum class State { Ready, Hover, Down, Disabled };
inline void drawPlay(QPainter &p, QRectF box, State state, bool focus = false) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.translate(box.center());
    p.scale(qMin(box.width(), box.height()) / 56., qMin(box.width(), box.height()) / 56.);
    const bool down = state == State::Down, hover = state == State::Hover,
               disabled = state == State::Disabled;
    auto disc = [&](double r, double y, QBrush fill) {
        p.setPen(Qt::NoPen);
        p.setBrush(fill);
        p.drawEllipse(QPointF(0, y), r, r);
    };
    auto edge = [&](double r, double y, double width, QBrush brush) {
        p.setPen(QPen(brush, width));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(QPointF(0, y), r, r);
    };
    auto gradient = [](QColor a, QColor b) {
        QLinearGradient g(0, -23, 0, 23);
        g.setColorAt(0, a);
        g.setColorAt(1, b);
        return g;
    };
    if (focus)
        edge(27, 0, 1.4, QColor("#a7e5ff"));
    if (hover) {
        QRadialGradient halo(0, 0, 28);
        halo.setColorAt(.78, QColor(7, 187, 255, 128));
        halo.setColorAt(1, QColor(0, 163, 255, 0));
        disc(28, 0, halo);
    }
    disc(25, 1.7, QColor(0, 3, 14, 160));
    disc(24.6, 0, gradient(disabled ? "#536882" : "#5284ae", "#132944"));
    disc(23.7, 0, gradient("#010e22", "#09223c"));
    disc(22.1, .2, gradient(disabled ? "#253954" : "#014286", disabled ? "#1c2c42" : "#002d68"));
    const double y = disabled ? 0 : down ? 1.35 : -1.25;
    QLinearGradient surface(0, -23, 0, 21);
    surface.setColorAt(0, disabled ? "#344962" : down ? "#002d6a" : hover ? "#00c3ff" : "#00a9f0");
    surface.setColorAt(.48, disabled ? "#253850" : down ? "#004c9b" : hover ? "#007fe4" : "#0069c6");
    surface.setColorAt(1, disabled ? "#1c304b" : down ? "#007ed0" : hover ? "#0059bc" : "#004ba3");
    disc(21.5, y, surface);
    edge(21.15, y, .8,
         gradient(disabled ? "#506986"
                  : down   ? "#094f82"
                  : hover  ? "#e2feff"
                           : "#99efff",
                  disabled ? "#304862"
                  : down   ? "#28beff"
                           : "#0875d9"));
    if (!disabled && !down) {
        auto gloss = gradient("#ffffff", "#00a7ff");
        gloss.setColorAt(0, QColor(231, 252, 255, 180));
        gloss.setColorAt(.19, QColor(134, 232, 255, 0));
        gloss.setColorAt(1, Qt::transparent);
        edge(20.35, y, .85, gloss);
    }
    if (!disabled && !down) {
        QPainterPath sheen;
        sheen.moveTo(-19, y - 5);
        sheen.cubicTo(-14, y - 25, 14, y - 25, 19, y - 5);
        sheen.quadTo(0, y + 1, -19, y - 5);
        QLinearGradient glass(0, y - 21, 0, y - 2);
        glass.setColorAt(0, QColor(255, 255, 255, 128));
        glass.setColorAt(1, QColor(190, 246, 255, 18));
        p.fillPath(sheen, glass);
    }
    p.translate(.75, y);
    QPainterPath play;
    play.moveTo(-6.6, -9);
    play.quadTo(-6.6, -11.1, -4.7, -10);
    play.lineTo(10, -1.23);
    play.quadTo(12.1, 0, 10, 1.23);
    play.lineTo(-4.7, 10);
    play.quadTo(-6.6, 11.1, -6.6, 9);
    play.closeSubpath();
    if (!disabled)
        p.fillPath(play.translated(0, 1.25), QColor(0, 32, 78, 160));
    p.fillPath(play, disabled ? QColor("#9aabc1") : QColor("#ffffff"));
    p.restore();
}

// The lip stays fixed while the face sinks under the cursor.
inline void drawButton(QPainter &p, QRectF box, Action action, State state, const QString &text, bool focus,
                       const QIcon &icon = {}, QSize iconSize = {}) {
    const bool red = action == Negative;
    const bool neutral = action == Neutral;
    const bool pressed = state == State::Down;
    const bool hover = state == State::Hover;
    const bool disabled = state == State::Disabled;
    const QRectF base = box.adjusted(2.5, 2.5, -2.5, -3.5);
    const QRectF face = base.adjusted(0, pressed ? 3 : 0, 0, pressed ? -.5 : -4);
    const QColor rim = disabled ? "#52657d" : neutral ? "#6487b3" : red ? "#fa5556" : "#61ff8b";
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    auto rounded = [&](QRectF r, QBrush fill, QColor edge) {
        p.setBrush(fill);
        p.setPen(QPen(edge, 1));
        p.drawRoundedRect(r, 7, 7);
    };
    if (focus)
        rounded(base.adjusted(-1.7, -1.7, 1.7, 1.7), Qt::NoBrush, "#bcefff");
    rounded(base.translated(0, 1.6), QColor(0, 3, 12, 165), QColor(0, 3, 12, 100));
    rounded(base,
            QColor(disabled  ? "#172134"
                   : neutral ? "#102039"
                   : red     ? "#730d1b"
                             : "#00712b"),
            disabled  ? "#354259"
            : neutral ? "#2f4d72"
            : red     ? "#9e1a29"
                      : "#049a42");
    QLinearGradient surface(face.topLeft(), face.bottomLeft());
    if (disabled) {
        surface.setColorAt(0, "#344762");
        surface.setColorAt(1, "#203149");
    } else if (neutral) {
        surface.setColorAt(0, pressed ? "#162947" : hover ? "#527aae" : "#405f87");
        surface.setColorAt(.55, pressed ? "#203655" : hover ? "#304f78" : "#233b60");
        surface.setColorAt(1, pressed ? "#304e72" : hover ? "#243e62" : "#172f50");
    } else if (pressed) {
        surface.setColorAt(0, red ? "#890c20" : "#06aa45");
        surface.setColorAt(1, red ? "#cb182a" : "#3cf973");
    } else {
        surface.setColorAt(0, red ? "#ff4a4d" : "#8dff93");
        surface.setColorAt(.45, red ? "#d91528" : "#37ff65");
        surface.setColorAt(.85, red ? "#ae071a" : "#06de4b");
        surface.setColorAt(1, red ? "#dd1124" : "#44ff71");
    }
    rounded(face, surface, hover ? rim.lighter(135) : rim);
    if (!disabled && !pressed) {
        QPainterPath shine;
        shine.addRoundedRect(face.adjusted(1, 1, -1, -1), 6, 6);
        QPainterPath cap;
        const qreal mid = face.top() + face.height() * .41;
        cap.moveTo(face.topLeft());
        cap.lineTo(face.topRight());
        cap.lineTo(face.right(), mid - 2);
        cap.quadTo(face.center().x(), mid + 5, face.left(), mid);
        cap.closeSubpath();
        QLinearGradient gloss(face.topLeft(), face.center() - QPointF(face.width() / 2, 0));
        gloss.setColorAt(0, QColor(255, 255, 255, neutral ? 85 : hover ? 196 : 155));
        gloss.setColorAt(.18, QColor(255, 255, 255, neutral ? 40 : hover ? 116 : 87));
        gloss.setColorAt(1, QColor(255, 255, 255, hover ? 34 : 14));
        p.fillPath(shine.intersected(cap), gloss);
        p.setPen(QPen(QColor(255, 255, 255, neutral ? 93 : 174), .85));
        p.drawLine(face.topLeft() + QPointF(8, 1), face.topRight() + QPointF(-8, 1));
    }
    QRectF label = face;
    const int align = Qt::AlignCenter | Qt::TextHideMnemonic;
    if (!icon.isNull()) {
        const int gap = text.isEmpty() ? 0 : 5;
        const int labelWidth = p.fontMetrics().size(Qt::TextHideMnemonic, text).width();
        const int left =
            qMax(int(face.left() + 1), int(face.center().x() - (iconSize.width() + gap + labelWidth) / 2));
        icon.paint(&p, QRect(QPoint(left, qRound(face.center().y() - iconSize.height() / 2.)), iconSize),
                   Qt::AlignCenter, disabled ? QIcon::Disabled : QIcon::Normal);
        label.setLeft(left + iconSize.width() + gap);
        label.setWidth(qMin(qreal(labelWidth + 1), label.width()));
    }
    if (!disabled) {
        p.setPen(red || neutral ? QColor(0, 0, 0, 135) : QColor(220, 255, 220, 145));
        p.drawText(label.translated(0, 1), align, text);
    }
    p.setPen(disabled ? "#b8c4d7" : red || neutral ? "#ffffff" : "#002b17");
    p.drawText(label, align, text);
    p.restore();
}

// Use action identities and Qt dialog roles so changing a caption or a count
// never turns a destructive confirmation green.
inline Action intent(QPushButton *button) {
    const QString id = button->objectName();
    if (id == "btn_deploy")
        return Deploy;
    if (button->property("destructive").toBool() || qobject_cast<QProgressDialog *>(button->parentWidget()))
        return Negative;
    static const QSet<QString> negative{"btn_remove",   "btn_reset",     "cancelSignIn",   "closePdf",
                                        "closeReports", "deleteReports", "closeStatistics"};
    static const QSet<QString> positive{
        "btn_generate",  "btn_generate_cisco", "btn_test_ssh",     "connectWizard",
        "readInventory", "viewStatistics",     "airWaveSignIn",    "airWaveSave",
        "airWaveRetry",  "airWavePrepare",     "openGeneratedPdf", "openExistingReport",
        "reviewOrder",   "roomSelectAll",      "btn_update_app",   "pasteOrder"};
    if (negative.contains(id))
        return Negative;
    if (positive.contains(id))
        return Positive;
    if (const auto *box = qobject_cast<const QDialogButtonBox *>(button->parentWidget())) {
        switch (box->buttonRole(button)) {
            case QDialogButtonBox::RejectRole:
            case QDialogButtonBox::NoRole:
            case QDialogButtonBox::DestructiveRole:
            case QDialogButtonBox::ResetRole:
                return Negative;
            case QDialogButtonBox::AcceptRole:
            case QDialogButtonBox::ApplyRole:
            case QDialogButtonBox::YesRole:
                return Positive;
            default:
                break;
        }
    }
    if (auto *wizard = qobject_cast<QWizard *>(button->window())) {
        if (button == wizard->button(QWizard::CancelButton))
            return Negative;
        if (button == wizard->button(QWizard::NextButton) ||
            button == wizard->button(QWizard::FinishButton) ||
            button == wizard->button(QWizard::CommitButton))
            return Positive;
    }
    if (button->isCheckable() || id == "statistics" || id == "airWaveReports" || id == "actionResult" ||
        id == "siteLink")
        return Navigation;
    return Neutral;
}

// Paint only. Qt still handles focus, keys, activation and disabled parents.
// The filter also covers controls created later by modal dialogs and wizards.
class ButtonPainter final : public QObject {
public:
    using QObject::QObject;
    bool eventFilter(QObject *sender, QEvent *event) override {
        if (event->type() != QEvent::Paint)
            return false;
        auto *button = qobject_cast<QPushButton *>(sender);
        if (!button || button->menu() || button->text().isEmpty())
            return false;
        const auto action = intent(button);
        if (action == Navigation)
            return false;
        const State state = !button->isEnabled()   ? State::Disabled
                            : button->isDown()     ? State::Down
                            : button->underMouse() ? State::Hover
                                                   : State::Ready;
        QPainter painter(button);
        if (action == Deploy)
            drawPlay(painter, button->rect(), state, button->hasFocus());
        else
            drawButton(painter, button->rect(), action, state, button->text(), button->hasFocus(),
                       button->icon(), button->iconSize());
        return true;
    }
};

inline void install() {
    static auto *painter = new ButtonPainter(qApp);
    qApp->installEventFilter(painter);
}
} // namespace ActionButtons
