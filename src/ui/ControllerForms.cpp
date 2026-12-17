#include "application/ACS_Wynn_Builder.h"
#include "application/Settings.h"
#include "controllers/aruba/Profiles.h"
#include "controllers/aruba/ArubaConfig.h"
#include "controllers/cisco/CiscoConfig.h"
#include "ui/Widgets.h"
#include "ui/PasswordField.h"
#include "ui/GroupPicker.h"

#include <QtWidgets>
void ACS_Wynn_Builder::setupArubaForm() {
    ui->entry_vlan->setValidator(new QIntValidator(1, 4094, this));
    ui->entry_path->setReadOnly(true);
    ui->entry_path->setToolTip("Controller configuration path is managed by site policy.");
    ui->entry_vlan->setPlaceholderText("1-4094 (optional)");
    ui->entry_ip->setAccessibleName("Controller IP");
    ui->entry_psk->setPlaceholderText("At least 8 characters");
    auto *controllerHeading = new QHBoxLayout;
    controllerHeading->setSpacing(12);
    ui->gridLayoutSSH->removeWidget(ui->controllerTitle);
    controllerHeading->addWidget(ui->controllerTitle);
    controllerHeading->addWidget(sectionRule(), 1);
    ui->gridLayoutSSH->addLayout(controllerHeading, 0, 0, 1, 3);
    ui->gridLayoutSSH->setContentsMargins(0, 0, 0, 0);
    ui->gridLayoutSSH->setHorizontalSpacing(12);
    ui->gridLayoutSSH->setVerticalSpacing(5);
    configurePasswordField(ui->entry_ssh_pass, PasswordKind::Controller);
    auto *network = ui->gridLayout1;
    network->setContentsMargins(0, 4, 0, 0);
    network->setVerticalSpacing(5);
    network->setHorizontalSpacing(12);
    stationsRole = createStationsRolePicker(ui->card1);
    network->addWidget(stationsRole, 6, 1);
    stationsRole->hide();
    connect(stationsRole, &QComboBox::currentTextChanged, this, &ACS_Wynn_Builder::updateLivePreview);
    towersRole = createTowersRolePicker(ui->card1);
    network->addWidget(towersRole, 6, 1);
    towersRole->hide();
    connect(towersRole, &QComboBox::currentTextChanged, this, &ACS_Wynn_Builder::updateLivePreview);
    chkHideSsid = new QCheckBox("Hide SSID", ui->card1);
    chkArubaSplashPage = new QCheckBox("Splash page (open WLAN)", ui->card1);
    network->removeWidget(ui->entry_psk);
    auto *passRow = wlanPasswordRow(ui->entry_psk, chkArubaNoPassword, chkArubaSplashPage, ui->combo_auth);
    network->addLayout(passRow, 4, 1);
    passRow->removeWidget(chkArubaNoPassword);
    auto *options = new QHBoxLayout;
    options->setContentsMargins(0, 4, 0, 0);
    options->setSpacing(10);
    options->addWidget(chkHideSsid);
    options->addWidget(chkArubaNoPassword);
    options->addWidget(chkArubaSplashPage);
    options->addStretch();
    network->addLayout(options, 7, 0, 1, 2);
    network->removeWidget(ui->networkTitle);
    auto *networkHeading = new QHBoxLayout;
    networkHeading->setSpacing(12);
    networkHeading->addWidget(ui->networkTitle);
    networkHeading->addWidget(sectionRule(), 1);
    network->addLayout(networkHeading, 0, 0, 1, 2);
    towersAction = new QComboBox(ui->card1);
    towersAction->setObjectName("towersAction");
    towersAction->setAccessibleName("Towers script type");
    towersAction->addItems({"Create WLAN", "Link existing WLAN", "Create group only"});
    networkHeading->addWidget(towersAction);
    towersExisting = new QLineEdit(ui->card1);
    towersExisting->setObjectName("towersExisting");
    towersExisting->setAccessibleName("Existing virtual AP profile");
    towersExisting->setPlaceholderText("Exact virtual AP profile name");
    network->addWidget(towersExisting, 2, 0, 1, 2);

    towersGroupRow = new QWidget;
    auto *groupRow = new QHBoxLayout(towersGroupRow);
    groupRow->setContentsMargins(0, 0, 0, 0);
    groupRow->setSpacing(12);
    towersGroup = new QLineEdit(towersGroupRow);
    towersGroup->setObjectName("customAcsGroup");
    towersGroup->setClearButtonEnabled(true);
    towersGroup->setToolTip(
        "Enter a customer name or the full ACS_ group name. Use letters, numbers, hyphens and underscores.");
    auto *label = new QLabel("Custom ACS group", towersGroupRow);
    label->setObjectName("fieldCaption");
    label->setBuddy(towersGroup);
    groupRow->addWidget(label);
    groupRow->addWidget(towersGroup, 1);
    connect(towersAction, &QComboBox::currentIndexChanged, this, [this](int action) {
        if (action == GroupOnly && tree_towers) {
            QSignalBlocker guard(tree_towers);
            for (int i = 0; i < tree_towers->topLevelItemCount(); ++i) {
                auto *category = tree_towers->topLevelItem(i);
                for (int j = 0; j < category->childCount(); ++j)
                    category->child(j)->setCheckState(0, Qt::Unchecked);
            }
        }
        updateLivePreview();
    });
    connect(towersGroup, &QLineEdit::textChanged, this, &ACS_Wynn_Builder::updateLivePreview);
    connect(towersExisting, &QLineEdit::textChanged, this, &ACS_Wynn_Builder::updateLivePreview);

    {
        QSettings settings("ACS", settingsApplication);
        mRemoteExecutablePath = settings.value("mremote/exe_path").toString();
    }
    loadApGroupsFromJson();
    auto *towersTab = new QWidget(ui->siteTabs);
    ui->siteTabs->addTab(towersTab, siteDisplayName(WynnTowers));
    tree_towers = new QTreeWidget(towersTab);
    tree_towers->hide();
    if (apData.towers.ip.isEmpty()) {
        ui->siteTabs->setTabEnabled(WynnTowers, false);
        ui->siteTabs->setTabToolTip(WynnTowers, "Check the wynn_towers settings in ap_groups.json.");
    }
    connect(ui->entry_role, &QLineEdit::textEdited, this, [this](const QString &role) {
        if (ui->siteTabs->currentIndex() == WynnEncore)
            arubaWynnRole = role;
    });
}

static bool detachWidgetFromLayout(QLayout *layout, QWidget *widget) {
    if (!layout || !widget)
        return false;

    for (int i = 0; i < layout->count(); ++i) {
        QLayoutItem *item = layout->itemAt(i);
        if (!item)
            continue;

        if (item->widget() == widget) {
            layout->removeWidget(widget);
            return true;
        }

        if (QLayout *childLayout = item->layout()) {
            if (detachWidgetFromLayout(childLayout, widget))
                return true;
        }
    }

    return false;
}

void ACS_Wynn_Builder::setupGroupControls() {
    apGroupSelectorFrame = new QFrame(this);
    apGroupSelectorFrame->setObjectName("apGroupSelectorFrame");
    QHBoxLayout *apGroupSelectorLayout = new QHBoxLayout(apGroupSelectorFrame);
    apGroupSelectorLayout->setContentsMargins(0, 9, 0, 0);
    apGroupSelectorLayout->setSpacing(10);
    auto *groupTitle = new QLabel("AP groups", apGroupSelectorFrame);
    groupTitle->setObjectName("panelTitle");
    apGroupSelectorLayout->addWidget(groupTitle);
    apGroupSummaryLabel = new QLabel(apGroupSelectorFrame);
    apGroupSummaryLabel->setObjectName("secondary");
    apGroupSelectorLayout->addWidget(apGroupSummaryLabel, 1);
    btnSelectApGroups = new QPushButton("Select groups", apGroupSelectorFrame);
    apGroupSelectorLayout->addWidget(btnSelectApGroups);
    connect(btnSelectApGroups, &QPushButton::clicked, this, &ACS_Wynn_Builder::selectApGroups);

    buyoutOptionsFrame = new QFrame(this);
    buyoutOptionsFrame->setObjectName("buyoutOptionsFrame");
    QVBoxLayout *buyoutOptionsFrameLayout = new QVBoxLayout(buyoutOptionsFrame);
    buyoutOptionsFrameLayout->setContentsMargins(0, 0, 0, 0);
    buyoutOptionsFrameLayout->setSpacing(0);

    auto createBuyoutRow = [&](QWidget *&rowWidget) {
        rowWidget = new QWidget(buyoutOptionsFrame);
        QHBoxLayout *rowLayout = new QHBoxLayout(rowWidget);
        rowLayout->setContentsMargins(0, 0, 0, 0);
        rowLayout->setSpacing(10);
        buyoutOptionsFrameLayout->addWidget(rowWidget);
        return rowLayout;
    };

    QHBoxLayout *wynnBuyoutRowLayout = createBuyoutRow(wynnBuyoutOptionsRow);
    detachWidgetFromLayout(ui->mainLayout, ui->chk_wynn_legacy);
    detachWidgetFromLayout(ui->mainLayout, ui->chk_encore_conv);
    detachWidgetFromLayout(ui->mainLayout, ui->chk_wynn_exp);
    wynnBuyoutRowLayout->addWidget(ui->chk_wynn_legacy);
    wynnBuyoutRowLayout->addWidget(ui->chk_encore_conv);
    wynnBuyoutRowLayout->addWidget(ui->chk_wynn_exp);
    wynnBuyoutRowLayout->addStretch(1);

    QHBoxLayout *stationsBuyoutRowLayout = createBuyoutRow(stationsBuyoutOptionsRow);
    detachWidgetFromLayout(ui->mainLayout, ui->chk_s_redrock);
    detachWidgetFromLayout(ui->mainLayout, ui->chk_s_gvr);
    detachWidgetFromLayout(ui->mainLayout, ui->chk_s_durango);
    stationsBuyoutRowLayout->addWidget(ui->chk_s_redrock);
    stationsBuyoutRowLayout->addWidget(ui->chk_s_gvr);
    stationsBuyoutRowLayout->addWidget(ui->chk_s_durango);
    stationsBuyoutRowLayout->addStretch(1);

    createBuyoutRow(ciscoBuyoutOptionsRow);
    buyoutOptionsFrameLayout->addStretch(0);
}

void ACS_Wynn_Builder::setupCiscoForm() {
    ciscoFrame = new QFrame(this);
    ciscoFrame->setObjectName("ciscoFrame");
    QVBoxLayout *ciscoLayout = new QVBoxLayout(ciscoFrame);
    ciscoLayout->setContentsMargins(0, 0, 0, 0);
    ciscoLayout->setSpacing(4);

    QLabel *ciscoDetailsHeader = new QLabel("Wireless network", ciscoFrame);
    ciscoDetailsHeader->setObjectName("panelTitle");
    auto *ciscoNetworkRow = new QHBoxLayout;
    ciscoNetworkRow->setSpacing(12);
    ciscoNetworkRow->addWidget(ciscoDetailsHeader);
    ciscoNetworkRow->addWidget(sectionRule(), 1);
    ciscoLayout->addLayout(ciscoNetworkRow);

    ciscoDetailsFrame = new QFrame(ciscoFrame);
    QGridLayout *ciscoDetailsLayout = new QGridLayout(ciscoDetailsFrame);
    ciscoDetailsLayout->setContentsMargins(0, 0, 0, 0);
    ciscoDetailsLayout->setHorizontalSpacing(12);
    ciscoDetailsLayout->setVerticalSpacing(4);

    auto addCiscoField = [&](int row, int column, const QString &labelText, QLineEdit *&field,
                             const QString &placeholder) {
        QLabel *label = new QLabel(labelText, ciscoDetailsFrame);
        label->setObjectName("fieldCaption");
        field = new QLineEdit(ciscoDetailsFrame);
        field->setPlaceholderText(placeholder);
        label->setBuddy(field);
        ciscoDetailsLayout->addWidget(label, row * 2, column);
        ciscoDetailsLayout->addWidget(field, row * 2 + 1, column);
    };

    addCiscoField(0, 0, "Company", ciscoCompanyName, {});
    addCiscoField(0, 1, "Removal date", ciscoRemovalDate, "MM/DD/YYYY");

    // The calendar writes the same MM/DD/YYYY format as manual entry.
    {
        ciscoDetailsLayout->removeWidget(ciscoRemovalDate);
        QWidget *removalDateRow = new QWidget(ciscoDetailsFrame);
        QHBoxLayout *removalDateLayout = new QHBoxLayout(removalDateRow);
        removalDateLayout->setContentsMargins(0, 0, 0, 0);
        removalDateLayout->setSpacing(4);
        ciscoRemovalDate->setParent(removalDateRow);
        removalDateLayout->addWidget(ciscoRemovalDate, 1);

        ciscoRemovalDateButton = new QToolButton(removalDateRow);
        ciscoRemovalDateButton->setObjectName("removalDateButton");
        ciscoRemovalDateButton->setIcon(QIcon(":/calendar.svg"));
        ciscoRemovalDateButton->setAccessibleName("Pick removal date");
        ciscoRemovalDateButton->setToolTip("Pick the removal date from a calendar.");
        ciscoRemovalDateButton->setCursor(Qt::PointingHandCursor);
        ciscoRemovalDateButton->setFocusPolicy(Qt::StrongFocus);
        ciscoRemovalDateButton->setAutoRaise(true);
        removalDateLayout->addWidget(ciscoRemovalDateButton, 0);
        connect(ciscoRemovalDateButton, &QToolButton::clicked, this,
                &ACS_Wynn_Builder::showRemovalDatePicker);

        ciscoDetailsLayout->addWidget(removalDateRow, 1, 1);
    }

    addCiscoField(1, 0, "SSID", ciscoSsid, {});
    addCiscoField(1, 1, "WLAN ID", ciscoWlanId, "1-512");
    addCiscoField(2, 0, "Passphrase", ciscoPassword, "At least 8 characters");
    ciscoPassword->setObjectName("ciscoPassword");
    addCiscoField(2, 1, "Max clients", ciscoMaxClients, "10");
    chkCiscoSplashPage = new QCheckBox("Splash page (open WLAN)", ciscoDetailsFrame);
    ciscoDetailsLayout->removeWidget(ciscoPassword);
    auto *ciscoPassRow = wlanPasswordRow(ciscoPassword, chkCiscoNoPassword, chkCiscoSplashPage);
    ciscoDetailsLayout->addLayout(ciscoPassRow, 5, 0);
    ciscoPassRow->removeWidget(chkCiscoNoPassword);
    ciscoDetailsLayout->addWidget(chkCiscoNoPassword, 6, 1);
    ciscoDetailsLayout->addWidget(chkCiscoSplashPage, 7, 1);

    QLabel *ciscoVlanLabel = new QLabel("VLAN or interface", ciscoDetailsFrame);
    ciscoVlanLabel->setObjectName("fieldCaption");
    ciscoVlan = new QComboBox(ciscoDetailsFrame);
    ciscoVlan->setEditable(true);
    ciscoVlan->setInsertPolicy(QComboBox::NoInsert);
    ciscoVlan->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    ciscoVlan->setMinimumContentsLength(10);
    ciscoVlanLabel->setBuddy(ciscoVlan);
    ciscoDetailsLayout->addWidget(ciscoVlanLabel, 6, 0);
    ciscoDetailsLayout->addWidget(ciscoVlan, 7, 0);

    btnCheckWlanIds = new QPushButton("Check WLAN IDs", ciscoFrame);
    ciscoNetworkRow->addWidget(btnCheckWlanIds);
    connect(btnCheckWlanIds, &QPushButton::clicked, this, &ACS_Wynn_Builder::checkCiscoWlanIds);

    chk_cisco_legacy = new QCheckBox("Legacy buyout", ciscoDetailsFrame);
    chk_cisco_encore = new QCheckBox("Encore buyout", ciscoDetailsFrame);
    chk_cisco_expansion = new QCheckBox("Expansion buyout", ciscoDetailsFrame);
    if (QHBoxLayout *rowLayout = qobject_cast<QHBoxLayout *>(
            ciscoBuyoutOptionsRow ? ciscoBuyoutOptionsRow->layout() : nullptr)) {
        rowLayout->addWidget(chk_cisco_legacy);
        rowLayout->addWidget(chk_cisco_encore);
        rowLayout->addWidget(chk_cisco_expansion);
        rowLayout->addStretch(1);
    }

    search_cisco_wynn = new QLineEdit(this);
    search_cisco_wynn->setPlaceholderText("Search Cisco AP Groups...");

    tree_cisco_wynn = new QTreeWidget(this);
    tree_cisco_wynn->setHeaderHidden(true);
    tree_cisco_wynn->setMinimumHeight(92);
    ciscoDetailsLayout->setColumnStretch(0, 1);
    ciscoDetailsLayout->setColumnStretch(1, 1);
    ciscoLayout->addWidget(ciscoDetailsFrame);

    ciscoLoginFrame = new QFrame(this);
    ciscoLoginFrame->setObjectName("ciscoLoginFrame");
    QVBoxLayout *ciscoLoginLayout = new QVBoxLayout(ciscoLoginFrame);
    ciscoLoginLayout->setContentsMargins(0, 0, 0, 0);
    ciscoLoginLayout->setSpacing(5);

    auto *connectionHeading = new QHBoxLayout;
    auto *ciscoConnectHeader = new QLabel("Controller", ciscoLoginFrame);
    ciscoConnectHeader->setObjectName("panelTitle");
    connectionHeading->addWidget(ciscoConnectHeader);
    ciscoConnectionStatusLabel = new QLabel(ciscoLoginFrame);
    ciscoConnectionStatusLabel->setWordWrap(true);
    ciscoConnectionStatusLabel->setObjectName("ciscoConnectionStatusLabel");
    connectionHeading->addSpacing(6);
    connectionHeading->addWidget(ciscoConnectionStatusLabel, 1);
    ciscoLoginLayout->addLayout(connectionHeading);

    auto *connection = new QGridLayout;
    connection->setHorizontalSpacing(8);
    connection->setVerticalSpacing(5);
    auto addLogin = [&](int column, const QString &title, QLineEdit *&field) {
        auto *label = new QLabel(title, ciscoLoginFrame);
        label->setObjectName("fieldCaption");
        field = new QLineEdit(ciscoLoginFrame);
        label->setBuddy(field);
        connection->addWidget(label, 0, column);
        connection->addWidget(field, 1, column);
        connection->setColumnStretch(column, 1);
    };
    addLogin(0, "Controller IP", ciscoControllerIpField);
    ciscoControllerIpField->setMinimumWidth(128);
    addLogin(1, "Username", ciscoControllerUserField);
    addLogin(2, "Password", ciscoControllerPassField);
    configurePasswordField(ciscoControllerPassField, PasswordKind::Controller);
    connection->addWidget(ui->btn_test_ssh, 1, 3);
    ciscoLoginLayout->addLayout(connection);

    ciscoWlanId->setValidator(new QIntValidator(1, 512, this));
    ciscoMaxClients->setValidator(new QIntValidator(1, 5000, this));
    if (ciscoVlan->lineEdit()) {
        ciscoVlan->lineEdit()->setValidator(new QIntValidator(1, 4094, this));
    }
    QStringList interfaceOptions = apData.ciscoInterfaces;
    for (const QString &fallbackInterface : defaultCiscoInterfaceList()) {
        if (!interfaceOptions.contains(fallbackInterface))
            interfaceOptions << fallbackInterface;
    }
    interfaceOptions.sort();
    for (const QString &interfaceOption : interfaceOptions)
        ciscoVlan->addItem(formatCiscoInterfaceLabel(interfaceOption), interfaceOption);

    ui->mainLayout->removeItem(ui->buttonLayout);
    delete ui->buttonLayout;
    ui->buttonLayout = nullptr;
    ciscoFrame->hide();
    ciscoLoginFrame->hide();

    auto mirrorLineEditText = [](QLineEdit *source, QLineEdit *target) {
        if (!source || !target)
            return;

        QObject::connect(source, &QLineEdit::textChanged, target, [source, target](const QString &text) {
            if (target->text() == text)
                return;
            QSignalBlocker blocker(target);
            target->setText(text);
        });
    };

    mirrorLineEditText(ciscoControllerIpField, ui->entry_ip);
    mirrorLineEditText(ui->entry_ip, ciscoControllerIpField);
    mirrorLineEditText(ciscoControllerUserField, ui->entry_user);
    mirrorLineEditText(ui->entry_user, ciscoControllerUserField);
    mirrorLineEditText(ciscoControllerPassField, ui->entry_ssh_pass);
    mirrorLineEditText(ui->entry_ssh_pass, ciscoControllerPassField);

    // Recheck session identity on every target edit.
    if (ui->entry_ip) {
        connect(ui->entry_ip, &QLineEdit::textChanged, this, [this](const QString &) {
            updateCiscoConnectionUi();
        });
    }
}

void ACS_Wynn_Builder::setupGroupTrees() {
    // Swap the placeholder QListWidgets from the .ui file for live QTreeWidgets.
    if (ui->list_wynn_aps->parentWidget() && ui->list_wynn_aps->parentWidget()->layout()) {
        QLayout *wynnLayout = ui->list_wynn_aps->parentWidget()->layout();
        search_wynn = new QLineEdit(this);
        search_wynn->setPlaceholderText("Search AP groups");
        tree_wynn = new QTreeWidget(this);
        tree_wynn->setHeaderHidden(true);
        wynnLayout->removeWidget(ui->list_wynn_aps);
        ui->list_wynn_aps->hide();
        wynnLayout->addWidget(search_wynn);
        wynnLayout->addWidget(tree_wynn);
        search_wynn->hide();
        tree_wynn->hide();
    }

    if (ui->list_stations_aps->parentWidget() && ui->list_stations_aps->parentWidget()->layout()) {
        QLayout *stationsLayout = ui->list_stations_aps->parentWidget()->layout();
        search_stations = new QLineEdit(this);
        search_stations->setPlaceholderText("Search AP groups");
        tree_stations = new QTreeWidget(this);
        tree_stations->setHeaderHidden(true);
        stationsLayout->removeWidget(ui->list_stations_aps);
        ui->list_stations_aps->hide();
        stationsLayout->addWidget(search_stations);
        stationsLayout->addWidget(tree_stations);
        search_stations->hide();
        tree_stations->hide();
    }

    highlighter = new ArubaHighlighter(ui->text_output->document());
    statusBar()->setSizeGripEnabled(false);

    populateArubaTree(tree_wynn, WynnEncore, apData);
    populateArubaTree(tree_stations, Stations, apData);
    populateArubaTree(tree_towers, WynnTowers, apData);
    addTreeCategory(tree_cisco_wynn, "Wynn legacy", apData.wynnLegacy);
    addTreeCategory(tree_cisco_wynn, "Encore", apData.encoreMain);
    addTreeCategory(tree_cisco_wynn, "Expansion", apData.wynnExpansion);
    addTreeCategory(tree_cisco_wynn, "Miscellaneous", getCiscoWynnMiscGroups());
}

void ACS_Wynn_Builder::connectPreviewSignals() {
    connect(ui->entry_essid, &QLineEdit::textChanged, this, &ACS_Wynn_Builder::updateLivePreview);
    connect(ui->entry_role, &QLineEdit::textEdited, this, &ACS_Wynn_Builder::updateLivePreview);
    connect(ui->entry_vlan, &QLineEdit::textChanged, this, &ACS_Wynn_Builder::updateLivePreview);
    connect(ui->entry_psk, &QLineEdit::textChanged, this, &ACS_Wynn_Builder::updateLivePreview);
    connect(ui->combo_auth, &QComboBox::currentTextChanged, this, &ACS_Wynn_Builder::updateLivePreview);
    if (chkHideSsid)
        connect(chkHideSsid, &QCheckBox::toggled, this, &ACS_Wynn_Builder::updateLivePreview);
    connect(chkArubaSplashPage, &QCheckBox::toggled, this, &ACS_Wynn_Builder::updateLivePreview);
    connect(chkArubaNoPassword, &QCheckBox::toggled, this, &ACS_Wynn_Builder::updateLivePreview);

    connect(ui->chk_wynn_legacy, &QCheckBox::toggled, this, &ACS_Wynn_Builder::updateLivePreview);
    connect(ui->chk_encore_conv, &QCheckBox::toggled, this, &ACS_Wynn_Builder::updateLivePreview);
    connect(ui->chk_wynn_exp, &QCheckBox::toggled, this, &ACS_Wynn_Builder::updateLivePreview);
    connect(ui->chk_s_redrock, &QCheckBox::toggled, this, &ACS_Wynn_Builder::updateLivePreview);
    connect(ui->chk_s_gvr, &QCheckBox::toggled, this, &ACS_Wynn_Builder::updateLivePreview);
    connect(ui->chk_s_durango, &QCheckBox::toggled, this, &ACS_Wynn_Builder::updateLivePreview);

    connect(ciscoCompanyName, &QLineEdit::textChanged, this, &ACS_Wynn_Builder::updateLivePreview);
    connect(ciscoRemovalDate, &QLineEdit::textChanged, this, &ACS_Wynn_Builder::updateLivePreview);
    connect(ciscoSsid, &QLineEdit::textChanged, this, &ACS_Wynn_Builder::updateLivePreview);
    connect(ciscoPassword, &QLineEdit::textChanged, this, &ACS_Wynn_Builder::updateLivePreview);
    connect(ciscoWlanId, &QLineEdit::textChanged, this, &ACS_Wynn_Builder::updateLivePreview);
    connect(ciscoMaxClients, &QLineEdit::textChanged, this, &ACS_Wynn_Builder::updateLivePreview);
    connect(ciscoVlan, &QComboBox::currentTextChanged, this, &ACS_Wynn_Builder::updateLivePreview);
    connect(chk_cisco_legacy, &QCheckBox::toggled, this, &ACS_Wynn_Builder::updateLivePreview);
    connect(chk_cisco_encore, &QCheckBox::toggled, this, &ACS_Wynn_Builder::updateLivePreview);
    connect(chk_cisco_expansion, &QCheckBox::toggled, this, &ACS_Wynn_Builder::updateLivePreview);
    connect(chkCiscoSplashPage, &QCheckBox::toggled, this, &ACS_Wynn_Builder::updateLivePreview);
    connect(chkCiscoNoPassword, &QCheckBox::toggled, this, &ACS_Wynn_Builder::updateLivePreview);

    connect(tree_wynn, &QTreeWidget::itemChanged, this, [this]() {
        updateLivePreview();
    });
    connect(tree_towers, &QTreeWidget::itemChanged, this, [this]() {
        updateLivePreview();
    });
    connect(tree_stations, &QTreeWidget::itemChanged, this, [this]() {
        updateLivePreview();
    });
    connect(tree_cisco_wynn, &QTreeWidget::itemChanged, this, [this]() {
        updateLivePreview();
    });

    connect(search_wynn, &QLineEdit::textChanged, this, &ACS_Wynn_Builder::onSearchWynn);
    connect(search_stations, &QLineEdit::textChanged, this, &ACS_Wynn_Builder::onSearchStations);
    connect(search_cisco_wynn, &QLineEdit::textChanged, this, &ACS_Wynn_Builder::onSearchCiscoWynn);
    search_cisco_wynn->hide();
    tree_cisco_wynn->hide();
}
