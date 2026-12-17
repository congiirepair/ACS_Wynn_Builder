#include "networking/ControllerSession.h"
#include "networking/Protocol.h"
#include "networking/ShellProtocol.h"
#include "networking/SshClient.h"
#include "networking/Timeouts.h"
#include <QThread>
#include <QElapsedTimer>

SshWorker::SshWorker(QString ip, QString user, QString pass, QString script, DeploymentOptions options,
                     QObject *parent)
    : QThread(parent), targetIp(ip), username(user), password(pass), configScript(script),
      deployOptions(options) {}

void SshWorker::run() {
#ifdef ACS_QA_BUILD
    if (!deployOptions.testOnly) {
        emit updateLog(">>> Controller writes are disabled in QA.");
        emit deployFinished();
        return;
    }
#endif
    if (username.trimmed().isEmpty()) {
        emit updateLog(">>> ERROR: Enter the controller username.");
        emit deployFinished();
        return;
    }
    emit updateLog(">>> Initializing SSH Connection to " + targetIp + "...");

    ssh_session session = ssh_new();
    if (!session) {
        emit updateLog(">>> ERROR: Failed to create SSH session.");
        emit deployFinished();
        return;
    }

    const bool isCiscoDeploy = deployOptions.useCiscoShellLogin;
    const long sshTimeoutSeconds = isCiscoDeploy ? 60 : 10;
    applySshOptions(session, targetIp, username, isCiscoDeploy, sshTimeoutSeconds);

    if (isCiscoDeploy) {
        emit updateLog(">>> Cisco SSH compatibility mode enabled (port 22, legacy ciphers/kex allowed).");
        emit updateLog(">>> Cisco SSH connect timeout set to 60 seconds.");
    }

    emit updateLog(">>> Stage: opening SSH transport...");
    if (ssh_connect(session) != SSH_OK) {
        emit updateLog(">>> ERROR: SSH transport failed before authentication: " +
                       QString(ssh_get_error(session)));
        closeSshSession(session);
        emit deployFinished();
        return;
    }

    if (ssh_session_is_known_server(session) != SSH_KNOWN_HOSTS_OK) {
        closeSshSession(session);
        emit updateLog(">>> Host identity could not be verified. Authentication stopped.");
        emit deployFinished();
        return;
    }
    emit updateLog(">>> Stage: SSH transport established.");
    emit updateLog(">>> Stage: authenticating...");
    auto authError = controllerLoginMismatch(session, targetIp, username);
    if (authError.isEmpty())
        authError =
            authenticateController(session, password, !isCiscoDeploy && deployOptions.keyboardInteractive);
    if (!authError.isEmpty()) {
        emit updateLog(">>> ERROR: " + authError + " No deployment commands were sent.");
        password.fill('0');
        password.clear();
        closeSshSession(session);
        emit deployFinished();
        return;
    }

    emit updateLog(">>> Stage: authentication successful. Opening shell...");

    ssh_channel channel = ssh_channel_new(session);
    if (!channel || ssh_channel_open_session(channel) != SSH_OK) {
        emit updateLog(">>> ERROR: Failed to open channel.");
        closeSshChannel(channel);
        closeSshSession(session);
        emit deployFinished();
        return;
    }

    ssh_channel_request_pty(channel);
    if (ssh_channel_request_shell(channel) != SSH_OK) {
        emit updateLog(">>> ERROR: Failed to request shell.");
        closeSshChannel(channel);
        closeSshSession(session);
        emit deployFinished();
        return;
    }

    emit updateLog(">>> Stage: interactive shell ready.");

    char readBuf[4096];
    auto emitChunk = [this](const QString &chunk) {
        emit updateLog(chunk);
    };
    auto drainShellOutput = [&](int timeoutMs, QString *combinedOutput = nullptr) {
        waitForShellQuiet(channel, readBuf, sizeof(readBuf), timeoutMs, timeoutMs, combinedOutput,
                          emitChunk);
    };
    auto waitForShellPrompt = [&](const QStringList &prompts, int timeoutMs,
                                  QString *combinedOutput = nullptr,
                                  const QString &stageLabel = QString()) {
        QString error;
        const bool ok = waitForPrompt(channel, readBuf, sizeof(readBuf), prompts, timeoutMs, combinedOutput,
                                      &error, stageLabel, emitChunk);
        if (!ok && !stageLabel.isEmpty())
            emit updateLog(">>> ERROR: " + error);
        return ok;
    };
    auto drainUntilQuiet = [&](int quietWindowMs, int maxWaitMs) {
        return waitForShellQuiet(channel, readBuf, sizeof(readBuf), quietWindowMs, maxWaitMs, nullptr,
                                 emitChunk);
    };

    if (deployOptions.sendInitialEnter) {
        ssh_channel_write(channel, "\n", 1);
        drainShellOutput(400);
    }

    if (deployOptions.useCiscoShellLogin) {
        emit updateLog(">>> Cisco shell login: waiting for controller prompts...");
        QString loginError;
        if (!completeCiscoShellLogin(channel, username, password, readBuf, sizeof(readBuf), &loginError,
                                     emitChunk, [this](const QString &message) {
                                         emit updateLog(message);
                                     })) {
            if (!loginError.isEmpty())
                emit updateLog(">>> ERROR: " + loginError);
            closeSshChannel(channel);
            closeSshSession(session);
            emit deployFinished();
            return;
        }

        emit updateLog(">>> Cisco shell login: controller prompt confirmed.");
        drainShellOutput(1200);
    }

    password.fill('0');
    password.clear();

    if (deployOptions.testOnly) {
        emit updateLog(
            ">>> SUCCESS: SSH connectivity test completed. Controller accepted the session and shell access is ready.");
        ssh_channel_send_eof(channel);
        ssh_channel_close(channel);
        ssh_channel_free(channel);
        ssh_disconnect(session);
        ssh_free(session);
        emit deployFinished();
        return;
    }

    emit updateLog(">>> Pushing configuration to controller...\n");

    QString cleanScript = configScript;
    cleanScript.replace("\r\n", "\n");
    QStringList lines = cleanScript.split('\n', Qt::SkipEmptyParts);
    QString previousLine;

    // Comments are not commands: they are neither counted nor error-scanned.
    int commandTotal = 0;
    for (const QString &line : lines) {
        if (!isScriptComment(line))
            ++commandTotal;
    }

    const int progressStep = progressStepForCommandCount(commandTotal);
    int commandsSent = 0;
    QList<QPair<QString, QString>> failures;
    QElapsedTimer deployTimer;
    deployTimer.start();

    for (int i = 0; i < lines.size(); ++i) {
        const QString &line = lines.at(i);
        const QString nextLine = (i + 1 < lines.size()) ? lines.at(i + 1) : QString();
        if (line.trimmed().startsWith("!") && line.trimmed() != "!")
            continue;
        const bool sensitive = line.contains("wpa-passphrase", Qt::CaseInsensitive) ||
                               line.contains("set-key", Qt::CaseInsensitive);
        const auto onReply = [&](const QString &chunk) {
            if (!sensitive)
                emitChunk(chunk);
        };

        const QByteArray payload = (line + "\n").toUtf8();
        if (ssh_channel_write(channel, payload.constData(), static_cast<uint32_t>(payload.size())) !=
            payload.size()) {
            emit updateLog(
                ">>> ERROR: Command transmission was incomplete. Verify the controller before retrying.");
            closeSshChannel(channel);
            closeSshSession(session);
            emit deployFinished();
            return;
        }

        const int maxWaitMs = commandMaxWaitMs(line, previousLine);
        const CommandCompletionSignal signal = completionSignalForCommand(line, previousLine, nextLine);
        QString commandOutput;
        if (!waitForCommandCompletion(channel, readBuf, sizeof(readBuf), kCommandQuietWindowMs, maxWaitMs,
                                      signal, &commandOutput, nullptr, onReply)) {
            ++commandsSent;
            failures.append(qMakePair(QString("Command %1").arg(commandsSent),
                                      QString("Timed out. Verify partial changes.")));
            emit updateLog(">>> Timeout. Stopped without sending any remaining commands.");
            break;
        }

        if (!isScriptComment(line)) {
            ++commandsSent;
            const QString errorLine = findCommandErrorLine(line, commandOutput, isCiscoDeploy);
            if (!errorLine.isEmpty()) {
                failures.append(qMakePair(sensitive ? QString("WLAN key") : line,
                                          sensitive ? QString("Controller rejected the key.") : errorLine));
                emit updateLog(">>> Controller rejected a command. Stopped before the next change.");
                break;
            }

            if (commandTotal > 0 && commandsSent % progressStep == 0 && commandsSent < commandTotal) {
                emit updateLog(
                    QString(">>> Progress: %1/%2 commands...").arg(commandsSent).arg(commandTotal));
            }
            emit progressChanged(commandsSent, commandTotal);
        }

        previousLine = line;
    }

    // Final drain after the last command: only report completion once the
    // controller has been quiet for a moment or the safety timeout expires.
    if (!drainUntilQuiet(1200, 10000)) {
        emit updateLog(
            ">>> WARNING: Controller output did not go quiet before the final timeout. Review the last response carefully.");
    }

    for (const QString &summaryLine : deploymentSummaryLines(commandsSent, failures, deployTimer.elapsed()))
        emit updateLog(summaryLine);
    emit updateLog(">>> Disconnecting...");

    closeSshChannel(channel);
    closeSshSession(session);

    emit deployFinished();
}
