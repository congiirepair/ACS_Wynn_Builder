#include "controllers/cisco/WlanSummary.h"
#include "networking/HostKeyVerifier.h"
#include "networking/SshClient.h"
#include "networking/Timeouts.h"
#include <QRegularExpression>
#include <QSet>
#include <QThread>
#include <QElapsedTimer>
#include <algorithm>

static QList<int> extractCiscoUsedWlanIds(const QString &rawSummary) {
    QRegularExpression idRegex(R"((?m)^\s*(\d+)\s+\S)");
    QRegularExpressionMatchIterator matches = idRegex.globalMatch(rawSummary);
    QList<int> usedIds;
    QSet<int> seenIds;
    while (matches.hasNext()) {
        const QRegularExpressionMatch match = matches.next();
        bool ok = false;
        const int id = match.captured(1).toInt(&ok);
        if (ok && !seenIds.contains(id)) {
            seenIds.insert(id);
            usedIds << id;
        }
    }

    std::sort(usedIds.begin(), usedIds.end());
    return usedIds;
}

static int findLowestAvailableCiscoWlanId(const QList<int> &usedIds, int minimumExclusive = 60) {
    const QSet<int> usedIdSet(usedIds.begin(), usedIds.end());
    for (int candidate = minimumExclusive + 1; candidate <= 512; ++candidate) {
        if (!usedIdSet.contains(candidate))
            return candidate;
    }

    return -1;
}

int extractSuggestedCiscoWlanId(const QString &summarizedOutput) {
    QRegularExpression suggestedRegex(R"((?im)^Lowest available ID above 60:\s*(\d+)\s*$)");
    const QRegularExpressionMatch match = suggestedRegex.match(summarizedOutput);
    if (!match.hasMatch())
        return -1;

    bool ok = false;
    const int suggestedId = match.captured(1).toInt(&ok);
    return ok ? suggestedId : -1;
}

QString sanitizeCiscoWlanSummaryTranscript(const QString &rawSummary) {
    const QString normalized = rawSummary;
    const QStringList lines = normalized.split(QRegularExpression(R"(\r?\n)"));
    QStringList cleanedLines;

    const QList<QRegularExpression> skipPatterns = {
        QRegularExpression(R"(^\s*$)"),
        QRegularExpression(R"(^\s*config paging disable\s*$)", QRegularExpression::CaseInsensitiveOption),
        QRegularExpression(R"(^\s*show wlan summary\s*$)", QRegularExpression::CaseInsensitiveOption),
        QRegularExpression(R"(^\s*[-\w().:@/]+\s*[>#]\s*$)"),
        QRegularExpression(R"(^\s*[-\w().:@/]+\s*[>#]\s*(config paging disable|show wlan summary)\s*$)",
                           QRegularExpression::CaseInsensitiveOption),
        QRegularExpression(R"(^\s*--more--(?:\s+or\s+\(q\)uit)?\s*$)",
                           QRegularExpression::CaseInsensitiveOption),
        QRegularExpression(R"(^\s*\(q\)uit\s*$)", QRegularExpression::CaseInsensitiveOption)};

    for (const QString &line : lines) {
        const QString trimmed = line.trimmed();
        bool skip = false;
        for (const QRegularExpression &pattern : skipPatterns) {
            if (pattern.match(trimmed).hasMatch()) {
                skip = true;
                break;
            }
        }

        if (!skip)
            cleanedLines << line;
    }

    return cleanedLines.join("\n").trimmed();
}

QString summarizeCiscoWlanIds(const QString &rawSummary) {
    const QString cleanedSummary = sanitizeCiscoWlanSummaryTranscript(rawSummary);
    const QList<int> usedIds = extractCiscoUsedWlanIds(cleanedSummary);
    const QSet<int> usedIdSet(usedIds.begin(), usedIds.end());
    const int suggestedId = findLowestAvailableCiscoWlanId(usedIds, 60);

    QStringList nextAvailable;
    for (int candidate = 61; candidate <= 512 && nextAvailable.size() < 12; ++candidate) {
        if (!usedIdSet.contains(candidate))
            nextAvailable << QString::number(candidate);
    }

    QStringList usedIdStrings;
    for (int id : usedIds)
        usedIdStrings << QString::number(id);

    QStringList report;
    report << ">>> Cisco WLAN ID summary";
    report << "Used IDs: " +
                  (usedIdStrings.isEmpty() ? QString("<none detected>") : usedIdStrings.join(", "));
    report << "Lowest available ID above 60: " +
                  (suggestedId > 0 ? QString::number(suggestedId) : QString("<none detected>"));
    report << "Next available IDs: " +
                  (nextAvailable.isEmpty() ? QString("<none detected>") : nextAvailable.join(", "));
    report << "";
    report << "Raw controller output:";
    report << (cleanedSummary.isEmpty() ? QString("<no WLAN summary returned>") : cleanedSummary);
    return report.join("\n");
}

bool fetchCiscoWlanSummaryTrusted(const QString &ip, const QString &user, const QString &pass,
                                  QString *output, QString *errorMessage) {
    if (output)
        output->clear();
    if (errorMessage)
        errorMessage->clear();

    QString probeError;
    if (!probeControllerEndpoint(ip, 22, kControllerTcpProbeTimeoutMs, &probeError)) {
        if (errorMessage)
            *errorMessage = probeError;
        return false;
    }

    ssh_session session = ssh_new();
    if (!session) {
        if (errorMessage)
            *errorMessage = "Unable to create SSH session for Cisco WLAN ID lookup.";
        return false;
    }

    ssh_channel channel = nullptr;
    const long sshTimeoutSeconds = kCiscoSessionConnectTimeoutSeconds;
    applySshOptions(session, ip, user, true, sshTimeoutSeconds);

    const auto cleanup = [&]() {
        closeSshChannel(channel);
        closeSshSession(session);
    };

    if (ssh_connect(session) != SSH_OK) {
        if (errorMessage)
            *errorMessage = QString("Connection failed: %1").arg(ssh_get_error(session));
        cleanup();
        return false;
    }

    if (ssh_session_is_known_server(session) != SSH_KNOWN_HOSTS_OK) {
        if (errorMessage)
            *errorMessage = "Controller key mismatch. Authentication stopped.";
        cleanup();
        return false;
    }
    if (ssh_userauth_none(session, nullptr) == SSH_AUTH_ERROR) {
        if (errorMessage)
            *errorMessage = QString("Authentication probe failed: %1").arg(ssh_get_error(session));
        cleanup();
        return false;
    }

    channel = ssh_channel_new(session);
    if (!channel || ssh_channel_open_session(channel) != SSH_OK ||
        ssh_channel_request_pty(channel) != SSH_OK || ssh_channel_request_shell(channel) != SSH_OK) {
        if (errorMessage)
            *errorMessage = QString("Failed to open Cisco shell: %1").arg(ssh_get_error(session));
        cleanup();
        return false;
    }

    char readBuf[4096];
    if (!completeCiscoShellLogin(channel, user, pass, readBuf, sizeof(readBuf), errorMessage)) {
        cleanup();
        return false;
    }

    QString ignoredOutput;
    waitForShellQuiet(channel, readBuf, sizeof(readBuf), 250, 1500, &ignoredOutput);
    if (writeShellLine(channel, "config paging disable") == SSH_ERROR) {
        if (errorMessage)
            *errorMessage = "Failed to send 'config paging disable' to the Cisco controller.";
        cleanup();
        return false;
    }
    waitForShellQuiet(channel, readBuf, sizeof(readBuf), 250, 1500, &ignoredOutput);
    if (writeShellLine(channel, "show wlan summary") == SSH_ERROR) {
        if (errorMessage)
            *errorMessage = "Failed to send 'show wlan summary' to the Cisco controller.";
        cleanup();
        return false;
    }

    auto sendPagerContinue = [&]() {
        const char space = ' ';
        return ssh_channel_write(channel, &space, 1);
    };

    QString summaryOutput;
    QElapsedTimer totalTimer;
    QElapsedTimer quietTimer;
    totalTimer.start();
    quietTimer.start();

    while (totalTimer.elapsed() < 15000) {
        bool receivedData = false;
        int n = 0;
        while ((n = ssh_channel_read_nonblocking(channel, readBuf, sizeof(readBuf) - 1, 0)) > 0) {
            readBuf[n] = '\0';
            QString chunk = QString::fromLocal8Bit(readBuf, n);
            while (chunk.contains("--More--", Qt::CaseInsensitive) ||
                   chunk.contains("(q)uit", Qt::CaseInsensitive)) {
                chunk = stripCiscoPagerTokens(chunk);
                if (sendPagerContinue() == SSH_ERROR) {
                    if (errorMessage)
                        *errorMessage =
                            "Cisco paging prompt appeared, but the app could not continue reading.";
                    cleanup();
                    return false;
                }
            }
            summaryOutput.append(chunk);
            receivedData = true;
        }

        if (receivedData) {
            quietTimer.restart();
        } else if (quietTimer.elapsed() >= 1200 &&
                   !sanitizeCiscoWlanSummaryTranscript(summaryOutput).isEmpty()) {
            break;
        }
        QThread::msleep(kCiscoReadPollMs);
    }

    if (sanitizeCiscoWlanSummaryTranscript(summaryOutput).isEmpty()) {
        if (errorMessage)
            *errorMessage = "No WLAN summary was returned from 'show wlan summary'.";
        cleanup();
        return false;
    }

    if (output)
        *output = summarizeCiscoWlanIds(summaryOutput);
    cleanup();
    return true;
}
