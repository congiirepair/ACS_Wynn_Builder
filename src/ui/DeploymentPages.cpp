#include <QtWidgets>
#include "application/ACS_Wynn_Builder.h"
#include "controllers/Sites.h"
#include "controllers/WlanConfig.h"
#include "controllers/aruba/ArubaConfig.h"
#include "controllers/cisco/WlanSummary.h"
#include "networking/HostKeyVerifier.h"
#include "networking/HostTrust.h"
#include "ui/ArubaHighlighter.h"
#include "ui/HostTrustDialog.h"
#include "ui/PasswordField.h"
#include "ui/ProvisioningWizard.h"
#include "ui/Widgets.h"
#include <algorithm>
#include <functional>
#include <memory>

ControllerLoginPage::ControllerLoginPage(ApGroupData data, QString explicitIp, QString explicitUser,
                                         QString title, QWidget *parent)
    : QWizardPage(parent), apData(std::move(data)), configuredIp(std::move(explicitIp)),
      configuredUser(std::move(explicitUser)), pageTitle(std::move(title)) {
    setTitle(pageTitle);
    enableCiscoTools = pageTitle.contains("Cisco", Qt::CaseInsensitive);
    QVBoxLayout *l = new QVBoxLayout(this);
    leIP = new QLineEdit(this);
    leUser = new QLineEdit(this);
    leUser->setText(configuredUser);
    lePass = new QLineEdit(this);
    configurePasswordField(lePass, PasswordKind::Controller);
    registerField("ip*", leIP);
    registerField("user*", leUser);
    registerField("pass*", lePass);
    l->addWidget(new QLabel("Controller IP:"));
    l->addWidget(leIP);
    l->addWidget(new QLabel("Username:"));
    l->addWidget(leUser);
    l->addWidget(new QLabel("Password:"));
    l->addWidget(lePass);

    if (enableCiscoTools) {
        btnCheckWlanIds = new QPushButton("CHECK WLAN IDS", this);
        wlanSummaryOutput = new QPlainTextEdit(this);
        wlanSummaryOutput->setReadOnly(true);
        wlanSummaryOutput->setMinimumHeight(180);
        l->addWidget(btnCheckWlanIds);
        l->addWidget(new QLabel("Cisco WLAN ID Summary:"));
        l->addWidget(wlanSummaryOutput);

        connect(btnCheckWlanIds, &QPushButton::clicked, this, [this]() {
            const QString ip = leIP->text().trimmed();
            const QString user = leUser->text().trimmed();
            const QString pass = lePass->text();

            if (ip.isEmpty() || user.isEmpty() || pass.isEmpty()) {
                QMessageBox::warning(
                    this, "Missing Cisco Credentials",
                    "Enter the controller IP, username, and password before checking WLAN IDs.");
                return;
            }

            btnCheckWlanIds->setEnabled(false);
            wlanSummaryOutput->setPlainText("Checking Cisco WLAN IDs...");

            DeploymentOptions deployOptions;
            deployOptions.sendInitialEnter = true;
            deployOptions.useCiscoShellLogin = true;
            deployOptions.testOnly = true;

            auto startSummaryLookup = [this, ip, user, pass]() {
                auto summaryText = std::make_shared<QString>();
                auto summaryError = std::make_shared<QString>();
                QThread *summaryThread = QThread::create([summaryText, summaryError, ip, user, pass]() {
                    fetchCiscoWlanSummaryTrusted(ip, user, pass, summaryText.get(), summaryError.get());
                });
                connect(summaryThread, &QThread::finished, summaryThread, &QObject::deleteLater);
                connect(summaryThread, &QThread::finished, this, [this, summaryText, summaryError]() {
                    if (!summaryError->isEmpty())
                        wlanSummaryOutput->setPlainText(">>> ERROR: " + *summaryError);
                    else
                        wlanSummaryOutput->setPlainText(*summaryText);
                    btnCheckWlanIds->setEnabled(true);
                });
                summaryThread->start();
            };

            if (hasFreshTrustedControllerPreflight(ip, user, deployOptions)) {
                wlanSummaryOutput->setPlainText(
                    "Reusing recent controller preflight...\nChecking Cisco WLAN IDs...");
                startSummaryLookup();
                return;
            }

            auto trustResult = std::make_shared<HostTrustProbeResult>();
            QThread *trustThread = QThread::create([trustResult, ip, user, deployOptions]() {
                *trustResult = inspectTrustedHost(ip, user, deployOptions);
            });
            connect(trustThread, &QThread::finished, trustThread, &QObject::deleteLater);
            connect(trustThread, &QThread::finished, this,
                    [this, trustResult, ip, user, deployOptions, startSummaryLookup]() {
                        auto finishSummary = [this](const QString &text) {
                            wlanSummaryOutput->setPlainText(text);
                            btnCheckWlanIds->setEnabled(true);
                        };

                        if (!trustResult->errorMessage.isEmpty()) {
                            clearTrustedControllerPreflightCache();
                            finishSummary(">>> ERROR: " + trustResult->errorMessage);
                            return;
                        }

                        if (trustResult->needsApproval) {
                            if (!confirmHostKey(this, ip, *trustResult, true)) {
                                clearTrustedControllerPreflightCache();
                                finishSummary(">>> ERROR: Host trust was cancelled.");
                                return;
                            }

                            QString trustError;
                            if (!saveTrustedHost(ip, user, deployOptions, trustResult->fingerprint,
                                                 &trustError)) {
                                clearTrustedControllerPreflightCache();
                                finishSummary(">>> ERROR: " + trustError);
                                return;
                            }
                        }

                        rememberTrustedControllerPreflight(ip, user, deployOptions);
                        startSummaryLookup();
                    });
            trustThread->start();
        });
    }
    setLayout(l);
}

void ControllerLoginPage::initializePage() {
    if (!configuredIp.isEmpty()) {
        leIP->setText(configuredIp);
        return;
    }
    int idx = field("site").toInt();
    leIP->setText(apData.target(idx).ip);
    leIP->setReadOnly(true);
}

ArubaPreviewPage::ArubaPreviewPage(ArubaCoveragePage *apPage, ApGroupData data, QWidget *parent)
    : QWizardPage(parent), p4(apPage), apData(std::move(data)) {
    setTitle("Step 6: Configuration Preview");
    QVBoxLayout *l = new QVBoxLayout(this);
    configPreview = new QPlainTextEdit(this);
    new ArubaHighlighter(configPreview->document());
    l->addWidget(configPreview);
    setLayout(l);
    setCommitPage(true);
}

bool ArubaPreviewPage::validatePage() {
    const int site = field("site").toInt();
    const auto target = apData.target(site);
    if (field("ip").toString().trimmed() == target.ip &&
        matchesArubaTarget(configPreview->toPlainText(), site, apData))
        return true;
    QMessageBox::warning(this, "Check Aruba target",
                         "Go back and verify the site and AP groups, then regenerate the preview.");
    return false;
}

void ArubaPreviewPage::initializePage() {
    QString ssid = field("ssid").toString();
    QString vlan = field("vlan").toString();
    QString psk = field("psk").toString();
    QString auth = field("auth").toString();
    int idx = field("site").toInt();

    QStringList selectedGroups;
    for (int i = 0; i < p4->apTreeWidget->topLevelItemCount(); ++i) {
        QTreeWidgetItem *parent = p4->apTreeWidget->topLevelItem(i);
        for (int j = 0; j < parent->childCount(); ++j) {
            if (parent->child(j)->checkState(0) == Qt::Checked)
                selectedGroups << parent->child(j)->data(0, Qt::UserRole).toString();
        }
    }
    selectedGroups.removeDuplicates();
    selectedGroups.sort();

    configPreview->setPlainText(buildArubaConfig(ssid, vlan, auth, psk,
                                                 idx == Stations     ? field("stationsRole").toString()
                                                 : idx == WynnTowers ? field("towersRole").toString()
                                                                     : apData.target(idx).role,
                                                 false, field("splash_page_aruba").toBool(), idx,
                                                 selectedGroups, apData));
}

CiscoPreviewPage::CiscoPreviewPage(CiscoCoveragePage *apPage, QString title, QWidget *parent)
    : QWizardPage(parent), p2(apPage) {
    setTitle(title);
    QVBoxLayout *l = new QVBoxLayout(this);
    configPreview = new QPlainTextEdit(this);
    new ArubaHighlighter(configPreview->document());
    l->addWidget(configPreview);
    setLayout(l);
    setCommitPage(true);
}

void CiscoPreviewPage::initializePage() {
    QStringList selectedGroups;
    for (int i = 0; i < p2->apTreeWidget->topLevelItemCount(); ++i) {
        QTreeWidgetItem *parent = p2->apTreeWidget->topLevelItem(i);
        for (int j = 0; j < parent->childCount(); ++j) {
            if (parent->child(j)->checkState(0) == Qt::Checked)
                selectedGroups << parent->child(j)->data(0, Qt::UserRole).toString();
        }
    }
    selectedGroups.removeDuplicates();
    selectedGroups.sort();

    configPreview->setPlainText(buildCiscoWlanConfig(
        field("cisco_ssid").toString().trimmed(), field("cisco_vlan").toString().trimmed(),
        field("cisco_psk").toString(), field("cisco_wlan_id").toString().trimmed(),
        field("cisco_company").toString().trimmed(), field("cisco_removal").toString().trimmed(),
        field("cisco_max_clients").toString().trimmed(),
        ciscoSecurity(field("cisco_no_password").toBool(), field("cisco_splash_page").toBool()),
        selectedGroups));
}

DeploymentPage::DeploymentPage(QPlainTextEdit *preview, ACS_Wynn_Builder *owner, DeploymentOptions options,
                               QString title, QWidget *parent)
    : QWizardPage(parent), wizardOwner(owner), previewOutput(preview), deployComplete(false),
      deployOptions(options), pageTitle(std::move(title)) {
    setTitle(pageTitle);
    QVBoxLayout *l = new QVBoxLayout(this);
    sshLogOutput = new QPlainTextEdit(this);
    sshLogOutput->setReadOnly(true);
    deployProgressBar = new QProgressBar(this);
    deployProgressBar->setRange(0, 100);
    deployProgressBar->setValue(0);
    deployProgressBar->setTextVisible(true);
    deployProgressBar->setFormat("%v / %m commands");
    deployProgressBar->setMaximumHeight(16);
    deployProgressBar->hide();
    l->addWidget(new QLabel("Deployment Logs:"));
    l->addWidget(deployProgressBar);
    l->addWidget(sshLogOutput);
    setLayout(l);
}

// Shared by both deploy paths so the bar behaves identically whether the page
// used a one-shot SshWorker or the persistent session manager.
void DeploymentPage::updateDeployProgress(int done, int total) {
    if (!deployProgressBar || total <= 0)
        return;

    if (deployProgressBar->maximum() != total)
        deployProgressBar->setRange(0, total);
    deployProgressBar->setValue(done);
    deployProgressBar->show();
}

void DeploymentPage::initializePage() {
    sshLogOutput->clear();
    if (deployProgressBar) {
        deployProgressBar->setRange(0, 100);
        deployProgressBar->setValue(0);
        deployProgressBar->hide();
    }
    deployComplete = false;
    waitingForPersistentConnect = false;
    persistentDeployStarted = false;
    pendingScript.clear();
    emit completeChanged();

    QString script = previewOutput ? previewOutput->toPlainText() : QString();
    QString ip = field("ip").toString().trimmed();
    QString user = field("user").toString().trimmed();
    QString pass = field("pass").toString();

    // The Cisco wizard drops its connection page when a session is already open,
    // and with it the ip/user fields that page registers. Fall back to the live
    // session's own target so the reuse check below still has an IP to match on.
    if (ip.isEmpty() && deployOptions.useCiscoShellLogin && wizardOwner &&
        wizardOwner->hasControllerSessionInMode(true)) {
        ip = wizardOwner->activeCiscoSessionIp();
        if (user.isEmpty())
            user = wizardOwner->activeCiscoSessionUser();
    }

    if (logConnection)
        disconnect(logConnection);
    if (progressConnection)
        disconnect(progressConnection);
    if (connectFinishedConnection)
        disconnect(connectFinishedConnection);
    if (deployFinishedConnection)
        disconnect(deployFinishedConnection);

    auto finishWithError = [this](const QString &message) {
        sshLogOutput->appendPlainText(">>> ERROR: " + message);
        deployComplete = true;
        emit completeChanged();
    };

    if (ip.isEmpty()) {
        finishWithError("No controller IP was supplied for this deployment.");
        return;
    }

    auto startWorkerDeploy = [this, ip, user, pass, script]() {
        SshWorker *worker = new SshWorker(ip, user, pass, script, deployOptions, this);
        connect(worker, &SshWorker::updateLog, this, [this](const QString &msg) {
            sshLogOutput->appendPlainText(msg);
        });
        connect(worker, &SshWorker::progressChanged, this, [this](int done, int total) {
            updateDeployProgress(done, total);
        });
        connect(worker, &SshWorker::deployFinished, this, [this, worker]() {
            deployComplete = true;
            emit completeChanged();
            worker->deleteLater();
        });
        worker->start();
    };

    auto runAsyncTrustPreflight = [this, ip, user, pass, script, finishWithError,
                                   startWorkerDeploy](std::function<void()> onTrusted) {
        if (hasFreshTrustedControllerPreflight(ip, user, deployOptions)) {
            sshLogOutput->appendPlainText(">>> Reusing recent controller preflight result.");
            onTrusted();
            return;
        }

        sshLogOutput->appendPlainText(">>> Verifying controller reachability and host trust...");

        auto trustResult = std::make_shared<HostTrustProbeResult>();
        QThread *trustThread = QThread::create([trustResult, ip, user, options = deployOptions]() {
            *trustResult = inspectTrustedHost(ip, user, options);
        });
        connect(trustThread, &QThread::finished, trustThread, &QObject::deleteLater);
        connect(trustThread, &QThread::finished, this,
                [this, trustResult, ip, user, finishWithError, onTrusted, options = deployOptions]() {
                    if (!trustResult->errorMessage.isEmpty()) {
                        clearTrustedControllerPreflightCache();
                        finishWithError(trustResult->errorMessage);
                        return;
                    }

                    if (trustResult->needsApproval) {
                        if (!confirmHostKey(this, ip, *trustResult, options.useCiscoShellLogin)) {
                            clearTrustedControllerPreflightCache();
                            finishWithError("Host trust was cancelled.");
                            return;
                        }

                        QString trustError;
                        if (!saveTrustedHost(ip, user, options, trustResult->fingerprint, &trustError)) {
                            clearTrustedControllerPreflightCache();
                            finishWithError(trustError);
                            return;
                        }
                    }

                    rememberTrustedControllerPreflight(ip, user, options);
                    onTrusted();
                });
        trustThread->start();
    };

    if (wizardOwner && wizardOwner->controllerSessionManager()) {
        ControllerSessionManager *manager = wizardOwner->controllerSessionManager();
        pendingScript = script;

        logConnection =
            connect(manager, &ControllerSessionManager::logMessage, this, [this](const QString &msg) {
                sshLogOutput->appendPlainText(msg);
            });

        progressConnection =
            connect(manager, &ControllerSessionManager::progressChanged, this, [this](int done, int total) {
                updateDeployProgress(done, total);
            });

        connectFinishedConnection =
            connect(manager, &ControllerSessionManager::connectFinished, this,
                    [this, manager](bool success, const QString &message) {
                        if (!waitingForPersistentConnect)
                            return;

                        waitingForPersistentConnect = false;
                        if (!success) {
                            sshLogOutput->appendPlainText(">>> ERROR: " + message);
                            deployComplete = true;
                            emit completeChanged();
                            return;
                        }

                        if (!persistentDeployStarted) {
                            persistentDeployStarted = true;
                            QMetaObject::invokeMethod(manager, "deployPersistent", Qt::QueuedConnection,
                                                      Q_ARG(QString, pendingScript));
                        }
                    });

        deployFinishedConnection = connect(manager, &ControllerSessionManager::deployFinished, this,
                                           [this](bool success, const QString &message) {
                                               if (!success)
                                                   sshLogOutput->appendPlainText(">>> ERROR: " + message);
                                               deployComplete = true;
                                               emit completeChanged();
                                           });

        // Same rule as the main window: the open session is only reused when it
        // is already logged in to the controller this page is targeting,
        // otherwise the wizard's chosen IP would be quietly ignored.
        if (wizardOwner->hasActiveControllerSession(deployOptions.useCiscoShellLogin, ip, user)) {
            sshLogOutput->appendPlainText(
                QString(
                    deployOptions.useCiscoShellLogin
                        ? ">>> Using the active Cisco session from CONNECT to %1. No new login will be attempted."
                        : ">>> Using the active Aruba session to %1. No new login will be attempted.")
                    .arg(ip));
            persistentDeployStarted = true;
            QMetaObject::invokeMethod(manager, "deployPersistent", Qt::QueuedConnection,
                                      Q_ARG(QString, pendingScript));
            return;
        }

        if (wizardOwner->hasControllerSessionInMode(deployOptions.useCiscoShellLogin)) {
            const QString activeIp = wizardOwner->activeCiscoSessionIp();
            sshLogOutput->appendPlainText(
                QString(
                    ">>> The open %1 session is logged in to %2. Closing it and logging in to %3 for this deploy.")
                    .arg(deployOptions.useCiscoShellLogin ? "Cisco" : "Aruba",
                         activeIp.isEmpty() ? QString("another controller") : activeIp, ip));
        }

        runAsyncTrustPreflight([this, manager, ip, user, pass]() {
            waitingForPersistentConnect = true;
            QMetaObject::invokeMethod(manager, "connectPersistent", Qt::QueuedConnection,
                                      Q_ARG(QString, ip), Q_ARG(QString, user), Q_ARG(QString, pass),
                                      Q_ARG(bool, deployOptions.useCiscoShellLogin),
                                      Q_ARG(bool, deployOptions.keyboardInteractive));
        });
        return;
    }

    runAsyncTrustPreflight(startWorkerDeploy);
}

bool DeploymentPage::isComplete() const {
    return deployComplete;
}
bool DeploymentPage::validatePage() {
    return true;
}
