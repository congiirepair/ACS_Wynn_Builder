#pragma once
#include <QtWidgets>

inline bool checkWorkspace(QWidget &window, const QString &expected, bool signIn = false) {
    auto *rail = window.findChild<QFrame *>("navigationRail");
    auto *brand = window.findChild<QLabel *>("spectrumBrand");
    auto *name = window.findChild<QLabel *>("appName");
    auto *icon = window.findChild<QLabel *>("brandIcon");
    auto *heading = window.findChild<QLabel *>(signIn ? "signInTitle" : "workspaceTitle");
    if (!rail || !brand || !name || !icon || !heading || heading->text() != expected) {
        qWarning() << "Workspace mismatch" << expected << (heading ? heading->text() : QString());
        return false;
    }
    for (auto *label : {brand, name, heading}) {
        if (!label->isVisible() || !QFontInfo(label->font()).family().startsWith("Montserrat") ||
            label->fontMetrics().horizontalAdvance(label->text()) > label->width()) {
            qWarning() << expected << label->objectName() << label->isVisible()
                       << QFontInfo(label->font()).family()
                       << label->fontMetrics().horizontalAdvance(label->text()) << label->width();
            return false;
        }
    }
    auto bounds = [&window](QWidget *w) {
        return QRect(w->mapTo(&window, QPoint()), w->size());
    };
    const int middle = bounds(rail).center().x();
    const int contentCenter = (bounds(rail).right() + window.width()) / 2;
    const bool centered = qAbs(bounds(brand).center().x() - middle) <= 1 &&
                          qAbs(bounds(icon).united(bounds(name)).center().x() - middle) <= 1 &&
                          qAbs(bounds(heading).center().x() - contentCenter) <= 1 &&
                          brand->alignment().testFlag(Qt::AlignHCenter) &&
                          heading->alignment().testFlag(Qt::AlignHCenter);
    if (!centered)
        qWarning() << expected << middle << bounds(brand) << bounds(icon) << bounds(name) << contentCenter
                   << bounds(heading);
    return centered;
}
