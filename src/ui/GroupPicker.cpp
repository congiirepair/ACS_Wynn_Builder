#include <QtWidgets>
#include "application/ACS_Wynn_Builder.h"
#include "controllers/Sites.h"
#include "controllers/aruba/ArubaConfig.h"
#include "controllers/aruba/Profiles.h"
#include "ui/GroupPicker.h"

static QString getCleanName(const QString &raw) {
    if (raw == kOfficeGroup)
        return raw;
    static const QList<QPair<QString, QString>> replacements = {
        {"ACS-RR-Office", "ACS Office"},
        {"ACS_GVR_Office", "ACS Office"},
        {"WYNN|ENCORE-THEATRE|LOBBY", "Theater Lobby"},
        {"WYNN|ENCORE-THEATRE", "Theater"},
        {".Boulder-Convention", "Boulder Conv"},
        {".FiestaHenderson-Convention", "Fiesta Henderson Conv"},
        {".Palace-Convention", "Palace Conv"},
        {".SantaFe-Convention", "Santa Fe Conv"},
        {".Sunset-Convention", "Sunset Conv"},
        {".Texas-Convention", "Texas Conv"},
        {"RedRock", "Red Rock"},
        {"RR-", ""},
        {"RR_", ""},
        {"GVR-", ""},
        {"DUR-", ""},
        {"_", " "},
    };

    QString clean = raw;
    for (const auto &pair : replacements)
        clean.replace(pair.first, pair.second);
    return clean;
}

// Keep Qt's native checkbox and keyboard handling. Only a left click that
// starts and ends on the same AP group label adds a new way to toggle it.
class ApGroupDelegate final : public QStyledItemDelegate {
    QPersistentModelIndex pressedLabel;

public:
    using QStyledItemDelegate::QStyledItemDelegate;

    bool editorEvent(QEvent *event, QAbstractItemModel *model, const QStyleOptionViewItem &option,
                     const QModelIndex &index) override {
        const bool press = event->type() == QEvent::MouseButtonPress;
        const bool release = event->type() == QEvent::MouseButtonRelease;
        const bool sameLabel = release && pressedLabel == index;
        if (press || release || event->type() == QEvent::MouseButtonDblClick)
            pressedLabel = QModelIndex();
        if (QStyledItemDelegate::editorEvent(event, model, option, index))
            return true;
        if ((!press && !sameLabel) || !index.parent().isValid() || index.column() != 0 ||
            !(index.flags() & Qt::ItemIsEnabled) || !(index.flags() & Qt::ItemIsUserCheckable) ||
            !index.data(Qt::CheckStateRole).isValid())
            return false;

        const auto *mouse = static_cast<QMouseEvent *>(event);
        if (mouse->button() != Qt::LeftButton)
            return false;
        auto opt = option;
        initStyleOption(&opt, index);
        auto *style = opt.widget ? opt.widget->style() : QApplication::style();
        auto label = style->subElementRect(QStyle::SE_ItemViewItemText, &opt, opt.widget);
        label.setWidth(qMin(label.width(), opt.fontMetrics.horizontalAdvance(opt.text) + 6));
        if (!label.contains(mouse->position().toPoint()))
            return false;
        if (press) {
            pressedLabel = index;
            return false;
        }
        const auto state = index.data(Qt::CheckStateRole).toInt();
        return model->setData(index, state == Qt::Checked ? Qt::Unchecked : Qt::Checked,
                              Qt::CheckStateRole);
    }
};

QTreeWidget *apGroupPicker(QWidget *parent) {
    auto *tree = new QTreeWidget(parent);
    tree->setHeaderHidden(true);
    tree->setItemDelegate(new ApGroupDelegate(tree));
    return tree;
}

void addTreeCategory(QTreeWidget *tree, const QString &title, const QStringList &items) {
    QTreeWidgetItem *header = new QTreeWidgetItem(tree);
    header->setText(0, title);
    header->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
    QFont font = tree->font();
    font.setWeight(QFont::DemiBold);
    header->setFont(0, font);

    for (const QString &name : items) {
        if (name.isEmpty())
            continue;
        QTreeWidgetItem *item = new QTreeWidgetItem(header);
        item->setText(0, getCleanName(name));
        item->setData(0, Qt::UserRole, name);
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable | Qt::ItemIsSelectable);
        item->setCheckState(0, Qt::Unchecked);
    }
}

void populateArubaTree(QTreeWidget *tree, int siteIndex, const ApGroupData &apData) {
    tree->clear();
    if (siteIndex == WynnEncore) {
        addTreeCategory(tree, "Wynn legacy", apData.wynnLegacy);
        addTreeCategory(tree, "Encore", apData.encoreMain);
        addTreeCategory(tree, "Expansion", apData.wynnExpansion);
        addTreeCategory(tree, "Miscellaneous", apData.wynnMisc);
    } else if (siteIndex == Stations) {
        addTreeCategory(tree, "Red Rock", apData.redRock);
        addTreeCategory(tree, "GVR", apData.gvr);
        addTreeCategory(tree, "Durango", apData.durango);
        addTreeCategory(tree, "Other sites", apData.stationsMisc);
    } else if (siteIndex == WynnTowers) {
        QStringList office, fairway, digi;
        for (const auto &category : apData.towersCategories) {
            for (const auto &g : category.second) {
                if (!existingTowersDestination(g))
                    continue;
                if (g == kOfficeGroup)
                    office << g;
                else if (g.startsWith("DigiValet"))
                    digi << g;
                else
                    fairway << g;
            }
        }
        if (!office.isEmpty())
            addTreeCategory(tree, "ACS", office);
        if (!fairway.isEmpty())
            addTreeCategory(tree, "Fairway Villa", fairway);
        if (!digi.isEmpty())
            addTreeCategory(tree, "DigiValet Villa Rooms", digi);
    }
}

void ACS_Wynn_Builder::onSearchWynn(const QString &text) {
    executeSearch(tree_wynn, text);
}
void ACS_Wynn_Builder::onSearchStations(const QString &text) {
    executeSearch(tree_stations, text);
}
void ACS_Wynn_Builder::onSearchCiscoWynn(const QString &text) {
    executeSearch(tree_cisco_wynn, text);
}

void ACS_Wynn_Builder::executeSearch(QTreeWidget *tree, const QString &text) {
    for (int i = 0; i < tree->topLevelItemCount(); ++i) {
        QTreeWidgetItem *parent = tree->topLevelItem(i);
        bool parentMatches = parent->text(0).contains(text, Qt::CaseInsensitive);
        bool hasVisibleChild = false;

        for (int j = 0; j < parent->childCount(); ++j) {
            QTreeWidgetItem *child = parent->child(j);
            bool childMatches = child->text(0).contains(text, Qt::CaseInsensitive);
            child->setHidden(!(parentMatches || childMatches));
            if (!child->isHidden())
                hasVisibleChild = true;
        }
        parent->setHidden(!hasVisibleChild && !parentMatches);
        if (!text.isEmpty())
            parent->setExpanded(true);
    }
}

QTreeWidget *ACS_Wynn_Builder::activeArubaTree() const {
    switch (ui->siteTabs->currentIndex()) {
        case WynnEncore:
            return tree_wynn;
        case Stations:
            return tree_stations;
        case WynnTowers:
            return tree_towers;
        default:
            return nullptr;
    }
}

QStringList ACS_Wynn_Builder::getSelectedGroups() {
    int idx = ui->siteTabs->currentIndex();
    QTreeWidget *activeTree = activeArubaTree();
    QStringList selectedGroups;

    // The trees are built partway through the constructor, so any summary refresh
    // that lands before that point reads an empty selection instead of crashing.
    if (activeTree) {
        for (int i = 0; i < activeTree->topLevelItemCount(); ++i) {
            QTreeWidgetItem *parent = activeTree->topLevelItem(i);
            for (int j = 0; j < parent->childCount(); ++j) {
                if (parent->child(j)->checkState(0) == Qt::Checked)
                    selectedGroups << parent->child(j)->data(0, Qt::UserRole).toString();
            }
        }
    }

    if (idx == WynnEncore) {
        if (ui->chk_wynn_legacy->isChecked())
            selectedGroups << apData.wynnLegacy;
        if (ui->chk_encore_conv->isChecked())
            selectedGroups << apData.encoreMain;
        if (ui->chk_wynn_exp->isChecked())
            selectedGroups << apData.wynnExpansion;
    } else if (idx == Stations) {
        if (ui->chk_s_redrock->isChecked())
            selectedGroups << apData.redRock;
        if (ui->chk_s_gvr->isChecked())
            selectedGroups << apData.gvr;
        if (ui->chk_s_durango->isChecked())
            selectedGroups << apData.durango;
    }

    if (idx == WynnTowers && towersGroup) {
        if (towersAction->currentIndex() == GroupOnly)
            selectedGroups.clear();
        const auto name = towersGroupName();
        if (!name.isEmpty() && selectedGroups.isEmpty())
            selectedGroups << name;
    }

    selectedGroups.removeDuplicates();
    selectedGroups.sort();
    return selectedGroups;
}

void ACS_Wynn_Builder::selectApGroups() {
    const bool isCiscoMode = modeTabs && modeTabs->currentIndex() == 1;
    if (!isCiscoMode && ui->siteTabs->currentIndex() == WynnTowers) {
        if (!towersGroupName().isEmpty() || towersAction->currentIndex() == GroupOnly)
            return;
        showApGroupSelectorDialog("Select existing Wynn Towers AP groups", tree_towers);
        return;
    }

    if (isCiscoMode) {
        showApGroupSelectorDialog("Select Cisco AP groups", tree_cisco_wynn);
        return;
    }

    showApGroupSelectorDialog(
        QString("Select %1 AP groups").arg(siteDisplayName(ui->siteTabs->currentIndex())),
        activeArubaTree());
}

void ACS_Wynn_Builder::updateApGroupSelectionSummary() {
    if (!apGroupSummaryLabel)
        return;

    const bool isCiscoMode = modeTabs && modeTabs->currentIndex() == 1;
    const int count = isCiscoMode ? getCiscoWynnApGroups().size() : getSelectedGroups().size();
    apGroupSummaryLabel->setText(QString("%1 selected").arg(count));
    if (!isCiscoMode && ui->siteTabs->currentIndex() == WynnTowers && towersGroup)
        syncTowersForm();
}

void ACS_Wynn_Builder::updateBuyoutOptionsUi() {
    const bool isCiscoMode = modeTabs && modeTabs->currentIndex() == 1;
    const int site = ui->siteTabs->currentIndex();

    if (buyoutOptionsFrame)
        buyoutOptionsFrame->setVisible(isCiscoMode || site != WynnTowers);
    if (wynnBuyoutOptionsRow)
        wynnBuyoutOptionsRow->setVisible(!isCiscoMode && site == WynnEncore);
    if (stationsBuyoutOptionsRow)
        stationsBuyoutOptionsRow->setVisible(!isCiscoMode && site == Stations);
    if (ciscoBuyoutOptionsRow)
        ciscoBuyoutOptionsRow->setVisible(isCiscoMode);
}

void ACS_Wynn_Builder::showApGroupSelectorDialog(const QString &title, QTreeWidget *sourceTree) {
    if (!sourceTree)
        return;

    QDialog dialog(this);
    dialog.setWindowTitle(title);
    dialog.resize(500, 580);

    QVBoxLayout *layout = new QVBoxLayout(&dialog);
    QLineEdit *searchBox = new QLineEdit(&dialog);
    searchBox->setPlaceholderText("Search AP groups");
    QTreeWidget *dialogTree = apGroupPicker(&dialog);
    dialogTree->setAccessibleName("AP groups");
    searchBox->setClearButtonEnabled(true);
    searchBox->setAccessibleName("Search AP groups");
    dialogTree->setAlternatingRowColors(sourceTree->alternatingRowColors());
    auto *empty = new QLabel("No matching groups. Try another name or room number.", &dialog);
    empty->setWordWrap(true);
    empty->hide();

    for (int i = 0; i < sourceTree->topLevelItemCount(); ++i) {
        QTreeWidgetItem *sourceParent = sourceTree->topLevelItem(i);
        QTreeWidgetItem *dialogParent = sourceParent->clone();
        dialogTree->addTopLevelItem(dialogParent);
        dialogParent->setHidden(false);
        dialogParent->setExpanded(sourceTree == tree_towers);
        for (int j = 0; j < dialogParent->childCount(); ++j)
            dialogParent->child(j)->setHidden(false);
    }

    connect(searchBox, &QLineEdit::textChanged, &dialog, [this, dialogTree, empty](const QString &text) {
        executeSearch(dialogTree, text.trimmed());
        bool any = false;
        for (int i = 0; i < dialogTree->topLevelItemCount(); ++i)
            any |= !dialogTree->topLevelItem(i)->isHidden();
        empty->setVisible(!any);
    });

    auto *buttonBox = new QDialogButtonBox(QDialogButtonBox::Cancel, &dialog);
    auto *applySelection = new QPushButton("Apply selection");
    applySelection->setObjectName("applySelection");
    buttonBox->addButton(applySelection, QDialogButtonBox::AcceptRole);
    connect(buttonBox, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttonBox, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    layout->addWidget(searchBox);
    layout->addWidget(empty);
    layout->addWidget(dialogTree, 1);
    layout->addWidget(buttonBox);

    // Ctrl+F routes here when the inline search boxes are hidden, so the search
    // field must be ready to type into the moment the dialog appears.
    searchBox->setFocus();

    if (dialog.exec() != QDialog::Accepted)
        return;

    const QSignalBlocker selections(sourceTree);
    for (int i = 0; i < sourceTree->topLevelItemCount() && i < dialogTree->topLevelItemCount(); ++i) {
        QTreeWidgetItem *sourceParent = sourceTree->topLevelItem(i);
        QTreeWidgetItem *dialogParent = dialogTree->topLevelItem(i);
        for (int j = 0; j < sourceParent->childCount() && j < dialogParent->childCount(); ++j) {
            sourceParent->child(j)->setCheckState(0, dialogParent->child(j)->checkState(0));
        }
    }

    updateLivePreview();
}
