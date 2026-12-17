#include "controllers/SiteConfig.h"
#include "controllers/cisco/WlanSummary.h"
#include "networking/ControllerSession.h"
#include "networking/HostKeyVerifier.h"
#include "networking/SshClient.h"
#include "networking/Timeouts.h"
#include <QThread>
#include <QElapsedTimer>

ControllerSessionManager::ControllerSessionManager(QObject *parent) : QObject(parent) {}

ControllerSessionManager::~ControllerSessionManager() {
    closeSession();
}

void ControllerSessionManager::closeSession() {
    closeSshChannel(channel);
    closeSshSession(session);
    connected = false;
    currentIp.clear();
    currentUser.clear();
    currentPassword.fill('0');
    currentPassword.clear();
    currentCiscoMode = false;
    currentKeyboardInteractive = false;
}

void ControllerSessionManager::disconnectPersistent() {
    const bool previousCiscoMode = currentCiscoMode;
    // Aruba keeps the reviewed script in the output pane between logins.
    if (connected && previousCiscoMode)
        emit logMessage(">>> Controller session disconnected.");
    closeSession();
    emit connectionStateChanged(false, previousCiscoMode, QString(), QString());
}

void ControllerSessionManager::connectPersistent(QString ip, QString user, QString pass, bool isCiscoMode,
                                                 bool keyboardInteractive) {
    if (connected && currentIp == ip && currentUser == user && currentCiscoMode == isCiscoMode) {
        emit connectFinished(true, (isCiscoMode ? "Cisco" : "Aruba") +
                                       QString(" controller session is already connected."));
        emit connectionStateChanged(true, currentCiscoMode, currentIp, currentUser);
        return;
    }

    closeSession();

    const QString controllerLabel = isCiscoMode ? "Cisco" : "Aruba";
    if (user.trimmed().isEmpty() || pass.isEmpty()) {
        emit connectFinished(false, "Enter the controller username and password.");
        emit connectionStateChanged(false, isCiscoMode, QString(), QString());
        return;
    }
    emit logMessage(">>> Connecting persistent " + controllerLabel + " session to " + ip + "...");

    QString probeError;
    if (!probeControllerEndpoint(ip, 22, kControllerTcpProbeTimeoutMs, &probeError)) {
        emit connectFinished(false, probeError);
        emit connectionStateChanged(false, isCiscoMode, QString(), QString());
        return;
    }

    session = ssh_new();
    if (!session) {
        emit connectFinished(false, "Failed to create " + controllerLabel + " SSH session.");
        emit connectionStateChanged(false, isCiscoMode, QString(), QString());
        return;
    }

    const long sshTimeoutSeconds =
        isCiscoMode ? kCiscoSessionConnectTimeoutSeconds : kArubaSessionConnectTimeoutSeconds;
    applySshOptions(session, ip, user, isCiscoMode, sshTimeoutSeconds);

    if (ssh_connect(session) != SSH_OK) {
        const QString error = controllerLabel + " SSH transport failed before authentication: " +
                              QString(ssh_get_error(session));
        closeSession();
        emit connectFinished(false, error);
        emit connectionStateChanged(false, isCiscoMode, QString(), QString());
        return;
    }

    if (ssh_session_is_known_server(session) != SSH_KNOWN_HOSTS_OK) {
        closeSession();
        emit connectFinished(false, "Host identity changed. Verify the controller before reconnecting.");
        emit connectionStateChanged(false, isCiscoMode, QString(), QString());
        return;
    }
    auto authError = controllerLoginMismatch(session, ip, user);
    if (authError.isEmpty())
        authError = authenticateController(session, pass, !isCiscoMode && keyboardInteractive);
    if (!authError.isEmpty()) {
        const QString error = controllerLabel + " " + authError;
        closeSession();
        emit connectFinished(false, error);
        emit connectionStateChanged(false, isCiscoMode, QString(), QString());
        return;
    }

    channel = ssh_channel_new(session);
    if (!channel || ssh_channel_open_session(channel) != SSH_OK) {
        const QString error = controllerLabel + " session failed to open a shell channel.";
        closeSession();
        emit connectFinished(false, error);
        emit connectionStateChanged(false, isCiscoMode, QString(), QString());
        return;
    }

    // With 80 columns even a short Towers profile can wrap the command echo
    // and prompt. Fall back to the normal PTY if a wide request is refused.
    const bool towers = !isCiscoMode && ip == bundledTowersConfig()["controller_ip"].toString();
    if (!towers || ssh_channel_request_pty_size(channel, "xterm", 256, 48) != SSH_OK)
        ssh_channel_request_pty(channel);
    if (ssh_channel_request_shell(channel) != SSH_OK) {
        const QString error = controllerLabel + " session failed to request shell access.";
        closeSession();
        emit connectFinished(false, error);
        emit connectionStateChanged(false, isCiscoMode, QString(), QString());
        return;
    }

    char readBuf[4096];
    auto emitChunk = [this](const QString &chunk) {
        emit logMessage(chunk);
    };

    if (isCiscoMode) {
        QString loginError;
        if (!completeCiscoShellLogin(channel, user, pass, readBuf, sizeof(readBuf), &loginError, emitChunk,
                                     [this](const QString &message) {
                                         emit logMessage(message);
                                     })) {
            if (!loginError.isEmpty())
                emit connectFinished(false, controllerLabel + " session " + loginError.toLower());
            closeSession();
            emit connectionStateChanged(false, isCiscoMode, QString(), QString());
            return;
        }
    }

    connected = true;
    currentCiscoMode = isCiscoMode;
    currentKeyboardInteractive = !isCiscoMode && keyboardInteractive;
    currentIp = ip;
    currentUser = user;
    currentPassword = pass;
    emit logMessage(">>> SUCCESS: " + controllerLabel +
                    " controller session is connected and ready to reuse.");
    emit connectionStateChanged(true, isCiscoMode, currentIp, currentUser);
    emit connectFinished(true, controllerLabel + " controller session is connected.");
}

void ControllerSessionManager::checkWlanIdsPersistent() {
    checkWlanIdsPersistentInternal(true);
}

void ControllerSessionManager::checkWlanIdsPersistentInternal(bool allowReconnect) {
    auto reconnectAndRetry = [&]() -> bool {
        if (!allowReconnect || !currentCiscoMode || currentIp.trimmed().isEmpty() ||
            currentUser.trimmed().isEmpty() || currentPassword.isEmpty())
            return false;

        const QString reconnectIp = currentIp;
        const QString reconnectUser = currentUser;
        const QString reconnectPassword = currentPassword;
        const bool reconnectCiscoMode = currentCiscoMode;

        emit logMessage(
            ">>> Cisco session dropped during WLAN ID check. Attempting automatic reconnect...");
        QString probeError;
        if (!probeControllerEndpoint(reconnectIp, 22, kControllerTcpProbeTimeoutMs, &probeError)) {
            closeSession();
            emit connectionStateChanged(false, reconnectCiscoMode, QString(), QString());
            emit logMessage(">>> ERROR: " + probeError);
            return false;
        }
        closeSession();
        emit connectionStateChanged(false, reconnectCiscoMode, QString(), QString());
        connectPersistent(reconnectIp, reconnectUser, reconnectPassword, reconnectCiscoMode);
        if (!connected || !currentCiscoMode)
            return false;

        emit logMessage(">>> Cisco session restored. Retrying WLAN ID check...");
        checkWlanIdsPersistentInternal(false);
        return true;
    };

    if (!connected || !session || !channel || !ssh_channel_is_open(channel) ||
        ssh_channel_is_eof(channel)) {
        if (reconnectAndRetry())
            return;

        emit wlanIdCheckFinished(false, "No active Cisco session is available. Connect first.", QString());
        return;
    }

    if (!currentCiscoMode) {
        emit wlanIdCheckFinished(
            false, "WLAN ID checks are only available for the Cisco controller session.", QString());
        return;
    }

    char readBuf[4096];
    auto sendPagerContinue = [&]() {
        const char space = ' ';
        return ssh_channel_write(channel, &space, 1);
    };
    auto emitChunk = [this](const QString &chunk) {
        emit logMessage(chunk);
    };

    emit logMessage(">>> Disabling Cisco paging for WLAN ID check...");
    QString shellOutput;
    waitForShellQuiet(channel, readBuf, sizeof(readBuf), 250, 1500, &shellOutput, emitChunk);
    if (writeShellLine(channel, "config paging disable") != SSH_ERROR)
        waitForShellQuiet(channel, readBuf, sizeof(readBuf), 250, 1500, &shellOutput, emitChunk);

    emit logMessage(">>> Running 'show wlan summary' on active Cisco session...");
    if (writeShellLine(channel, "show wlan summary") == SSH_ERROR) {
        if (reconnectAndRetry())
            return;

        closeSession();
        emit connectionStateChanged(false, currentCiscoMode, QString(), QString());
        emit wlanIdCheckFinished(
            false, "Failed to send 'show wlan summary' to the Cisco controller. Please reconnect.",
            QString());
        return;
    }

    QString transcript;
    QElapsedTimer totalTimer;
    QElapsedTimer quietTimer;
    totalTimer.start();
    quietTimer.start();

    while (totalTimer.elapsed() < 12000) {
        bool receivedData = false;
        int n = 0;
        while ((n = ssh_channel_read_nonblocking(channel, readBuf, sizeof(readBuf) - 1, 0)) > 0) {
            readBuf[n] = '\0';
            QString chunk = QString::fromLocal8Bit(readBuf, n);

            while (chunk.contains("--More--", Qt::CaseInsensitive) ||
                   chunk.contains("(q)uit", Qt::CaseInsensitive)) {
                chunk = stripCiscoPagerTokens(chunk);
                if (sendPagerContinue() == SSH_ERROR) {
                    if (reconnectAndRetry())
                        return;

                    closeSession();
                    emit connectionStateChanged(false, currentCiscoMode, QString(), QString());
                    emit wlanIdCheckFinished(
                        false,
                        "Cisco paging prompt appeared, but the app could not continue reading. Please reconnect.",
                        QString());
                    return;
                }
                emit logMessage(">>> Cisco pager detected. Continuing output...");
            }

            transcript.append(chunk);
            emit logMessage(chunk);
            receivedData = true;
        }

        if (receivedData) {
            quietTimer.restart();
        } else if (quietTimer.elapsed() >= 1200 &&
                   !sanitizeCiscoWlanSummaryTranscript(transcript).isEmpty()) {
            break;
        }

        QThread::msleep(kCiscoReadPollMs);
    }

    if (sanitizeCiscoWlanSummaryTranscript(transcript).isEmpty()) {
        emit wlanIdCheckFinished(false, "No WLAN summary was returned from 'show wlan summary'.",
                                 QString());
        return;
    }

    emit wlanIdCheckFinished(true, "Cisco WLAN ID summary retrieved.", summarizeCiscoWlanIds(transcript));
}
