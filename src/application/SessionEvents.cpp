#include "application/ACS_Wynn_Builder.h"
#include "controllers/cisco/WlanSummary.h"
#include "networking/HostKeyVerifier.h"

void ACS_Wynn_Builder::startControllerSession() {
    persistentSessionThread = new QThread(this);
    persistentSessionManager = new ControllerSessionManager();
    persistentSessionManager->moveToThread(persistentSessionThread);
    connect(persistentSessionThread, &QThread::finished, persistentSessionManager, &QObject::deleteLater);
    connect(persistentSessionManager, &ControllerSessionManager::logMessage, this,
            &ACS_Wynn_Builder::handleSshLog);
    connect(persistentSessionManager, &ControllerSessionManager::progressChanged, this,
            [this](int done, int total) {
                if (!deployProgressBar || total <= 0)
                    return;
                if (deployProgressBar->maximum() != total)
                    deployProgressBar->setRange(0, total);
                deployProgressBar->setValue(done);
                deployProgressBar->show();
            });
    connect(persistentSessionManager, &ControllerSessionManager::connectionStateChanged, this,
            [this](bool connected, bool isCiscoMode, const QString &ip, const QString &user) {
                ciscoSessionConnected = connected;
                ciscoSessionIsCiscoMode = isCiscoMode;
                ciscoSessionIp = connected ? ip : QString();
                ciscoSessionUser = connected ? user : QString();
                if (connected) {
                    DeploymentOptions activeSessionOptions;
                    activeSessionOptions.useCiscoShellLogin = isCiscoMode;
                    rememberTrustedControllerPreflight(ip, user, activeSessionOptions);
                } else {
                    clearTrustedControllerPreflightCache();
                }
                updateCiscoConnectionUi();
                emit ciscoSessionStateChanged();
            });
    connect(persistentSessionManager, &ControllerSessionManager::connectFinished, this,
            [this](bool success, const QString &message) {
                ui->btn_test_ssh->setEnabled(true);
                if (!success) {
                    const bool wasWaitingToDeploy = pendingPersistentDeploy;
                    pendingAutoCiscoWlanIdSelection = false;
                    pendingPersistentDeploy = false;
                    pendingPersistentDeployIsCiscoMode = false;
                    pendingPersistentDeployScript.clear();
                    if (wasWaitingToDeploy) {
                        controllerDeploying = false;
                        ui->btn_deploy->setEnabled(true);
                        ui->btn_deploy->setText("Deploy");
                    }
                    appendOutputText(">>> ERROR: " + message +
                                         (wasWaitingToDeploy ? " No deployment commands were sent." : ""),
                                     "Deployment console");
                } else if (pendingPersistentDeploy &&
                           ciscoSessionIsCiscoMode == pendingPersistentDeployIsCiscoMode) {
                    const QString script = pendingPersistentDeployScript;
                    pendingPersistentDeploy = false;
                    pendingPersistentDeployIsCiscoMode = false;
                    pendingPersistentDeployScript.clear();
                    QMetaObject::invokeMethod(persistentSessionManager, "deployPersistent",
                                              Qt::QueuedConnection, Q_ARG(QString, script));
                } else if (pendingPersistentDeploy) {
                    controllerDeploying = false;
                    ui->btn_deploy->setText("Deploy");
                    pendingPersistentDeploy = false;
                    pendingPersistentDeployIsCiscoMode = false;
                    pendingPersistentDeployScript.clear();
                    appendOutputText(">>> ERROR: Session mode changed before deployment could start.",
                                     "Deployment console");
                }

                if (success && pendingAutoCiscoWlanIdSelection && ciscoSessionIsCiscoMode) {
                    if (btnCheckWlanIds)
                        btnCheckWlanIds->setEnabled(false);
                    QMetaObject::invokeMethod(persistentSessionManager, "checkWlanIdsPersistent",
                                              Qt::QueuedConnection);
                }

                updateCiscoConnectionUi();
                this->statusBar()->showMessage(message, 5000);
            });
    connect(persistentSessionManager, &ControllerSessionManager::deployFinished, this,
            [this](bool success, const QString &message) {
                controllerDeploying = false;
                ui->btn_deploy->setEnabled(true);
                ui->btn_deploy->setText("Deploy");
                if (deployProgressBar)
                    deployProgressBar->hide();
                if (!success)
                    appendOutputText(">>> ERROR: " + message, "Deployment console");

                // Refresh after a partial deployment too, provided the session survived.
                if (ciscoSessionConnected && ciscoSessionIsCiscoMode) {
                    pendingPostDeployCiscoWlanRefresh = true;
                    if (btnCheckWlanIds)
                        btnCheckWlanIds->setEnabled(false);
                    appendOutputText(">>> Refreshing Cisco WLAN ID summary after deployment...", "Output");
                    QMetaObject::invokeMethod(persistentSessionManager, "checkWlanIdsPersistent",
                                              Qt::QueuedConnection);
                }
                this->statusBar()->showMessage(message, 5000);
            });
    connect(
        persistentSessionManager, &ControllerSessionManager::wlanIdCheckFinished, this,
        [this](bool success, const QString &message, const QString &output) {
            if (!output.isEmpty())
                setOutputText(output, OutputKind::WlanIds);
            else if (!success)
                appendOutputText(">>> ERROR: " + message, "Output");

            if (success && pendingAutoCiscoWlanIdSelection && ciscoWlanId) {
                const int suggestedId = extractSuggestedCiscoWlanId(output);
                if (suggestedId > 0) {
                    ciscoWlanId->setText(QString::number(suggestedId));
                    emit ciscoSuggestedWlanIdChanged(QString::number(suggestedId));
                    QMessageBox::information(
                        this, "WLAN ID Selected",
                        QString("WLAN ID %1 has been selected and filled into the form.").arg(suggestedId));
                    this->statusBar()->showMessage(
                        QString("Cisco connected. Lowest available WLAN ID above 59 is %1.")
                            .arg(suggestedId),
                        7000);
                } else {
                    this->statusBar()->showMessage(message, 5000);
                }
            } else if (success && pendingPostDeployCiscoWlanRefresh) {
                this->statusBar()->showMessage("Cisco deployment complete. WLAN summary refreshed.", 7000);
            } else {
                this->statusBar()->showMessage(message, 5000);
            }
            pendingAutoCiscoWlanIdSelection = false;
            pendingPostDeployCiscoWlanRefresh = false;
            if (btnCheckWlanIds)
                btnCheckWlanIds->setEnabled(true);
        });
    persistentSessionThread->start();
}
