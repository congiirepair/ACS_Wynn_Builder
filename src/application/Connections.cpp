#include <QClipboard>
#include "application/ACS_Wynn_Builder.h"
#include "application/Settings.h"
#include "networking/HostKeyVerifier.h"
#include "networking/HostTrust.h"
#include "ui/HostTrustDialog.h"
#include <QGuiApplication>
#include <QMessageBox>
#include <QTimer>
#include <QThread>
#include <QCryptographicHash>
#include <algorithm>
#include <memory>

bool ACS_Wynn_Builder::hasActiveCiscoSession() const {
    return ciscoSessionConnected && ciscoSessionIsCiscoMode;
}

bool ACS_Wynn_Builder::hasControllerSessionInMode(bool isCiscoMode) const {
    return ciscoSessionConnected && ciscoSessionIsCiscoMode == isCiscoMode;
}

bool ACS_Wynn_Builder::hasActiveControllerSession(bool isCiscoMode, const QString &expectedIp,
                                                  const QString &expectedUser) const {
    if (!hasControllerSessionInMode(isCiscoMode))
        return false;

    const QString wantedIp = normalizedControllerIdentity(expectedIp);
    if (wantedIp.isEmpty() || normalizedControllerIdentity(ciscoSessionIp) != wantedIp)
        return false;

    // An empty username means "whatever this session already authenticated as";
    // a supplied one has to match or the script would run under the wrong account.
    const QString wantedUser = normalizedControllerIdentity(expectedUser);
    if (!wantedUser.isEmpty() && normalizedControllerIdentity(ciscoSessionUser) != wantedUser)
        return false;

    return true;
}

QString ACS_Wynn_Builder::activeCiscoSessionIp() const {
    return ciscoSessionIp;
}

QString ACS_Wynn_Builder::activeCiscoSessionUser() const {
    return ciscoSessionUser;
}

QString ACS_Wynn_Builder::defaultCiscoControllerIp() const {
    return apData.ciscoControllerIp;
}

void ACS_Wynn_Builder::setCiscoSessionCredentials(const QString &ip, const QString &user,
                                                  const QString &pass) {
    if (ciscoControllerIpField)
        ciscoControllerIpField->setText(ip);
    if (ciscoControllerUserField)
        ciscoControllerUserField->setText(user);
    if (ciscoControllerPassField)
        ciscoControllerPassField->setText(pass);

    if (ui->entry_ip)
        ui->entry_ip->setText(ip);
    if (ui->entry_user)
        ui->entry_user->setText(user);
    if (ui->entry_ssh_pass)
        ui->entry_ssh_pass->setText(pass);
}

ControllerSessionManager *ACS_Wynn_Builder::controllerSessionManager() const {
    return persistentSessionManager;
}

QString ACS_Wynn_Builder::resolveMRemotePath() {
    if (!mRemoteExecutablePath.isEmpty() && QFileInfo::exists(mRemoteExecutablePath))
        return mRemoteExecutablePath;

    const QString selectedPath = QFileDialog::getOpenFileName(this, "Locate mRemoteNG", QDir::homePath(),
                                                              "Executable Files (*.exe)");

    if (selectedPath.isEmpty())
        return QString();

    mRemoteExecutablePath = selectedPath;
    QSettings settings("ACS", settingsApplication);
    settings.setValue("mremote/exe_path", mRemoteExecutablePath);
    return mRemoteExecutablePath;
}

void ACS_Wynn_Builder::setOutputText(const QString &text, OutputKind kind) {
    const bool preview = kind == OutputKind::Preview;
    const bool script = kind == OutputKind::Generated || kind == OutputKind::Removal;
    QString title;
    switch (kind) {
        case OutputKind::Preview:
            title = "Live preview";
            break;
        case OutputKind::Generated:
            title = "Generated script";
            break;
        case OutputKind::Removal:
            title = "Removal script";
            break;
        case OutputKind::Deployment:
            title = "Deployment console";
            break;
        case OutputKind::WlanIds:
            title = "WLAN IDs";
            break;
    }
    const bool error = text.startsWith("! ERROR:");
    outputTitleLabel->setText(error ? "Check configuration" : title);
    auto *editor = ui->text_output;
    if (editor->property("preview").toBool() != preview) {
        editor->setProperty("preview", preview);
        editor->style()->unpolish(editor);
        editor->style()->polish(editor);
        editor->setTabStopDistance(preview ? 102 : 28);
    }
    editor->setLineWrapMode(preview || error ? QPlainTextEdit::WidgetWidth : QPlainTextEdit::NoWrap);
    editor->document()->setProperty("script", script && !error);
    editor->document()->setProperty("preview", preview);
    editor->document()->setProperty("removal", kind == OutputKind::Removal);
    editor->document()->setProperty(
        "generatedHash", script && !error
                             ? QCryptographicHash::hash(text.toUtf8(), QCryptographicHash::Sha256)
                             : QByteArray());
    editor->setPlainText(text);
    if (kind == OutputKind::Generated && !error)
        statusBar()->showMessage("Script generated.", 3000);
}

void ACS_Wynn_Builder::appendOutputText(const QString &text, const QString &title) {
    if (!title.trimmed().isEmpty())
        outputTitleLabel->setText(title);
    ui->text_output->appendPlainText(text);
}

void ACS_Wynn_Builder::updateCiscoConnectionUi() {
    const bool isCiscoMode = modeTabs && modeTabs->currentIndex() == 1;
    const bool hasCiscoSession = isCiscoMode && ciscoSessionConnected && ciscoSessionIsCiscoMode;
    // A connected session that is logged in to a different controller than the
    // form targets must not enable DEPLOY or the WLAN-ID probe: both would run
    // against the wrong box while the status line claimed everything was fine.
    const QString ciscoTargetIp = ui->entry_ip ? ui->entry_ip->text().trimmed() : QString();
    const bool ciscoSessionMatchesTarget =
        hasCiscoSession && !ciscoTargetIp.isEmpty() &&
        normalizedControllerIdentity(ciscoSessionIp) == normalizedControllerIdentity(ciscoTargetIp);

    if (ui->btn_test_ssh) {
        ui->btn_test_ssh->setVisible(isCiscoMode);
        ui->btn_test_ssh->setProperty("destructive", hasCiscoSession);
        ui->btn_test_ssh->setText(hasCiscoSession ? "Disconnect" : "Connect");
    }
    if (btnCheckWlanIds) {
        btnCheckWlanIds->setVisible(isCiscoMode);
        btnCheckWlanIds->setEnabled(ciscoSessionMatchesTarget);
    }
    if (btnSelectApGroups) {
        btnSelectApGroups->setVisible(true);
        btnSelectApGroups->setEnabled(true);
    }
    if (ui->btn_generate_cisco) {
        ui->btn_generate_cisco->setEnabled(true);
    }
    if (ui->btn_deploy) {
        ui->btn_deploy->setEnabled(!controllerDeploying && (!isCiscoMode || ciscoSessionMatchesTarget));
    }
    if (ciscoDetailsFrame) {
        ciscoDetailsFrame->setEnabled(true);
    }
    if (ciscoConnectionStatusLabel) {
        ciscoConnectionStatusLabel->setVisible(isCiscoMode && hasCiscoSession);
        if (hasCiscoSession && !ciscoSessionMatchesTarget) {
            ciscoConnectionStatusLabel->setText(
                "Connected to " + ciscoSessionIp + ", but this form targets " +
                (ciscoTargetIp.isEmpty() ? QString("<no IP>") : ciscoTargetIp) +
                ". Click DISCONNECT, then CONNECT to the target before deploying.");
        } else if (hasCiscoSession) {
            ciscoConnectionStatusLabel->setText(
                "Connected to " + ciscoSessionIp + " as " +
                (ciscoSessionUser.isEmpty() ? QString("<unknown user>") : ciscoSessionUser));
        }
    }
}

void ACS_Wynn_Builder::on_btn_test_ssh_clicked() {
    if (!modeTabs || modeTabs->currentIndex() != 1 || controllerDeploying || pendingPersistentDeploy ||
        controllerTrustThread || !ui->btn_test_ssh->isEnabled())
        return;

    const QString ip = ui->entry_ip->text().trimmed();
    if (hasControllerSessionInMode(true)) {
        pendingAutoCiscoWlanIdSelection = false;
        QMetaObject::invokeMethod(persistentSessionManager, "disconnectPersistent", Qt::QueuedConnection);
        updateCiscoConnectionUi();
        this->statusBar()->showMessage("Cisco controller disconnected.", 5000);
        return;
    }

    const QString user = ui->entry_user->text().trimmed();
    const QString pass = ui->entry_ssh_pass->text();

    if (ip.isEmpty()) {
        QMessageBox::warning(this, "SSH Error", "Please enter the controller IP address.");
        return;
    }

    if (user.isEmpty()) {
        QMessageBox::warning(this, "SSH Error", "Please enter the controller username.");
        return;
    }

    if (pass.isEmpty()) {
        QMessageBox::warning(this, "SSH Error", "Please enter the controller password.");
        return;
    }

    setOutputText(QString(), OutputKind::Deployment);
    ui->text_output->appendPlainText(">>> Starting Cisco controller connection...");

    ui->btn_test_ssh->setEnabled(false);
    ui->btn_test_ssh->setText("Connecting...");
    ui->btn_deploy->setEnabled(false);
    pendingAutoCiscoWlanIdSelection = true;
    statusBar()->showMessage("Connecting to Cisco controller...", 10000);

    DeploymentOptions deployOptions;
    deployOptions.sendInitialEnter = true;
    deployOptions.useCiscoShellLogin = true;
    deployOptions.testOnly = true;

    if (hasFreshTrustedControllerPreflight(ip, user, deployOptions)) {
        ui->text_output->appendPlainText(">>> Reusing recent controller preflight result.");
        QMetaObject::invokeMethod(persistentSessionManager, "connectPersistent", Qt::QueuedConnection,
                                  Q_ARG(QString, ip), Q_ARG(QString, user), Q_ARG(QString, pass),
                                  Q_ARG(bool, true), Q_ARG(bool, false));
        return;
    }

    ui->text_output->appendPlainText(">>> Verifying controller reachability and host trust...");
    this->statusBar()->showMessage("Checking controller reachability and host trust...", 10000);

    auto trustResult = std::make_shared<HostTrustProbeResult>();
    controllerTrustThread = QThread::create([trustResult, ip, user, deployOptions]() {
        *trustResult = inspectTrustedHost(ip, user, deployOptions);
    });

    QThread *trustThread = controllerTrustThread;
    connect(trustThread, &QThread::finished, this,
            [this, trustThread, trustResult, ip, user, pass, deployOptions]() {
                if (controllerTrustThread == trustThread)
                    controllerTrustThread = nullptr;
                trustThread->deleteLater();

                auto restoreConnectUi = [this](const QString &error) {
                    clearTrustedControllerPreflightCache();
                    pendingAutoCiscoWlanIdSelection = false;
                    ui->btn_test_ssh->setEnabled(true);
                    updateCiscoConnectionUi();
                    statusBar()->showMessage("SSH connection cancelled.", 5000);
                    appendOutputText(">>> ERROR: " + error, "Deployment console");
                };

                if (!trustResult->errorMessage.isEmpty()) {
                    restoreConnectUi(trustResult->errorMessage);
                    return;
                }

                if (trustResult->needsApproval) {
                    if (!confirmHostKey(this, ip, *trustResult, true)) {
                        restoreConnectUi("Host trust was cancelled.");
                        return;
                    }

                    QString trustError;
                    if (!saveTrustedHost(ip, user, deployOptions, trustResult->fingerprint, &trustError)) {
                        restoreConnectUi(trustError);
                        return;
                    }
                }

                rememberTrustedControllerPreflight(ip, user, deployOptions);
                ui->text_output->appendPlainText(
                    ">>> Controller preflight passed. Opening persistent session...");
                QMetaObject::invokeMethod(persistentSessionManager, "connectPersistent",
                                          Qt::QueuedConnection, Q_ARG(QString, ip), Q_ARG(QString, user),
                                          Q_ARG(QString, pass), Q_ARG(bool, true), Q_ARG(bool, false));
            });
    controllerTrustThread->start();
}

void ACS_Wynn_Builder::checkCiscoWlanIds() {
    if (!(modeTabs && modeTabs->currentIndex() == 1))
        return;

    if (!hasActiveControllerSession(true, ui->entry_ip->text().trimmed(),
                                    ui->entry_user->text().trimmed())) {
        QMessageBox::warning(this, "Cisco Session", "Connect to the Cisco controller first.");
        return;
    }

    setOutputText(QString(), OutputKind::WlanIds);
    if (btnCheckWlanIds)
        btnCheckWlanIds->setEnabled(false);
    this->statusBar()->showMessage("Checking Cisco WLAN IDs...", 10000);
    QMetaObject::invokeMethod(persistentSessionManager, "checkWlanIdsPersistent", Qt::QueuedConnection);
}

void ACS_Wynn_Builder::on_btn_copy_clicked() {
    QGuiApplication::clipboard()->setText(ui->text_output->toPlainText());
    ui->btn_copy->setText("Copied");
    this->statusBar()->showMessage("Copied to clipboard.", 3000);
    QTimer::singleShot(2000, this, [=]() {
        ui->btn_copy->setText("Copy");
    });
}

void ACS_Wynn_Builder::on_btn_open_mremote_clicked() {
    const QString mremotePath = resolveMRemotePath();
    if (mremotePath.isEmpty()) {
        this->statusBar()->showMessage("mRemoteNG path was not selected.", 5000);
        return;
    }

    const QString currentScript = ui->text_output->toPlainText().trimmed();
    if (!ui->text_output->property("preview").toBool() && !currentScript.isEmpty() &&
        !currentScript.contains("PREVIEW")) {
        QGuiApplication::clipboard()->setText(currentScript);
        handleSshLog(">>> Current script copied to clipboard for mRemote paste.");
    }

    if (!QProcess::startDetached(mremotePath, QStringList())) {
        QMessageBox::warning(this, "mRemoteNG", "Unable to open mRemoteNG from:\n" + mremotePath);
        return;
    }

    this->statusBar()->showMessage("mRemoteNG opened.", 5000);
}
