#include "Graph.h"
#include "Lab.h"
#include <QApplication>
#include <QClipboard>
#include <QDialog>
#include <QPushButton>
#include <QTimer>
namespace Wifi {
bool graphToolsCheck(Lab &w) {
    if (QGuiApplication::platformName() != "offscreen") return false;
    auto *expand = w.findChild<QPushButton *>("expandGraphs");
    auto *copy = w.findChild<QPushButton *>("copyBands");
    if (!expand || !copy) return false;
    copy->click();
    if (QGuiApplication::clipboard()->pixmap().isNull()) return false;
    bool captured = false;
    QTimer::singleShot(200, &w, [&] {
        auto *d = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!d || d == &w) return;
        captured = d->grab().save("expanded.png");
        d->accept();
    });
    expand->click();
    return captured;
}
} // namespace Wifi
