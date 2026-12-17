#include "application/ACS_Wynn_Builder.h"
#include "controllers/Sites.h"
#include "controllers/aruba/ArubaConfig.h"
#include "networking/HostKeyVerifier.h"
#include "networking/HostTrust.h"
#include "ui/HostTrustDialog.h"
#include <QMessageBox>
#include <QThread>
#include <algorithm>
#include <memory>

void ACS_Wynn_Builder::handleSshLog(QString message) {
    appendOutputText(message, "Deployment console");
}

void ACS_Wynn_Builder::on_btn_deploy_clicked() {
    if (controllerDeploying || controllerTrustThread || !ui->btn_test_ssh->isEnabled())
        return;
#ifdef ACS_QA_BUILD
    statusBar()->showMessage("Controller writes are disabled in QA.", 5000);
    return;
#endif
    const bool isCiscoMode = modeTabs && modeTabs->currentIndex() == 1;
    QString script = ui->text_output->toPlainText();
    if (!ui->btn_deploy->isEnabled() || script.trimmed().isEmpty() || script.contains("PREVIEW") ||
        script.startsWith("! ERROR:")) {
        QMessageBox::warning(this, "Wait!", "Generate a script and review it before deploying.");
        return;
    }

    QString ip = isCiscoMode ? ui->entry_ip->text().trimmed() : currentArubaControllerIp();
    QString user = ui->entry_user->text().trimmed();
    QString pass = ui->entry_ssh_pass->text();

    if (ip.isEmpty()) {
        QMessageBox::warning(this, "SSH Error",
                             isCiscoMode
                                 ? QString("Please enter the Cisco controller IP address.")
                                 : QString("No controller IP is configured for the selected site."));
        return;
    }

    if (isCiscoMode && (script.contains("! TARGET SITE:", Qt::CaseInsensitive) ||
                        ip.compare(apData.towers.ip, Qt::CaseInsensitive) == 0)) {
        QMessageBox::warning(this, "Check Cisco Target", "Use a Cisco script and Cisco controller.");
        return;
    }
    if (!isCiscoMode && !matchesArubaTarget(script, ui->siteTabs->currentIndex(), apData)) {
        QMessageBox::critical(
            this, "Check Aruba Target",
            QString("The script does not identify the selected target, %1 at %2 (%3).\n\n"
                    "Verify the site and AP groups, then regenerate the script before deploying.")
                .arg(siteDisplayName(ui->siteTabs->currentIndex()), ip, currentArubaConfigPath()));
        return;
    }

    if (!isCiscoMode && ui->siteTabs->currentIndex() == WynnTowers) {
        const auto *doc = ui->text_output->document();
        const bool detach = doc->property("removal").toBool();
        if (!doc->property("script").toBool() || doc->isModified() || script != towersScript(detach)) {
            QMessageBox::warning(
                this, "Review Wynn Towers",
                "Generate a fresh script from the Towers form. Edited scripts cannot be deployed here.");
            return;
        }
        if (!confirmTowersDeployment(detach))
            return;
    }

    // The reuse decision has to happen after the target is resolved, so switching
    // the site tab forces a fresh login instead of reusing the other site's socket.
    const bool hasReusableSession = hasActiveControllerSession(isCiscoMode, ip, user);
    const bool hasMismatchedSession = !hasReusableSession && hasControllerSessionInMode(isCiscoMode);

    if (!hasReusableSession && user.isEmpty()) {
        QMessageBox::warning(this, "SSH Error", "Please enter the controller username.");
        return;
    }

    if (!hasReusableSession && pass.isEmpty()) {
        QMessageBox::warning(this, "SSH Error", "Please enter the controller password.");
        return;
    }

    setOutputText(QString(), OutputKind::Deployment);

    ui->btn_deploy->setEnabled(false);
    controllerDeploying = true;
    ui->btn_deploy->setText("Deploying...");
    this->statusBar()->showMessage(
        isCiscoMode ? "Deploying to Cisco controller..." : "Deploying to Aruba controller...", 10000);

    // Log the destination even when reusing an SSH session.
    if (!isCiscoMode) {
        if (ui->entry_ip && ui->entry_ip->text().trimmed() != ip)
            ui->entry_ip->setText(ip);
        if (ui->entry_path && ui->entry_path->text().trimmed() != currentArubaConfigPath())
            ui->entry_path->setText(currentArubaConfigPath());
        appendOutputText(QString(">>> Aruba site target resolved from the active tab: %1 (%2)")
                             .arg(siteDisplayName(ui->siteTabs->currentIndex()), ip),
                         "Deployment console");
    }

    if (hasReusableSession) {
        appendOutputText(
            QString(
                isCiscoMode
                    ? ">>> Using the active Cisco session from CONNECT to %1. No new login will be attempted."
                    : ">>> Using the active Aruba session to %1. No new login will be attempted.")
                .arg(ip),
            "Deployment console");
        QMetaObject::invokeMethod(persistentSessionManager, "deployPersistent", Qt::QueuedConnection,
                                  Q_ARG(QString, script));
        return;
    }

    if (isCiscoMode) {
        appendOutputText(
            hasMismatchedSession
                ? QString(
                      ">>> ERROR: The active Cisco session is logged in to %1, but this deploy targets %2. "
                      "Click DISCONNECT, then CONNECT to the target before deploying.")
                      .arg(ciscoSessionIp.isEmpty() ? QString("another controller") : ciscoSessionIp, ip)
                : QString(
                      ">>> ERROR: No active Cisco session is connected. Click CONNECT first, then deploy."),
            "Deployment console");
        controllerDeploying = false;
        ui->btn_deploy->setText("Deploy");
        updateCiscoConnectionUi();
        this->statusBar()->showMessage(
            hasMismatchedSession ? "The connected Cisco controller does not match the deploy target."
                                 : "Connect to Cisco before deploying.",
            5000);
        return;
    }

    // A live Aruba session pointed somewhere else is not silently reused; the
    // connect below tears it down and logs in to the resolved controller instead.
    if (hasMismatchedSession) {
        appendOutputText(
            QString(
                ">>> The open Aruba session is logged in to %1. Closing it and logging in to %2 for this deploy.")
                .arg(ciscoSessionIp.isEmpty() ? QString("another controller") : ciscoSessionIp, ip),
            "Deployment console");
    }

    DeploymentOptions deployOptions;
    deployOptions.sendInitialEnter = isCiscoMode;
    deployOptions.useCiscoShellLogin = isCiscoMode;

    if (hasFreshTrustedControllerPreflight(ip, user, deployOptions)) {
        ui->text_output->appendPlainText(">>> Reusing recent controller preflight result.");
        pendingPersistentDeploy = true;
        pendingPersistentDeployIsCiscoMode = isCiscoMode;
        pendingPersistentDeployScript = script;
        appendOutputText(isCiscoMode ? ">>> Connecting persistent Cisco session for deployment..."
                                     : ">>> Connecting persistent Aruba session for deployment...",
                         "Deployment console");
        this->statusBar()->showMessage(isCiscoMode ? "Connecting Cisco session for deployment..."
                                                   : "Connecting Aruba session for deployment...",
                                       10000);
        QMetaObject::invokeMethod(persistentSessionManager, "connectPersistent", Qt::QueuedConnection,
                                  Q_ARG(QString, ip), Q_ARG(QString, user), Q_ARG(QString, pass),
                                  Q_ARG(bool, isCiscoMode), Q_ARG(bool, deployOptions.keyboardInteractive));
        return;
    }

    ui->text_output->appendPlainText(">>> Verifying controller reachability and host trust...");
    this->statusBar()->showMessage("Checking controller reachability and host trust...", 10000);

    auto trustResult = std::make_shared<HostTrustProbeResult>();
    controllerTrustThread = QThread::create([trustResult, ip, user, deployOptions]() {
        *trustResult = inspectTrustedHost(ip, user, deployOptions);
    });

    QThread *trustThread = controllerTrustThread;
    connect(
        trustThread, &QThread::finished, this,
        [this, trustThread, trustResult, ip, user, pass, deployOptions, isCiscoMode, script]() {
            if (controllerTrustThread == trustThread)
                controllerTrustThread = nullptr;
            trustThread->deleteLater();

            auto restoreDeployUi = [this]() {
                controllerDeploying = false;
                ui->btn_deploy->setEnabled(true);
                ui->btn_deploy->setText("Deploy");
                updateCiscoConnectionUi();
                this->statusBar()->showMessage("Deployment cancelled.", 5000);
            };

            if (!trustResult->errorMessage.isEmpty()) {
                clearTrustedControllerPreflightCache();
                appendOutputText(">>> ERROR: " + trustResult->errorMessage, "Deployment console");
                restoreDeployUi();
                return;
            }

            if (trustResult->needsApproval) {
                if (!confirmHostKey(this, ip, *trustResult, isCiscoMode)) {
                    clearTrustedControllerPreflightCache();
                    appendOutputText(">>> ERROR: Host trust was cancelled.", "Deployment console");
                    restoreDeployUi();
                    return;
                }

                QString saveTrustError;
                if (!saveTrustedHost(ip, user, deployOptions, trustResult->fingerprint, &saveTrustError)) {
                    clearTrustedControllerPreflightCache();
                    appendOutputText(">>> ERROR: " + saveTrustError, "Deployment console");
                    restoreDeployUi();
                    return;
                }
            }

            rememberTrustedControllerPreflight(ip, user, deployOptions);
            pendingPersistentDeploy = true;
            pendingPersistentDeployIsCiscoMode = isCiscoMode;
            pendingPersistentDeployScript = script;
            appendOutputText(isCiscoMode ? ">>> Connecting persistent Cisco session for deployment..."
                                         : ">>> Connecting persistent Aruba session for deployment...",
                             "Deployment console");
            this->statusBar()->showMessage(isCiscoMode ? "Connecting Cisco session for deployment..."
                                                       : "Connecting Aruba session for deployment...",
                                           10000);
            QMetaObject::invokeMethod(persistentSessionManager, "connectPersistent", Qt::QueuedConnection,
                                      Q_ARG(QString, ip), Q_ARG(QString, user), Q_ARG(QString, pass),
                                      Q_ARG(bool, isCiscoMode),
                                      Q_ARG(bool, deployOptions.keyboardInteractive));
        });
    controllerTrustThread->start();
}
