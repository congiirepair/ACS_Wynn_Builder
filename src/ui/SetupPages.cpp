#include <QtWidgets>
#include "application/ACS_Wynn_Builder.h"
#include "controllers/Sites.h"
#include "controllers/aruba/ArubaConfig.h"
#include "controllers/cisco/CiscoConfig.h"
#include "ui/GroupPicker.h"
#include "ui/PasswordField.h"
#include "ui/ProvisioningWizard.h"
#include "ui/Widgets.h"
#include <algorithm>

ArubaNetworkPage::ArubaNetworkPage(QWidget *parent) : QWizardPage(parent) {
    setTitle("Step 1: Network Basics");
    QVBoxLayout *form = new QVBoxLayout(this);
    QLineEdit *ssid = new QLineEdit(this);
    registerField("ssid*", ssid);
    form->addWidget(new QLabel("Broadcast SSID:"));
    form->addWidget(ssid);
}

ArubaSecurityPage::ArubaSecurityPage(QWidget *parent) : QWizardPage(parent) {
    setTitle("Step 2: Security & Networking");
    QVBoxLayout *form = new QVBoxLayout(this);
    QComboBox *security = new QComboBox(this);
    security->addItems({"WPA2-PSK", "Open"});
    QLineEdit *passphrase = new QLineEdit(this);
    QLineEdit *vlan = new QLineEdit(this);
    QCheckBox *splashPage = new QCheckBox("This WLAN uses a splash page (no password required)", this);
    registerField("auth", security, "currentText");
    registerField("psk", passphrase);
    registerField("vlan*", vlan);
    registerField("splash_page_aruba", splashPage, "checked");
    form->addWidget(new QLabel("Auth Type:"));
    form->addWidget(security);
    QCheckBox *noPassword;
    form->addWidget(new QLabel("PSK:"));
    form->addLayout(wlanPasswordRow(passphrase, noPassword, splashPage, security));
    form->addWidget(new QLabel("VLAN:"));
    form->addWidget(vlan);
    form->addWidget(splashPage);

    passphrase->setPlaceholderText("At least 8 characters");
    connect(security, &QComboBox::currentTextChanged, this, &QWizardPage::completeChanged);
    connect(passphrase, &QLineEdit::textChanged, this, &QWizardPage::completeChanged);
}

bool ArubaSecurityPage::isComplete() const {
    return QWizardPage::isComplete() &&
           (field("auth").toString() == "Open" || field("psk").toString().length() >= 8);
}

ArubaSitePage::ArubaSitePage(bool towersAvailable, QWidget *parent) : QWizardPage(parent) {
    setTitle("Step 3: Property Selection");
    QVBoxLayout *l = new QVBoxLayout(this);
    QComboBox *cb = new QComboBox(this);
    cb->addItems({siteDisplayName(WynnEncore), siteDisplayName(Stations)});
    if (towersAvailable)
        cb->addItem(siteDisplayName(WynnTowers));
    registerField("site", cb, "currentIndex");
    l->addWidget(new QLabel("Select Property:"));
    l->addWidget(cb);

    auto *stationsLabel = new QLabel("Stations Casinos role", this);
    auto *stationsPicker = createStationsRolePicker(this);
    stationsLabel->setBuddy(stationsPicker);
    registerField("stationsRole", stationsPicker, "currentText", SIGNAL(currentTextChanged(QString)));
    l->addWidget(stationsLabel);
    l->addWidget(stationsPicker);
    stationsLabel->hide();
    stationsPicker->hide();
    auto *label = new QLabel("Wynn Towers role:", this);
    auto *picker = createTowersRolePicker(this);
    registerField("towersRole", picker, "currentText", SIGNAL(currentTextChanged(QString)));
    l->addWidget(label);
    l->addWidget(picker);
    label->hide();
    picker->hide();
    connect(cb, &QComboBox::currentIndexChanged, this,
            [label, picker, stationsLabel, stationsPicker](int site) {
                stationsLabel->setVisible(site == Stations);
                stationsPicker->setVisible(site == Stations);
                label->setVisible(site == WynnTowers);
                picker->setVisible(site == WynnTowers);
            });
    setLayout(l);
}

CiscoConnectWizardPage::CiscoConnectWizardPage(ACS_Wynn_Builder *owner, QString title, QWidget *parent)
    : QWizardPage(parent), wizardOwner(owner), pageTitle(std::move(title)) {
    setTitle(pageTitle);

    QVBoxLayout *layout = new QVBoxLayout(this);
    ipField = new QLineEdit(this);
    userField = new QLineEdit(this);
    passField = new QLineEdit(this);
    configurePasswordField(passField, PasswordKind::Controller);
    statusLabel = new QLabel(this);
    statusLabel->setWordWrap(true);
    connectButton = new QPushButton("Connect", this);
    connectButton->setObjectName("connectWizard");

    registerField("ip*", ipField);
    registerField("user*", userField);
    registerField("pass*", passField);

    layout->addWidget(new QLabel("Controller IP:", this));
    layout->addWidget(ipField);
    layout->addWidget(new QLabel("Username:", this));
    layout->addWidget(userField);
    layout->addWidget(new QLabel("Password:", this));
    layout->addWidget(passField);
    layout->addWidget(connectButton, 0, Qt::AlignLeft);
    layout->addWidget(statusLabel);
    layout->addStretch(1);

    connect(connectButton, &QPushButton::clicked, this, [this]() {
        if (!wizardOwner || wizardOwner->hasActiveCiscoSession())
            return;

        wizardOwner->setCiscoSessionCredentials(ipField ? ipField->text().trimmed() : QString(),
                                                userField ? userField->text().trimmed() : QString(),
                                                passField ? passField->text() : QString());
        QMetaObject::invokeMethod(wizardOwner, "on_btn_test_ssh_clicked", Qt::DirectConnection);
        refreshState();
    });

    if (wizardOwner) {
        connect(wizardOwner, &ACS_Wynn_Builder::ciscoSessionStateChanged, this, [this]() {
            refreshState();
            emit completeChanged();
        });
        connect(wizardOwner, &ACS_Wynn_Builder::ciscoSuggestedWlanIdChanged, this,
                [this](const QString &wlanId) {
                    if (wizard())
                        wizard()->setField("cisco_wlan_id", wlanId);
                });
    }
}

void CiscoConnectWizardPage::initializePage() {
    if (!wizardOwner)
        return;

    const QString activeIp = wizardOwner->activeCiscoSessionIp();
    ipField->setText(activeIp.isEmpty() ? wizardOwner->defaultCiscoControllerIp() : activeIp);
    userField->setText(wizardOwner->activeCiscoSessionUser());
    refreshState();
}

bool CiscoConnectWizardPage::isComplete() const {
    return wizardOwner && wizardOwner->hasActiveCiscoSession();
}

void CiscoConnectWizardPage::refreshState() {
    const bool connected = wizardOwner && wizardOwner->hasActiveCiscoSession();
    if (statusLabel) {
        statusLabel->setText(
            connected ? QString("Cisco controller connected to %1 as %2. Continue to the WLAN form.")
                            .arg(wizardOwner->activeCiscoSessionIp(),
                                 wizardOwner->activeCiscoSessionUser().isEmpty()
                                     ? QString("<unknown user>")
                                     : wizardOwner->activeCiscoSessionUser())
                      : "Connect to the Cisco controller before continuing.");
    }
    if (connectButton) {
        connectButton->setText(connected ? "CONNECTED" : "Connect");
        connectButton->setEnabled(!connected);
    }
}

CiscoNetworkPage::CiscoNetworkPage(const QStringList &interfaces, QString title, QWidget *parent)
    : QWizardPage(parent) {
    setTitle(title);

    QGridLayout *layout = new QGridLayout(this);
    int row = 0;

    QLineEdit *company = new QLineEdit(this);
    QLineEdit *removal = new QLineEdit(this);
    removal->setPlaceholderText("MM/DD/YYYY");
    QLineEdit *ssid = new QLineEdit(this);
    QLineEdit *password = new QLineEdit(this);
    QLineEdit *wlanId = new QLineEdit(this);
    wlanId->setValidator(new QIntValidator(1, 512, this));
    QLineEdit *maxClients = new QLineEdit(this);
    maxClients->setValidator(new QIntValidator(1, 5000, this));
    maxClients->setPlaceholderText("10");

    QComboBox *vlan = new QComboBox(this);
    vlan->setEditable(true);
    vlan->setMinimumContentsLength(14);
    vlan->setInsertPolicy(QComboBox::NoInsert);
    for (const QString &interfaceName : interfaces)
        vlan->addItem(formatCiscoInterfaceLabel(interfaceName), interfaceName);
    vlan->setCurrentIndex(-1);
    if (vlan->lineEdit())
        vlan->lineEdit()->setPlaceholderText("VLAN or interface");

    QCheckBox *splashPage = new QCheckBox("This WLAN uses a splash page (no password required)", this);

    registerField("cisco_company*", company);
    registerField("cisco_removal*", removal);
    registerField("cisco_ssid*", ssid);
    registerField("cisco_psk", password);
    registerField("cisco_wlan_id*", wlanId);
    registerField("cisco_max_clients*", maxClients);
    registerField("cisco_vlan*", vlan, "currentText", SIGNAL(currentTextChanged(QString)));
    registerField("cisco_splash_page", splashPage, "checked");

    layout->addWidget(new QLabel("Company Name:"), row, 0);
    layout->addWidget(company, row++, 1);
    layout->addWidget(new QLabel("Removal Date:"), row, 0);
    layout->addWidget(removal, row++, 1);
    layout->addWidget(new QLabel("Broadcast SSID:"), row, 0);
    layout->addWidget(ssid, row++, 1);
    layout->addWidget(new QLabel("Password:"), row, 0);
    QCheckBox *noPassword;
    layout->addLayout(wlanPasswordRow(password, noPassword, splashPage), row++, 1);
    registerField("cisco_no_password", noPassword);
    layout->addWidget(splashPage, row++, 0, 1, 2);
    layout->addWidget(new QLabel("WLAN ID:"), row, 0);
    layout->addWidget(wlanId, row++, 1);
    layout->addWidget(new QLabel("Max Clients:"), row, 0);
    layout->addWidget(maxClients, row++, 1);
    layout->addWidget(new QLabel("Interface / VLAN:"), row, 0);
    layout->addWidget(vlan, row++, 1);

    password->setPlaceholderText("At least 8 characters");
    connect(password, &QLineEdit::textChanged, this, &QWizardPage::completeChanged);
    connect(noPassword, &QCheckBox::toggled, this, &QWizardPage::completeChanged);
}

bool CiscoNetworkPage::isComplete() const {
    return QWizardPage::isComplete() &&
           (field("cisco_no_password").toBool() || field("cisco_psk").toString().length() >= 8);
}

CiscoCoveragePage::CiscoCoveragePage(ApGroupData data, QString title, QWidget *parent)
    : QWizardPage(parent), apData(std::move(data)) {
    setTitle(title);

    QVBoxLayout *layout = new QVBoxLayout(this);
    QGridLayout *bulkLayout = new QGridLayout();

    chkLegacy = new QCheckBox("Legacy buyout", this);
    chkEncore = new QCheckBox("Encore buyout", this);
    chkExpansion = new QCheckBox("Expansion buyout", this);
    bulkLayout->addWidget(chkLegacy, 0, 0);
    bulkLayout->addWidget(chkEncore, 0, 1);
    bulkLayout->addWidget(chkExpansion, 1, 0);
    layout->addLayout(bulkLayout);

    searchBox = new QLineEdit(this);
    searchBox->setPlaceholderText("Search Cisco AP Groups...");
    layout->addWidget(searchBox);

    apTreeWidget = apGroupPicker(this);
    layout->addWidget(apTreeWidget);

    connect(searchBox, &QLineEdit::textChanged, [this](const QString &text) {
        for (int i = 0; i < apTreeWidget->topLevelItemCount(); ++i) {
            QTreeWidgetItem *parent = apTreeWidget->topLevelItem(i);
            bool parentMatches = parent->text(0).contains(text, Qt::CaseInsensitive);
            bool hasVisibleChild = false;
            for (int j = 0; j < parent->childCount(); ++j) {
                QTreeWidgetItem *child = parent->child(j);
                bool childMatches = child->text(0).contains(text, Qt::CaseInsensitive);
                child->setHidden(!(parentMatches || childMatches));
                if (!child->isHidden())
                    hasVisibleChild = true;
            }
            parent->setHidden(!(parentMatches || hasVisibleChild));
            if (!text.isEmpty())
                parent->setExpanded(true);
        }
    });

    connect(chkLegacy, &QCheckBox::toggled, this, [this]() {
        applyBulkSelections();
    });
    connect(chkEncore, &QCheckBox::toggled, this, [this]() {
        applyBulkSelections();
    });
    connect(chkExpansion, &QCheckBox::toggled, this, [this]() {
        applyBulkSelections();
    });
}

void CiscoCoveragePage::initializePage() {
    apTreeWidget->clear();
    addTreeCategory(apTreeWidget, "Wynn legacy", apData.wynnLegacy);
    addTreeCategory(apTreeWidget, "Encore", apData.encoreMain);
    addTreeCategory(apTreeWidget, "Expansion", apData.wynnExpansion);
    addTreeCategory(apTreeWidget, "Miscellaneous", ciscoWizardMiscGroups());
    applyBulkSelections();

    if (!initialCheckedGroups.isEmpty()) {
        for (int i = 0; i < apTreeWidget->topLevelItemCount(); ++i) {
            QTreeWidgetItem *parent = apTreeWidget->topLevelItem(i);
            for (int j = 0; j < parent->childCount(); ++j) {
                QTreeWidgetItem *child = parent->child(j);
                if (initialCheckedGroups.contains(child->data(0, Qt::UserRole).toString()))
                    child->setCheckState(0, Qt::Checked);
            }
        }
    }
}

void CiscoCoveragePage::applyBulkSelections() {
    auto applyList = [&](const QStringList &groups, bool checked) {
        for (int i = 0; i < apTreeWidget->topLevelItemCount(); ++i) {
            QTreeWidgetItem *parent = apTreeWidget->topLevelItem(i);
            for (int j = 0; j < parent->childCount(); ++j) {
                QTreeWidgetItem *child = parent->child(j);
                if (groups.contains(child->data(0, Qt::UserRole).toString()))
                    child->setCheckState(0, checked ? Qt::Checked : Qt::Unchecked);
            }
        }
    };

    applyList(apData.wynnLegacy, chkLegacy->isChecked());
    applyList(apData.encoreMain, chkEncore->isChecked());
    applyList(apData.wynnExpansion, chkExpansion->isChecked());
}

ArubaCoveragePage::ArubaCoveragePage(ApGroupData data, QWidget *parent)
    : QWizardPage(parent), apData(std::move(data)) {
    setTitle("Step 4: AP Group Selection");
    QVBoxLayout *l = new QVBoxLayout(this);

    searchBox = new QLineEdit(this);
    searchBox->setPlaceholderText("Search AP groups");
    l->addWidget(searchBox);

    apTreeWidget = apGroupPicker(this);
    l->addWidget(apTreeWidget);
    setLayout(l);

    connect(searchBox, &QLineEdit::textChanged, [this](const QString &text) {
        for (int i = 0; i < apTreeWidget->topLevelItemCount(); ++i) {
            QTreeWidgetItem *parent = apTreeWidget->topLevelItem(i);
            bool parentMatches = parent->text(0).contains(text, Qt::CaseInsensitive);
            bool hasVisibleChild = false;
            for (int j = 0; j < parent->childCount(); ++j) {
                QTreeWidgetItem *child = parent->child(j);
                bool childMatches = child->text(0).contains(text, Qt::CaseInsensitive);
                child->setHidden(!(parentMatches || childMatches));
                if (!child->isHidden())
                    hasVisibleChild = true;
            }
            parent->setHidden(!(parentMatches || hasVisibleChild));
            if (!text.isEmpty())
                parent->setExpanded(true);
        }
    });
}

void ArubaCoveragePage::initializePage() {
    searchBox->clear();
    populateArubaTree(apTreeWidget, field("site").toInt(), apData);
}
