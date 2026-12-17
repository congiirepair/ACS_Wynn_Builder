#include "controllers/aruba/ArubaConfig.h"
#include "application/ACS_Wynn_Builder.h"
#include "controllers/aruba/Profiles.h"
#include "provisioning/OrderImport.h"

#include <QClipboard>
#include <QMimeData>
#include <QKeyEvent>
namespace {
// Intercept image paste before focused editors consume Ctrl+V. Ordinary text
// and paste events in dialogs stay with the focused control.
class ScreenshotPasteFilter final : public QObject {
    QAction *action;
    QWidget *owner;
    std::function<void(const QImage &)> open;

public:
    ScreenshotPasteFilter(QWidget *window, QAction *importAction,
                          std::function<void(const QImage &)> handler)
        : QObject(importAction), action(importAction), owner(window), open(std::move(handler)) {}
    bool eventFilter(QObject *receiver, QEvent *event) override {
        if (event->type() != QEvent::KeyPress)
            return false;
        auto *key = static_cast<QKeyEvent *>(event);
        if (!key->matches(QKeySequence::Paste) || QApplication::activeModalWidget() ||
            !owner->isVisible() || !action->isEnabled())
            return false;
        auto *widget = qobject_cast<QWidget *>(receiver);
        if (!widget || widget->window() != owner)
            return false;
        const auto *clipboard = QApplication::clipboard();
        if (!clipboard->mimeData() || !clipboard->mimeData()->hasImage())
            return false;
        if (!key->isAutoRepeat())
            open(clipboard->image());
        return true;
    }
};
}

void ACS_Wynn_Builder::setupOrderImport(QAction *importOrder) {
    const auto openOrder = [this](const QImage &screenshot) {
        const bool cisco = modeTabs->currentIndex() == 1;
        const int site = ui->siteTabs->currentIndex();
        const bool towers = !cisco && site == WynnTowers;
        if (towers && towersAction->currentIndex() != NewWlan)
            return;

        auto *tree = cisco ? tree_cisco_wynn : activeArubaTree();
        if (!tree)
            return;
        OrderImport::VenueCatalog catalog;
        QMap<QString, QCheckBox *> areas;
        const QMap<QString, QStringList> stationAreas{
            {"Red Rock", apData.redRock}, {"GVR", apData.gvr}, {"Durango", apData.durango}};
        const QMap<QString, QStringList> wynnAreas{{"Legacy", apData.wynnLegacy},
                                                   {"Encore", apData.encoreMain},
                                                   {"Expansion", apData.wynnExpansion}};
        const bool wynnMode = cisco || site == WynnEncore;
        catalog.otherAreas = wynnMode ? stationAreas : wynnAreas;
        catalog.otherTab = wynnMode ? "Aruba > Stations Casinos" : "Aruba > Wynn & Encore or Cisco";
        if (!cisco && site == Stations) {
            areas = {
                {"Red Rock", ui->chk_s_redrock}, {"GVR", ui->chk_s_gvr}, {"Durango", ui->chk_s_durango}};
            catalog.buyouts = stationAreas;
        } else if (!towers) {
            areas = {{"Legacy", cisco ? chk_cisco_legacy : ui->chk_wynn_legacy},
                     {"Encore", cisco ? chk_cisco_encore : ui->chk_encore_conv},
                     {"Expansion", cisco ? chk_cisco_expansion : ui->chk_wynn_exp}};
            catalog.buyouts = wynnAreas;
        }
        catalog.selectedCount = (cisco ? getCiscoWynnApGroups() : getSelectedGroups()).size();
        QList<QTreeWidgetItem *> items;
        for (int i = 0; i < tree->topLevelItemCount(); ++i) {
            auto *parent = tree->topLevelItem(i);
            for (int j = 0; j < parent->childCount(); ++j) {
                auto *item = parent->child(j);
                // A venue match must never choose a shared Towers group.
                if (!towers)
                    catalog.rooms.insert(item->data(0, Qt::UserRole).toString(), item->text(0));
                items << item;
            }
        }
        OrderImport::Order order;
        if (!OrderImport::review(this, cisco ? QString("Cisco") : siteDisplayName(site), cisco, order,
                                 catalog, screenshot))
            return;
        if (cisco != (modeTabs->currentIndex() == 1) || site != ui->siteTabs->currentIndex())
            return;
        // Replace both kinds of selection together. An old buyout must never
        // silently expand a new single-room order.
        if (!order.coverage.keepCurrent) {
            QSignalBlocker block(tree);
            if (towers)
                towersGroup->clear();

            for (auto *item : items)
                item->setCheckState(0,
                                    order.coverage.groups.contains(item->data(0, Qt::UserRole).toString())
                                        ? Qt::Checked
                                        : Qt::Unchecked);
            for (auto it = areas.cbegin(); it != areas.cend(); ++it) {
                QSignalBlocker quiet(it.value());
                it.value()->setChecked(order.coverage.buyouts.contains(it.key()));
            }
        }
        if (cisco) {
            chkCiscoSplashPage->setChecked(false);
            chkCiscoNoPassword->setChecked(false);
            ciscoCompanyName->setText(order.company);
            ciscoRemovalDate->setText(order.removal);
            ciscoMaxClients->setText(order.devices);
            ciscoSsid->setText(order.ssid);
            ciscoPassword->setText(order.password);
        } else {
            chkArubaSplashPage->setChecked(false);
            chkArubaNoPassword->setChecked(false);
            ui->combo_auth->setCurrentText("WPA2-PSK");
            ui->entry_essid->setText(order.ssid);
            ui->entry_psk->setText(order.password);
        }
        if (towers)
            syncTowersForm();

        revalidateInlineFields();
        updateLivePreview();
        statusBar()->showMessage(
            !order.coverage.matched() && !order.coverage.keepCurrent
                ? "Order applied. Select AP groups manually and verify the VLAN."
                : "Order applied. Verify the selected controller, VLAN and AP groups before generating.",
            8000);
    };
    connect(importOrder, &QAction::triggered, this, [openOrder] {
        openOrder({});
    });
    qApp->installEventFilter(new ScreenshotPasteFilter(this, importOrder, openOrder));
}
