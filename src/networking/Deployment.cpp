#include "controllers/aruba/Profiles.h"
#include "controllers/aruba/TowersPreflight.h"
#include "networking/ControllerSession.h"
#include "networking/Deployment.h"
#include "networking/HostKeyVerifier.h"
#include "networking/Protocol.h"
#include "networking/ShellProtocol.h"
#include "networking/SshClient.h"
#include "networking/Timeouts.h"
#include <QElapsedTimer>

void ControllerSessionManager::deployPersistent(QString script) {
    deployPersistentInternal(script);
}

// Compare the actual session with the reviewed script again on the SSH thread.
bool sessionMatchesScript(const QString &script, const QString &ip, bool cisco) {
    for (const auto &raw : script.split('\n')) {
        const QString line = raw.trimmed();
        if (line.startsWith("! TARGET CONTROLLER:", Qt::CaseInsensitive) &&
            (cisco ||
             normalizedControllerIdentity(line.section(':', 1)) != normalizedControllerIdentity(ip)))
            return false;
        if (line.startsWith("! CISCO WYNN WLAN TEMPLATE") && !cisco)
            return false;
    }
    return true;
}

void ControllerSessionManager::deployPersistentInternal(QString script) {
#ifdef ACS_QA_BUILD
    emit deployFinished(false, "Controller writes are disabled in QA.");
    return;
#endif
    if (!connected || !session || !channel || !ssh_channel_is_open(channel) ||
        ssh_channel_is_eof(channel)) {
        const bool cisco = currentCiscoMode;
        closeSession();
        emit connectionStateChanged(false, cisco, QString(), QString());
        emit deployFinished(
            false,
            cisco
                ? "No active Cisco session is available. Click Connect first."
                : "The Aruba session closed before deployment. Review the script and click Deploy to sign in again.");
        return;
    }

    if (!sessionMatchesScript(script, currentIp, currentCiscoMode)) {
        emit deployFinished(false, "The connected controller changed. Regenerate and review the script.");
        return;
    }
    const bool towers = !currentCiscoMode && script.split('\n').contains("! TARGET SITE: Wynn Towers");
    const QString towersNode =
        towers ? script.section("\n! CONFIG NODE: ", 1, 1).section('\n', 0, 0).trimmed() : QString();
    if (towers && (towersNode != towersConfigNode || !script.contains("\ncd " + towersConfigNode + "\n"))) {
        emit deployFinished(false, "The Towers configuration node could not be verified.");
        return;
    }
    const QString controllerLabel = currentCiscoMode ? "Cisco" : "Aruba";
    emit logMessage(">>> Reusing active " + controllerLabel + " session for deployment...");

    char readBuf[4096];
    auto emitChunk = [this](const QString &chunk) {
        emit logMessage(chunk);
    };
    QString cleanScript = script;
    cleanScript.replace("\r\n", "\n");
    const QStringList lines = cleanScript.split('\n', Qt::SkipEmptyParts);
    QString shellOutput;
    QString previousLine;
    const bool isCiscoDeploy = currentCiscoMode;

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

    waitForShellQuiet(channel, readBuf, sizeof(readBuf), 250, 1500, &shellOutput, emitChunk);
    for (int i = 0; i < lines.size(); ++i) {
        const QString &line = lines.at(i);
        const QString nextLine = (i + 1 < lines.size()) ? lines.at(i + 1) : QString();
        if (line.trimmed().startsWith("!") && line.trimmed() != "!")
            continue;
        if (towers && line == "configure terminal") {
            emit logMessage(">>> Checking existing Towers profiles and groups before configuration...");
            const auto readNames = [&](const QString &command, QString &reply) {
                const QByteArray bytes = (command + "\n").toUtf8();
                return ssh_channel_write(channel, bytes.constData(), uint32_t(bytes.size())) ==
                           bytes.size() &&
                       waitForCommandCompletion(channel, readBuf, sizeof(readBuf), kCommandQuietWindowMs,
                                                30000, CommandCompletionSignal::RequiredPrompt, &reply);
            };
            const QString problem = verifyTowersBeforeConfig(script, towersNode, readNames);
            if (!problem.isEmpty()) {
                closeSession();
                emit connectionStateChanged(false, false, QString(), QString());
                emit deployFinished(false, problem);
                return;
            }
        }
        const bool sensitive = line.contains("wpa-passphrase", Qt::CaseInsensitive) ||
                               line.contains("set-key", Qt::CaseInsensitive);
        const auto onReply = [&](const QString &chunk) {
            if (!sensitive)
                emitChunk(chunk);
        };

        const QByteArray payload = (line + "\n").toUtf8();
        // Delivery after a short or failed write is ambiguous. Never replay a partial deployment.
        if (ssh_channel_write(channel, payload.constData(), static_cast<uint32_t>(payload.size())) !=
            payload.size()) {

            closeSession();
            emit connectionStateChanged(false, currentCiscoMode, QString(), QString());
            emit deployFinished(false, controllerLabel + " session write failed. Please reconnect.");
            return;
        }

        const int maxWaitMs = towers ? qMax(10000, commandMaxWaitMs(line, previousLine))
                                     : commandMaxWaitMs(line, previousLine);
        const CommandCompletionSignal signal =
            towers ? CommandCompletionSignal::RequiredPrompt
                   : completionSignalForCommand(line, previousLine, nextLine);
        QString commandOutput;
        if (!waitForCommandCompletion(channel, readBuf, sizeof(readBuf), kCommandQuietWindowMs, maxWaitMs,
                                      signal, &commandOutput, &shellOutput, onReply)) {
            ++commandsSent;
            failures.append(qMakePair(QString("Command %1").arg(commandsSent),
                                      QString("Timed out. Verify partial changes.")));
            emit logMessage(">>> Timeout. Stopped without sending any remaining commands.");
            break;
        }

        if (towers && !towersPromptMatches(commandOutput, towersNode)) {
            failures.append(qMakePair(QString("Command %1").arg(commandsSent + 1),
                                      QString("Unexpected Towers node prompt.")));
            ++commandsSent;
            emit logMessage(">>> Unexpected controller prompt. Stopped. Check for partial changes.");
            break;
        }
        if (!isScriptComment(line)) {
            ++commandsSent;
            const QString errorLine = findCommandErrorLine(line, commandOutput, isCiscoDeploy);
            if (!errorLine.isEmpty()) {
                failures.append(qMakePair(sensitive ? QString("WLAN key") : line,
                                          sensitive ? QString("Controller rejected the key.") : errorLine));
                emit logMessage(">>> Controller rejected a command. Stopped before the next change.");
                break;
            }

            if (commandTotal > 0 && commandsSent % progressStep == 0 && commandsSent < commandTotal) {
                emit logMessage(
                    QString(">>> Progress: %1/%2 commands...").arg(commandsSent).arg(commandTotal));
            }
            emit progressChanged(commandsSent, commandTotal);
        }

        previousLine = line;
    }

    if (failures.isEmpty())
        waitForShellQuiet(channel, readBuf, sizeof(readBuf), 1200, 10000, &shellOutput, emitChunk);

    for (const QString &summaryLine : deploymentSummaryLines(commandsSent, failures, deployTimer.elapsed()))
        emit logMessage(summaryLine);

    const bool allCommandsAccepted = failures.isEmpty();
    if (!allCommandsAccepted) {
        closeSession();
        emit connectionStateChanged(false, isCiscoDeploy, QString(), QString());
        emit deployFinished(false, "Deployment stopped. Review partial changes before retrying.");
        return;
    }
    const QString failureSuffix =
        allCommandsAccepted ? QString()
                            : QString(" %1 of %2 commands reported errors - review the deployment log.")
                                  .arg(failures.size())
                                  .arg(commandsSent);

    if (!ssh_channel_is_open(channel) || ssh_channel_is_eof(channel)) {
        const QString reconnectIp = currentIp;
        const QString reconnectUser = currentUser;
        const QString reconnectPassword = currentPassword;
        const bool reconnectCiscoMode = currentCiscoMode;

        const bool reconnectInteractive = currentKeyboardInteractive;
        emit logMessage(">>> " + controllerLabel +
                        " shell closed after deployment. Reconnecting persistent session...");
        closeSession();
        emit connectionStateChanged(false, reconnectCiscoMode, QString(), QString());
        QString probeError;
        if (!probeControllerEndpoint(reconnectIp, 22, kControllerTcpProbeTimeoutMs, &probeError)) {
            emit logMessage(">>> ERROR: " + probeError);
            emit deployFinished(
                false,
                controllerLabel +
                    " deployment completed, but the controller could not be reached to restore the session.");
            return;
        }
        connectPersistent(reconnectIp, reconnectUser, reconnectPassword, reconnectCiscoMode,
                          reconnectInteractive);

        if (connected && currentIp == reconnectIp && currentUser == reconnectUser &&
            currentCiscoMode == reconnectCiscoMode) {
            emit logMessage(">>> " + controllerLabel + " session restored after deployment.");
            emit deployFinished(
                allCommandsAccepted,
                allCommandsAccepted
                    ? controllerLabel + " deployment complete. Session reconnected and ready."
                    : controllerLabel + " deployment FAILED." + failureSuffix + " Session reconnected.");
            return;
        }

        emit deployFinished(
            false,
            controllerLabel +
                " SSH reconnect failed after commands were sent. Verify the WLAN before trying again.");
        return;
    }

    emit logMessage(">>> " + controllerLabel + " deployment finished on active session.");
    emit deployFinished(allCommandsAccepted,
                        allCommandsAccepted ? controllerLabel + " deployment complete on active session."
                                            : controllerLabel + " deployment FAILED." + failureSuffix);
}
