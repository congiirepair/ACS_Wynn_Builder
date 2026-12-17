#include "controllers/aruba/Profiles.h"
#include "application/ACS_Wynn_Builder.h"
#include "controllers/Sites.h"
#include "controllers/cisco/CiscoConfig.h"
#include "networking/HostKeyVerifier.h"
#include "ui/ProvisioningWizard.h"
#include <QMessageBox>

void ACS_Wynn_Builder::on_btn_reset_clicked() {
    ui->entry_essid->clear();
    ui->entry_vlan->clear();
    ui->entry_psk->clear();
    arubaWynnRole.clear();
    stationsRole->setCurrentText(apData.stations.role);
    towersRole->setCurrentText(apData.towers.role);
    towersGroup->clear();
    towersExisting->clear();
    towersAction->setCurrentIndex(NewWlan);

    ui->combo_auth->clear();
    ui->combo_auth->addItems({"WPA2-PSK", "Open"});
    ui->combo_auth->setCurrentIndex(0);

    for (auto *tree : {tree_wynn, tree_stations, tree_towers}) {
        for (int i = 0; i < tree->topLevelItemCount(); ++i) {
            auto *parent = tree->topLevelItem(i);
            for (int j = 0; j < parent->childCount(); ++j)
                parent->child(j)->setCheckState(0, Qt::Unchecked);
        }
    }

    search_wynn->clear();
    search_stations->clear();

    ui->chk_wynn_legacy->setChecked(false);
    ui->chk_encore_conv->setChecked(false);
    ui->chk_wynn_exp->setChecked(false);
    ui->chk_s_redrock->setChecked(false);
    ui->chk_s_gvr->setChecked(false);
    ui->chk_s_durango->setChecked(false);
    if (chkHideSsid)
        chkHideSsid->setChecked(false);
    if (chkArubaSplashPage)
        chkArubaSplashPage->setChecked(false);

    if (ciscoCompanyName)
        ciscoCompanyName->clear();
    if (ciscoRemovalDate)
        ciscoRemovalDate->clear();
    if (ciscoSsid)
        ciscoSsid->clear();
    if (ciscoPassword)
        ciscoPassword->clear();
    if (ciscoWlanId)
        ciscoWlanId->clear();
    if (ciscoMaxClients)
        ciscoMaxClients->setText("10");
    if (ciscoVlan)
        ciscoVlan->setCurrentText(QString());
    if (search_cisco_wynn)
        search_cisco_wynn->clear();
    if (chk_cisco_legacy)
        chk_cisco_legacy->setChecked(false);
    if (chk_cisco_encore)
        chk_cisco_encore->setChecked(false);
    if (chk_cisco_expansion)
        chk_cisco_expansion->setChecked(false);
    chkCiscoSplashPage->setChecked(false);
    chkCiscoNoPassword->setChecked(false);
    if (tree_cisco_wynn) {
        for (int i = 0; i < tree_cisco_wynn->topLevelItemCount(); ++i) {
            QTreeWidgetItem *parent = tree_cisco_wynn->topLevelItem(i);
            for (int j = 0; j < parent->childCount(); ++j)
                parent->child(j)->setCheckState(0, Qt::Unchecked);
        }
    }

    on_siteTabs_currentChanged(ui->siteTabs->currentIndex());
    syncModeUi();
    clearInlineValidationState();
    updateLivePreview();
    statusBar()->showMessage("Form reset.", 3000);
}

void ACS_Wynn_Builder::on_btn_wizard_clicked() {
    if (controllerDeploying)
        return;
    QWizard wizard(this);
    wizard.setWindowTitle((modeTabs && modeTabs->currentIndex() == 1) ? "Cisco Deployment Wizard"
                                                                      : "ACS Deployment Wizard");
    wizard.resize(650, 700);
    wizard.setWizardStyle(QWizard::ModernStyle);
    wizard.setButtonText(QWizard::CommitButton, "Deploy configuration");

    if (modeTabs && modeTabs->currentIndex() == 1) {
        const bool hasActiveCiscoConnection = hasActiveCiscoSession();
        QStringList interfaceOptions = apData.ciscoInterfaces;
        for (const QString &fallbackInterface : defaultCiscoInterfaceList()) {
            if (!interfaceOptions.contains(fallbackInterface))
                interfaceOptions << fallbackInterface;
        }
        interfaceOptions.sort();

        CiscoConnectWizardPage *connectPage = nullptr;
        const QString detailsTitle =
            hasActiveCiscoConnection ? "Step 1: Cisco WLAN Details" : "Step 2: Cisco WLAN Details";
        const QString groupsTitle = hasActiveCiscoConnection ? "Step 2: Cisco AP Group Selection"
                                                             : "Step 3: Cisco AP Group Selection";
        const QString previewTitle = hasActiveCiscoConnection ? "Step 3: Cisco Configuration Preview"
                                                              : "Step 4: Cisco Configuration Preview";
        const QString deployTitle =
            hasActiveCiscoConnection ? "Step 4: Cisco Deployment" : "Step 5: Cisco Deployment";

        if (!hasActiveCiscoConnection)
            connectPage = new CiscoConnectWizardPage(this, "Step 1: Cisco Controller Connection");

        CiscoNetworkPage *networkPage = new CiscoNetworkPage(interfaceOptions, detailsTitle);
        CiscoCoveragePage *coveragePage = new CiscoCoveragePage(apData, groupsTitle);
        CiscoPreviewPage *previewPage = new CiscoPreviewPage(coveragePage, previewTitle);

        DeploymentOptions deployOptions;
        deployOptions.sendInitialEnter = true;
        deployOptions.useCiscoShellLogin = true;
        DeploymentPage *deployPage =
            new DeploymentPage(previewPage->configPreview, this, deployOptions, deployTitle);

        if (connectPage)
            wizard.addPage(connectPage);
        wizard.addPage(networkPage);
        wizard.addPage(coveragePage);
        wizard.addPage(previewPage);
        wizard.addPage(deployPage);

        wizard.setField("cisco_company", ciscoCompanyName ? ciscoCompanyName->text() : QString());
        wizard.setField("cisco_removal", ciscoRemovalDate ? ciscoRemovalDate->text() : QString());
        wizard.setField("cisco_ssid", ciscoSsid ? ciscoSsid->text() : QString());
        wizard.setField("cisco_psk", ciscoPassword ? ciscoPassword->text() : QString());
        wizard.setField("cisco_no_password", chkCiscoNoPassword->isChecked());
        wizard.setField("cisco_splash_page", chkCiscoSplashPage->isChecked());
        wizard.setField("cisco_wlan_id", ciscoWlanId ? ciscoWlanId->text() : QString());
        wizard.setField("cisco_max_clients", ciscoMaxClients ? ciscoMaxClients->text() : QString());
        wizard.setField("cisco_vlan", ciscoVlan ? ciscoVlan->currentText() : QString());
        wizard.setField("ip", apData.ciscoControllerIp);
        wizard.setField("user", ui->entry_user->text().trimmed());
        wizard.setField("pass", ui->entry_ssh_pass->text());

        if (chk_cisco_legacy)
            coveragePage->chkLegacy->setChecked(chk_cisco_legacy->isChecked());
        if (chk_cisco_encore)
            coveragePage->chkEncore->setChecked(chk_cisco_encore->isChecked());
        if (chk_cisco_expansion)
            coveragePage->chkExpansion->setChecked(chk_cisco_expansion->isChecked());

        if (tree_cisco_wynn) {
            for (int i = 0; i < tree_cisco_wynn->topLevelItemCount(); ++i) {
                QTreeWidgetItem *sourceParent = tree_cisco_wynn->topLevelItem(i);
                for (int j = 0; j < sourceParent->childCount(); ++j) {
                    QTreeWidgetItem *sourceChild = sourceParent->child(j);
                    if (sourceChild->checkState(0) != Qt::Checked)
                        continue;
                    coveragePage->initialCheckedGroups << sourceChild->data(0, Qt::UserRole).toString();
                }
            }
        }

        coveragePage->initializePage();

        if (wizard.exec() == QDialog::Accepted)
            setOutputText(previewPage->configPreview->toPlainText(), OutputKind::Generated);
        return;
    }

    ArubaCoveragePage *arubaCoverage = new ArubaCoveragePage(apData);
    ArubaPreviewPage *arubaPreview = new ArubaPreviewPage(arubaCoverage, apData);

    wizard.addPage(new ArubaNetworkPage);
    wizard.addPage(new ArubaSecurityPage);
    wizard.addPage(new ArubaSitePage(false)); // Towers has a dedicated, reviewed workflow.
    wizard.addPage(arubaCoverage);
    wizard.addPage(new ControllerLoginPage(apData));
    wizard.addPage(arubaPreview);
    wizard.addPage(new DeploymentPage(arubaPreview->configPreview, this));

    syncArubaTargetFields();
    wizard.setField("auth", ui->combo_auth->currentText());
    wizard.setField("psk", ui->entry_psk->text());
    wizard.setField("splash_page_aruba", chkArubaSplashPage->isChecked());
    wizard.setField("site", ui->siteTabs->currentIndex());
    wizard.setField("stationsRole", stationsRole->currentText());
    wizard.setField("towersRole", towersRole->currentText());
    wizard.setField("ip", currentArubaControllerIp());
    wizard.setField("user", ui->entry_user->text().trimmed());
    wizard.setField("pass", ui->entry_ssh_pass->text());

    if (wizard.exec() == QDialog::Accepted)
        setOutputText(arubaPreview->configPreview->toPlainText(), OutputKind::Generated);
}

void ACS_Wynn_Builder::on_siteTabs_currentChanged(int index) {
    syncArubaTargetFields();
    const auto target = apData.target(index);
    QWidget *roleField = ui->entry_role;
    if (index == Stations)
        roleField = stationsRole;
    if (index == WynnTowers)
        roleField = towersRole;
    ui->label_role->setBuddy(roleField);
    ui->entry_role->setVisible(index == WynnEncore);
    stationsRole->setVisible(index == Stations);
    towersRole->setVisible(index == WynnTowers);
    if (index == WynnEncore) {
        ui->entry_role->setText(arubaWynnRole.isEmpty() ? target.role : arubaWynnRole);
        ui->entry_role->setPlaceholderText(target.role);
    }

    dropStaleArubaSession();

    updateBuyoutOptionsUi();
    if (!modeTabs || modeTabs->currentIndex() == 0)
        updateLivePreview();
}

// A site change invalidates the Aruba session only.
void ACS_Wynn_Builder::dropStaleArubaSession() {
    if (!persistentSessionManager || !hasControllerSessionInMode(false))
        return;

    const QString target = currentArubaControllerIp();
    if (normalizedControllerIdentity(ciscoSessionIp) == normalizedControllerIdentity(target))
        return;

    // Reported on the status bar rather than the output panel: the panel is about
    // to be repainted with the new site's live preview anyway.
    this->statusBar()->showMessage(
        QString("Site changed. Closed the Aruba session to %1; the next deploy logs in to %2.")
            .arg(ciscoSessionIp.isEmpty() ? QString("the previous controller") : ciscoSessionIp, target),
        6000);
    QMetaObject::invokeMethod(persistentSessionManager, "disconnectPersistent", Qt::QueuedConnection);
}

QString ACS_Wynn_Builder::currentArubaControllerIp() const {
    return apData.target(ui->siteTabs->currentIndex()).ip;
}

QString ACS_Wynn_Builder::currentArubaConfigPath() const {
    return apData.target(ui->siteTabs->currentIndex()).path;
}

void ACS_Wynn_Builder::syncArubaTargetFields() {
    if (!ui || !ui->entry_ip || !ui->entry_path)
        return;

    ui->entry_ip->setText(currentArubaControllerIp());
    ui->entry_path->setText(currentArubaConfigPath());
}

void ACS_Wynn_Builder::syncModeUi() {
    const bool isCiscoMode = modeTabs && modeTabs->currentIndex() == 1;
    const int minimumWindowHeight = isCiscoMode ? 560 : 540;

    ui->card1->setVisible(!isCiscoMode);
    ui->card4->setVisible(!isCiscoMode);

    ui->btn_wizard->setVisible(false);
    ui->btn_generate->setVisible(!isCiscoMode);
    ui->btn_remove->setVisible(!isCiscoMode);
    ui->btn_generate_cisco->setVisible(isCiscoMode);

    ui->btn_copy->setText("Copy");
    ui->btn_deploy->setText("Deploy");
    ui->btn_deploy->setEnabled(true);
    if (ui->btn_open_mremote)
        ui->btn_open_mremote->hide();
    if (ciscoFrame)
        ciscoFrame->setVisible(isCiscoMode);
    if (ciscoLoginFrame)
        ciscoLoginFrame->setVisible(isCiscoMode);

    if (isCiscoMode) {
        // A live session owns the target: re-entering Cisco mode must not snap the
        // field back to the configured default while a socket to a different
        // controller is still open, or the form and the session would disagree.
        ui->entry_ip->setText(hasControllerSessionInMode(true) && !ciscoSessionIp.isEmpty()
                                  ? ciscoSessionIp
                                  : apData.ciscoControllerIp);
        ui->entry_ip->setReadOnly(true);
        ui->entry_ip->setToolTip("Cisco controller IP. Edit it in the Cisco connection panel below.");
    } else {
        ui->entry_ip->setReadOnly(true);
        ui->entry_ip->setToolTip("Controller IP is selected by the site tab above.");
        syncArubaTargetFields();
        on_siteTabs_currentChanged(ui->siteTabs->currentIndex());
    }

    // Runs after entry_ip holds the mode's target, so the session-vs-target
    // comparison inside it is made against the IP the user is actually looking at.
    updateCiscoConnectionUi();

    setMinimumHeight(minimumWindowHeight);
    updateBuyoutOptionsUi();
    updateApGroupSelectionSummary();
    // Mode switch changes which fields are required (Aruba PSK vs Cisco PSK),
    // so the inline hints are recomputed for the newly visible form.
    revalidateInlineFields();
}

void ACS_Wynn_Builder::focusActiveApGroupSearch() {

    const bool isCiscoMode = modeTabs && modeTabs->currentIndex() == 1;
    QLineEdit *searchBox = nullptr;
    if (isCiscoMode)
        searchBox = search_cisco_wynn;
    else if (ui && ui->siteTabs && ui->siteTabs->currentIndex() != WynnTowers)
        searchBox = ui->siteTabs->currentIndex() == WynnEncore ? search_wynn : search_stations;

    if (searchBox && searchBox->isVisible()) {
        searchBox->setFocus(Qt::ShortcutFocusReason);
        searchBox->selectAll();
        return;
    }

    // The inline search boxes are hidden in the current layout — AP groups are
    // chosen through the selector dialog, whose own search box takes focus on
    // open. So Ctrl+F opens that dialog instead of doing nothing.
    if (btnSelectApGroups && btnSelectApGroups->isVisible() && btnSelectApGroups->isEnabled())
        btnSelectApGroups->click();
}

void ACS_Wynn_Builder::setupKeyboardShortcuts() {
    auto clickIfUsable = [](QPushButton *button) {
        if (button && button->isVisible() && button->isEnabled()) {
            button->click();
            return true;
        }
        return false;
    };

    // Ctrl+G — generate with whichever generator the active mode owns.
    QShortcut *generateShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_G), this);
    connect(generateShortcut, &QShortcut::activated, this, [this, clickIfUsable]() {
        const bool isCiscoMode = modeTabs && modeTabs->currentIndex() == 1;
        if (isCiscoMode)
            clickIfUsable(ui ? ui->btn_generate_cisco : nullptr);
        else
            clickIfUsable(ui ? ui->btn_generate : nullptr);
    });

    // Ctrl+D — deploy. Unlike GENERATE and COPY this one pushes config to a live
    // controller, and Ctrl+D is muscle memory for "duplicate"/"bookmark" in most
    // other apps. The DEPLOY button itself is unchanged; only the accidental
    // keystroke path is confirmed.
    QShortcut *deployShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_D), this);
    connect(deployShortcut, &QShortcut::activated, this, [this, clickIfUsable]() {
        QPushButton *deployButton = ui ? ui->btn_deploy : nullptr;
        if (!deployButton || !deployButton->isVisible() || !deployButton->isEnabled())
            return;

        const bool isCiscoMode = modeTabs && modeTabs->currentIndex() == 1;
        const QString target = isCiscoMode ? ui->entry_ip->text().trimmed() : currentArubaControllerIp();
        const QMessageBox::StandardButton answer =
            QMessageBox::question(this, "Deploy to controller?",
                                  QString("Ctrl+D will push the generated script to %1 now.\n\nContinue?")
                                      .arg(target.isEmpty() ? QString("the selected controller") : target),
                                  QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (answer != QMessageBox::Yes)
            return;

        clickIfUsable(deployButton);
    });

    // Ctrl+Shift+C — copy the output panel.
    QShortcut *copyShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_C), this);
    connect(copyShortcut, &QShortcut::activated, this, [this, clickIfUsable]() {
        clickIfUsable(ui ? ui->btn_copy : nullptr);
    });

    // Ctrl+F — jump to the AP-group search for the active tab.
    QShortcut *findShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_F), this);
    connect(findShortcut, &QShortcut::activated, this, [this]() {
        focusActiveApGroupSearch();
    });

    // Surface the bindings where the user will look for them.
    if (ui) {
        if (ui->btn_generate)
            ui->btn_generate->setToolTip("Build the Aruba CLI script from the form above.  (Ctrl+G)");
        if (ui->btn_generate_cisco)
            ui->btn_generate_cisco->setToolTip(
                "Build the Cisco WLAN script from the form above.  (Ctrl+G)");
        if (ui->btn_deploy)
            ui->btn_deploy->setToolTip("Push the generated script to the controller.  (Ctrl+D)");
        if (ui->btn_copy)
            ui->btn_copy->setToolTip("Copy the output panel to the clipboard.  (Ctrl+Shift+C)");
    }
    if (btnSelectApGroups)
        btnSelectApGroups->setToolTip("Choose the AP groups this SSID lands on.  (Ctrl+F)");
}
