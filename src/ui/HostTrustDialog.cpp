#include "networking/HostKeyVerifier.h"
#include "networking/HostTrust.h"
#include "ui/HostTrustDialog.h"
#include <QWidget>
#include <QPushButton>
#include <QMessageBox>

bool confirmHostKey(QWidget *parent, const QString &ip, const HostTrustProbeResult &trustResult,
                    bool cisco) {
    QMessageBox trustPrompt(parent);
    trustPrompt.setIcon(QMessageBox::Warning);
    trustPrompt.setWindowTitle("Trust Controller Host Key");
    trustPrompt.setText(QString("Trust this %1 controller?").arg(cisco ? "Cisco" : "Aruba"));
    trustPrompt.setInformativeText(QString("Controller: %1\nStatus: %2\nSHA-256 fingerprint: %3")
                                       .arg(ip, trustResult.stateLabel, trustResult.fingerprint));
    QPushButton *trustButton = trustPrompt.addButton("Trust", QMessageBox::AcceptRole);
    trustPrompt.addButton(QMessageBox::Cancel);
    trustPrompt.exec();

    return trustPrompt.clickedButton() == trustButton;
}

bool ensureTrustedHost(QWidget *parent, const QString &ip, const QString &user,
                       const DeploymentOptions &deployOptions, QString *errorMessage) {
    if (errorMessage)
        errorMessage->clear();

    if (hasFreshTrustedControllerPreflight(ip, user, deployOptions))
        return true;

    const HostTrustProbeResult trustResult = inspectTrustedHost(ip, user, deployOptions);
    if (trustResult.trusted) {
        rememberTrustedControllerPreflight(ip, user, deployOptions);
        return true;
    }

    if (!trustResult.needsApproval) {
        clearTrustedControllerPreflightCache();
        if (errorMessage)
            *errorMessage = trustResult.errorMessage;
        return false;
    }

    if (!confirmHostKey(parent, ip, trustResult, deployOptions.useCiscoShellLogin)) {
        clearTrustedControllerPreflightCache();
        if (errorMessage)
            *errorMessage = "Host trust was cancelled.";
        return false;
    }

    const bool saved = saveTrustedHost(ip, user, deployOptions, trustResult.fingerprint, errorMessage);
    if (saved)
        rememberTrustedControllerPreflight(ip, user, deployOptions);
    else
        clearTrustedControllerPreflightCache();
    return saved;
}
