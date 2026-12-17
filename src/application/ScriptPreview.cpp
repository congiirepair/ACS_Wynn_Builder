#include "application/ACS_Wynn_Builder.h"
#include "controllers/Sites.h"
#include "controllers/Validation.h"
#include "controllers/WlanConfig.h"
#include "controllers/aruba/ArubaConfig.h"
#include "controllers/aruba/Profiles.h"
#include "controllers/cisco/CiscoConfig.h"
#include "ui/Widgets.h"
#include <QMessageBox>

static QString previewField(const QString &label, const QString &value) {
    return label + "\t" + (value.trimmed().isEmpty() ? QStringLiteral("—") : value.trimmed());
}

static QString previewGroups(const QStringList &groups) {
    if (groups.isEmpty())
        return "AP groups (0)";
    return QString("AP groups (%1)\n\n").arg(groups.size()) + groups.join("\n");
}

QString ACS_Wynn_Builder::towersGroupName() const {
    auto name = towersGroup->text().trimmed();
    if (name.isEmpty())
        return {};
    if (name.startsWith("ACS_", Qt::CaseInsensitive))
        name.remove(0, 4);
    return "ACS_" + name;
}

void ACS_Wynn_Builder::syncTowersForm() {
    if (!modeTabs || !apGroupSelectorFrame || !btnSelectApGroups)
        return;
    const bool aruba = modeTabs->currentIndex() == 0;
    const bool towers = aruba && ui->siteTabs->currentIndex() == WynnTowers;
    const bool link = towers && towersAction->currentIndex() == LinkWlan;
    const bool groupOnly = towers && towersAction->currentIndex() == GroupOnly;
    const bool create = !link && !groupOnly;
    towersAction->setVisible(towers);
    towersGroupRow->setVisible(towers);
    towersExisting->setVisible(link);
    towersRole->setVisible(towers && create);
    ui->label_ssid->setText(link ? "Virtual AP profile" : "SSID");
    ui->label_ssid->setBuddy(link ? towersExisting : ui->entry_essid);
    ui->label_ssid->setVisible(!groupOnly);
    for (auto *widget : QList<QWidget *>{ui->entry_essid, ui->label_vlan, ui->entry_vlan, ui->label_auth,
                                         ui->combo_auth, ui->label_psk, ui->entry_psk, ui->label_role,
                                         chkHideSsid, chkArubaNoPassword, chkArubaSplashPage})
        widget->setVisible(create);
    ui->entry_role->setVisible(aruba && ui->siteTabs->currentIndex() == WynnEncore);
    stationsRole->setVisible(aruba && ui->siteTabs->currentIndex() == Stations);
    ui->btn_remove->setVisible(aruba && !groupOnly);
    ui->btn_remove->setToolTip(towers ? "Detach an ACS WLAN only. No groups or profiles will be deleted."
                                      : "Generate a removal script.");
    apGroupSelectorFrame->setVisible(!groupOnly);
    if (!towers) {
        btnSelectApGroups->setEnabled(true);
        btnSelectApGroups->setToolTip("Select AP groups (Ctrl+F)");
        return;
    }
    // Keep custom group creation separate from changes to shared groups.
    const auto selected = getSelectedGroups();
    const bool shared = !selected.isEmpty() && existingTowersDestination(selected.first());
    const bool custom = !towersGroupName().isEmpty();
    towersGroup->setEnabled(!shared);
    towersGroup->setPlaceholderText(shared      ? "Clear selected groups to use a custom group"
                                    : groupOnly ? "Example: ACS_Customer"
                                                : "Example: ACS_Customer (optional)");
    btnSelectApGroups->setEnabled(!custom);
    btnSelectApGroups->setToolTip(custom ? "Clear the custom group to select existing groups."
                                         : "Choose ACS_Office, Fairway Villa or DigiValet groups (Ctrl+F)");
}

bool ACS_Wynn_Builder::confirmTowersDeployment(bool detach) {
    const auto groups = getSelectedGroups();
    const int action = towersAction->currentIndex();
    const QString profile =
        action == LinkWlan ? towersExisting->text().trimmed() : ui->entry_essid->text().trimmed();
    QStringList details;
    details << siteDisplayName(WynnTowers) + "   " + apData.towers.ip << apData.towers.path << "";
    if (detach)
        details << "Detach " + profile + " from the selected groups. The profile will remain."
                << "The controller must have all five matching WLAN and AAA profiles.";
    else if (action == GroupOnly)
        details << "Create a blank ACS group. No APs will move.";
    else if (action == LinkWlan)
        details << "Link the existing profile " + profile + ".";
    else
        details << "Create WLAN " + profile + "."
                << "All new WLAN and AAA profiles will use this exact SSID.";
    if (groups.isEmpty())
        details << "No group will broadcast this WLAN.";
    else if (groups.size() <= 5)
        details << "" << groups.join("\n");
    else
        details << ""
                << QString("%1 groups selected. Open Details to review all groups.").arg(groups.size());
    if (groups.contains(kOfficeGroup))
        details << "This affects every AP in ACS_Office.";
    if (groups.contains("Fairway-Villa-Wireless"))
        details << "This affects every AP in Fairway Villa.";
    QMessageBox dialog(QMessageBox::Warning, "Review Wynn Towers", QString(), QMessageBox::Cancel, this);
    dialog.setTextFormat(Qt::PlainText);
    dialog.setText(details.join("\n"));
    if (groups.size() > 5)
        dialog.setDetailedText(groups.join("\n"));
    auto *apply = dialog.addButton(detach ? "Detach WLAN" : "Deploy", QMessageBox::AcceptRole);
    apply->setProperty("destructive", detach);
    if (detach) {
        auto *ownership = new QCheckBox("I confirm ACS owns this WLAN.", &dialog);
        dialog.setCheckBox(ownership);
        apply->setEnabled(false);
        connect(ownership, &QCheckBox::toggled, apply, &QPushButton::setEnabled);
    }
    dialog.setDefaultButton(QMessageBox::Cancel);
    dialog.exec();
    return dialog.clickedButton() == apply && (!detach || dialog.checkBox()->isChecked());
}

QString ACS_Wynn_Builder::towersScript(bool detach) {
    const auto &target = apData.towers;
    const int action = towersAction->currentIndex();
    const QString ssid = ui->entry_essid->text().trimmed();
    const QString custom = towersGroupName();
    const QStringList groups = getSelectedGroups();
    const QString profile = action == LinkWlan ? towersExisting->text().trimmed() : ssid;
    if (target.ip.isEmpty() || target.path != towersConfigNode)
        return "! ERROR: Verify the Towers controller and configuration node.";
    if (custom.compare(kOfficeGroup, Qt::CaseInsensitive) == 0)
        return action == GroupOnly
                   ? "! ERROR: ACS_Office is reserved. Choose a different group name."
                   : "! ERROR: Clear the custom name and choose ACS_Office in Select groups.";
    if (!custom.isEmpty() && (!customDestination(custom) || groups != QStringList{custom}))
        return "! ERROR: Enter a single ACS group with 1-27 letters, digits, hyphens or underscores after ACS_. Start with a letter or digit.";
    for (const auto &g : groups)
        if (!allowedTowersGroup(g, apData))
            return "! ERROR: Unsupported AP group. Choose a listed group or a custom ACS group.";
    if (action == GroupOnly && (detach || custom.isEmpty()))
        return "! ERROR: Enter the name of the ACS group to create.";
    if (action != GroupOnly && (profile.isEmpty() || !safeCliValue(profile)))
        return "! ERROR: Enter a valid SSID or virtual AP profile name.";
    if (action == NewWlan && !detach) {
        return buildArubaConfig(ssid, ui->entry_vlan->text(), ui->combo_auth->currentText(),
                                ui->entry_psk->text(), towersRole->currentText(), chkHideSsid->isChecked(),
                                chkArubaSplashPage->isChecked(), WynnTowers, groups, apData, profile);
    }
    if (groups.isEmpty())
        return "! ERROR: Select existing groups or enter a custom ACS group.";
    if (detach && (profile.toUtf8().size() > 32 || profile.compare("default", Qt::CaseInsensitive) == 0))
        return "! ERROR: Enter the exact ACS-managed profile name (1-32 bytes). The default profile is protected.";
    QStringList lines;
    lines << "! TARGET SITE: " + siteDisplayName(WynnTowers) << "! TARGET CONTROLLER: " + target.ip
          << "! CONFIG NODE: " + target.path;
    if (action == GroupOnly)
        lines << "! Blank ACS group. No AP assignments or WLAN changes.";
    else if (detach)
        lines
            << "! Detach only. Confirm ACS owns this WLAN and verify all five profile names before applying."
            << "! Use the exact virtual AP name, including any prefix on older profiles.";
    else
        lines << "! Reference an existing virtual AP profile without redefining it.";
    lines << nodeCommandForSite(WynnTowers, target.path) << "configure terminal";
    for (const auto &g : groups) {
        lines << "ap-group \"" + g + "\"";
        if (action != GroupOnly)
            lines << QString(detach ? "  no virtual-ap \"" : "  virtual-ap \"") + profile + "\"";
        lines << "!";
    }
    lines << "end" << "write memory";
    return lines.join("\n");
}

QString ACS_Wynn_Builder::selectedArubaRole() const {
    switch (ui->siteTabs->currentIndex()) {
        case Stations:
            return stationsRole->currentText();
        case WynnTowers:
            return towersRole->currentText();
        default:
            return ui->entry_role->text().trimmed();
    }
}

QString ACS_Wynn_Builder::buildPreviewList() {
    const int site = ui->siteTabs->currentIndex();
    const auto target = apData.target(site);
    const QString role = selectedArubaRole();
    const auto security = chkArubaSplashPage->isChecked()   ? QString("Open with splash page")
                          : chkArubaNoPassword->isChecked() ? QString("Open")
                                                            : ui->combo_auth->currentText();
    QStringList rows;
    if (site == WynnTowers && towersAction) {
        const auto action = towersAction->currentIndex();
        const auto groups = getSelectedGroups();
        rows << previewField("Site", siteDisplayName(site)) << previewField("Controller", target.ip)
             << previewField("Action", towersAction->currentText());
        if (action == NewWlan)
            rows << previewField("SSID", ui->entry_essid->text().trimmed())
                 << previewField("Visibility", chkHideSsid->isChecked() ? "Hidden" : "Broadcast")
                 << previewField("Security", security) << previewField("VLAN", ui->entry_vlan->text())
                 << previewField("User role", role);
        else if (action == LinkWlan)
            rows << previewField("Profile", towersExisting->text().trimmed());
        rows << previewGroups(groups);
        if (action == NewWlan && groups.isEmpty())
            rows << "WLAN only. No AP group will broadcast it.";
        if (groups.contains(kOfficeGroup))
            rows << "This affects every AP in ACS_Office.";
        if (groups.contains("Fairway-Villa-Wireless"))
            rows << "Fairway applies to every AP in that group.";
        else if (!groups.isEmpty() && customDestination(groups.first()))
            rows << "No APs will move. Existing hotel WLANs are not copied.";
        return rows.join("\n\n");
    }

    rows << previewField("Site", siteDisplayName(site)) << previewField("Controller", target.ip)
         << previewField("SSID", ui->entry_essid->text())
         << previewField("Visibility", chkHideSsid->isChecked() ? "Hidden" : "Broadcast")
         << previewField("Security", security) << previewField("VLAN", ui->entry_vlan->text())
         << previewField("User role", role.isEmpty() ? target.role : role)
         << previewGroups(getSelectedGroups());
    return rows.join("\n\n");
}

QStringList ACS_Wynn_Builder::getCiscoWynnApGroups() const {
    QStringList groups;

    auto appendUnique = [&groups](const QStringList &source) {
        for (const QString &group : source) {
            if (!group.isEmpty() && group != "default" && !groups.contains(group))
                groups << group;
        }
    };

    if (chk_cisco_legacy && chk_cisco_legacy->isChecked())
        appendUnique(apData.wynnLegacy);
    if (chk_cisco_expansion && chk_cisco_expansion->isChecked())
        appendUnique(apData.wynnExpansion);
    if (chk_cisco_encore && chk_cisco_encore->isChecked())
        appendUnique(apData.encoreMain);

    if (tree_cisco_wynn) {
        for (int i = 0; i < tree_cisco_wynn->topLevelItemCount(); ++i) {
            QTreeWidgetItem *parent = tree_cisco_wynn->topLevelItem(i);
            for (int j = 0; j < parent->childCount(); ++j) {
                QTreeWidgetItem *child = parent->child(j);
                if (child->checkState(0) == Qt::Checked)
                    appendUnique({child->data(0, Qt::UserRole).toString()});
            }
        }
    }

    return groups;
}

QStringList ACS_Wynn_Builder::getCiscoWynnMiscGroups() const {
    return ciscoWizardMiscGroups();
}

QString ACS_Wynn_Builder::buildCiscoPreview() const {
    QStringList rows;
    rows << previewField("Company", ciscoCompanyName->text())
         << previewField("Removal date", ciscoRemovalDate->text())
         << previewField("SSID", ciscoSsid->text()) << previewField("WLAN ID", ciscoWlanId->text())
         << previewField("Max clients", ciscoMaxClients->text())
         << previewField("VLAN", ciscoVlan->currentText())
         << previewField("Security", chkCiscoSplashPage->isChecked()   ? "Open with splash page"
                                     : chkCiscoNoPassword->isChecked() ? "Open"
                                                                       : "WPA2-PSK")
         << previewGroups(getCiscoWynnApGroups());
    return rows.join("\n\n");
}

QString ACS_Wynn_Builder::buildConfigScript() {
    if (ui->siteTabs->currentIndex() == WynnTowers)
        return towersScript(false);

    QString ssid = ui->entry_essid->text().trimmed();
    if (ssid.isEmpty())
        return "! ERROR: Please enter a Broadcast SSID.";

    const bool splashPage = chkArubaSplashPage && chkArubaSplashPage->isChecked();
    QString auth = splashPage ? "Open" : ui->combo_auth->currentText();
    QString psk = ui->entry_psk->text();

    return buildArubaConfig(ssid, ui->entry_vlan->text(), auth, psk, selectedArubaRole(),
                            chkHideSsid && chkHideSsid->isChecked(), splashPage,
                            ui->siteTabs->currentIndex(), getSelectedGroups(), apData);
}

QString ACS_Wynn_Builder::buildCiscoConfigScript() {
    return buildCiscoWlanConfig(
        ciscoSsid->text().trimmed(), ciscoVlan->currentText().trimmed(), ciscoPassword->text(),
        ciscoWlanId->text().trimmed(), ciscoCompanyName->text().trimmed(),
        ciscoRemovalDate->text().trimmed(), ciscoMaxClients->text().trimmed(),
        ciscoSecurity(chkCiscoNoPassword->isChecked(), chkCiscoSplashPage->isChecked()),
        getCiscoWynnApGroups());
}

void ACS_Wynn_Builder::updateLivePreview() {
    const bool cisco = modeTabs && modeTabs->currentIndex() == 1;
    setOutputText(cisco ? buildCiscoPreview() : buildPreviewList(), OutputKind::Preview);
    updateApGroupSelectionSummary();
}

void ACS_Wynn_Builder::on_btn_generate_clicked() {
    setOutputText(buildConfigScript(), OutputKind::Generated);
}

void ACS_Wynn_Builder::on_btn_generate_cisco_clicked() {
    setOutputText(buildCiscoConfigScript(), OutputKind::Generated);
}

void ACS_Wynn_Builder::switchControllerMode(int) {
    syncModeUi();
    updateLivePreview();
}

void ACS_Wynn_Builder::on_btn_remove_clicked() {
    if (ui->siteTabs->currentIndex() == WynnTowers) {
        setOutputText(towersScript(true), OutputKind::Removal);
        return;
    }

    QString ssid = ui->entry_essid->text().trimmed();
    if (ssid.isEmpty()) {
        QMessageBox::warning(this, "Error", "Please specify the SSID you want to remove.");
        return;
    }

    int idx = ui->siteTabs->currentIndex();
    const QString path = currentArubaConfigPath();
    const QStringList groups = getSelectedGroups();
    if (!safeCliValue(ssid) || !safeCliValue(path) || !validGroupList(groups) || groups.isEmpty()) {
        setOutputText("! ERROR: Check SSID and select the AP groups before removal.", OutputKind::Removal);
        return;
    }
    if (idx == WynnTowers) {
        setOutputText("! ERROR: Use Room WiFi to review Towers removals.", OutputKind::Removal);
        return;
    }

    QStringList config;
    config << "! === REMOVAL SCRIPT FOR: " + ssid + " ===";
    // Same site stamp as the build script: a removal aimed at the wrong property
    // is every bit as damaging as a create aimed at the wrong property.
    config << "! TARGET SITE: " + siteDisplayName(idx);
    config << "! TARGET CONTROLLER: " + currentArubaControllerIp();
    config << "! CONFIG NODE: " + path;
    config << nodeCommandForSite(idx, path);
    config << "configure terminal";

    for (const QString &g : groups) {
        config << "ap-group \"" + g + "\"" << "  no virtual-ap \"" + ssid + "\"" << "!";
    }
    config << "no wlan virtual-ap \"" + ssid + "\"";
    config << "no wlan ssid-profile \"" + ssid + "\"";
    config << "no wlan ht-ssid-profile \"" + ssid + "\"";
    config << "no aaa profile \"" + ssid + "\"";
    config << "no aaa authentication dot1x \"" + ssid + "\"";
    config << "end";
    // Dropped for the same reason as the build script: the controllers reject
    // "configuration commit" outright, so it never applied anything.
    config << "write memory";

    setOutputText(config.join("\n"), OutputKind::Removal);
    statusBar()->showMessage("Removal script generated.", 3000);
}
