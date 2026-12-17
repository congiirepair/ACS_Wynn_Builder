#include "controllers/Sites.h"
#include "controllers/aruba/ArubaConfig.h"
#include "networking/ControllerSession.h"
#include "networking/ShellProtocol.h"
#include "networking/SshClient.h"
#include "statistics/ControllerReader.h"
#include "statistics/ControllerStatistics.h"
#include <QRegularExpression>
#include <QChar>
#include <QThread>
#include <QScopeGuard>
#include <QElapsedTimer>
#include <algorithm>
#include <functional>

QList<Statistics::Target> statisticsTargets(const ApGroupData &data) {
    QList<Statistics::Target> targets;
    for (int site : {WynnEncore, Stations, WynnTowers}) {
        const auto deployment = data.target(site);
        targets.append({siteDisplayName(site) + "  ·  Aruba", deployment.ip, false,
                        nodeCommandForSite(site, deployment.path), site == Stations});
    }
    targets.append({"Wynn  ·  Cisco", data.ciscoControllerIp, true, {}});
    return targets;
}

Statistics::Snapshot collectStatistics(const Statistics::Target &target,
                                       const std::function<bool(const QString &, QString *)> &response) {
    Statistics::Snapshot result;
    const auto commands = Statistics::commands(target);
    if (commands.isEmpty()) {
        result.error = "Invalid statistics node. Check the deployment path for " + target.name + ".";
        return result;
    }
    QStringList replies;
    for (const auto &command : commands) {
        QString text;
        const bool ok = response(command, &text);
        // A refused summary with a complete prompt need not hide the other
        // summary. A dropped SSH session or incomplete response still stops us.
        if (!ok && (target.cisco || replies.size() < 2 || text.isEmpty())) {
            result.error =
                "No complete response to " + command + ". Check the connection and command access.";
            return result;
        }
        // Only paging setup precedes node selection. Check the selection
        // and both data replies before accepting any counts.
        if (!target.cisco && !replies.isEmpty() && !towersPromptMatches(text, target.nodePath())) {
            result.error =
                "Couldn’t verify " + target.nodePath() + " after " + command + ". Statistics stopped.";
            return result;
        }
        replies.append(ok ? text : QString());
    }
    result = Statistics::parse(target.cisco, replies);
    if (target.cisco || result.hasAPs())
        return result;

    // Ask for counts only, on the same verified node. Do not fetch AP
    // identities or infer a total by adding the APs on overlapping SSIDs.
    const QStringList counts = {"show ap database status up | include Total",
                                "show ap database status down | include Total",
                                "show ap database | include Total"};
    QList<int> totals;
    for (const auto &command : counts) {
        QString text;
        const bool ok = response(command, &text);
        if (text.isEmpty())
            break;
        if (!towersPromptMatches(text, target.nodePath())) {
            result = {};
            result.error =
                "Couldn’t verify " + target.nodePath() + " during the AP count. Statistics stopped.";
            return result;
        }
        if (!ok)
            break;
        const int n = Statistics::databaseTotal(text);
        if (n < 0)
            break;
        totals.append(n);
    }
    if (totals.size() == 3 && totals[0] + totals[1] == totals[2]) {
        result.online = totals[0];
        result.offline = totals[1];
        result.error.clear();
    } else if (!result.hasNetworks()) {
        result.error = "No verified AP or SSID totals at " + target.nodePath() +
                       ". Check access to show ap database and show ap essid on this node.";
    }
    return result;
}

Statistics::Snapshot ControllerSessionManager::readStatistics(const Statistics::Target &target,
                                                              const QString &user, const QString &pass,
                                                              Statistics::SignIn signIn, QThread *request,
                                                              ControllerSessionManager *deployment) {
    Statistics::Snapshot result;
#if defined(ACS_QA_BUILD) || defined(ACS_FORM_CHECKS)
    Q_UNUSED(target)
    Q_UNUSED(user)
    Q_UNUSED(pass)
    Q_UNUSED(signIn)
    Q_UNUSED(request)
    Q_UNUSED(deployment)
    result.error = "Offline checks cannot connect to controllers.";
    return result;
#else
    // This object owns only Statistics connections. Run on the SSH owner's
    // thread even when borrowing the transport of an idle deployment.
    Q_ASSERT(thread() == QThread::currentThread() && this != deployment);
    const bool active = signIn == Statistics::SignIn::ActiveDeployment;
    const bool refresh = signIn == Statistics::SignIn::Refresh;
    ssh_channel extra = nullptr;
    bool retain = false;
    auto cleanup = qScopeGuard([&] {
        closeSshChannel(extra);
        if (!retain)
            closeSession();
    });
    if (active || refresh) {
        auto *owner = active ? deployment : this;
        if (!owner || owner->thread() != thread() || !target.stations || target.cisco ||
            !owner->connected || owner->currentCiscoMode || owner->currentIp != target.ip ||
            user.isEmpty() || owner->currentUser != user || !owner->session || !owner->channel ||
            !ssh_is_connected(owner->session) || !ssh_channel_is_open(owner->channel) ||
            ssh_channel_is_eof(owner->channel) ||
            !controllerLoginMismatch(owner->session, target.ip, user).isEmpty() ||
            ssh_session_is_known_server(owner->session) != SSH_KNOWN_HOSTS_OK) {
            result.error = "Couldn’t verify the Stations session. Sign in again. No password was sent.";
            return result;
        }
        if (active) {
            extra = ssh_channel_new(owner->session);
            if (!extra || ssh_channel_open_session(extra) != SSH_OK ||
                (ssh_channel_request_pty_size(extra, "xterm", 256, 48) != SSH_OK &&
                 ssh_channel_request_pty(extra) != SSH_OK) ||
                ssh_channel_request_shell(extra) != SSH_OK) {
                result.error = "Stations couldn’t open a separate statistics shell. Sign in separately.";
                return result;
            }
        }
    } else {
        closeSession();
        const auto connection = QObject::connect(this, &ControllerSessionManager::connectFinished,
                                                 [&](bool ok, const QString &message) {
                                                     if (!ok)
                                                         result.error = message;
                                                 });
        connectPersistent(target.ip, user, pass, target.cisco, false);
        QObject::disconnect(connection);
        currentPassword.fill(QChar::Null);
        currentPassword.clear();
        if (!connected)
            return result;
    }
    const auto statsChannel = active ? extra : channel;
    // Keep the wider AP and ESSID tables on one line when supported.
    if (!target.cisco && !active && !refresh)
        ssh_channel_change_pty_size(statsChannel, 256, 48);
    constexpr uint32_t readCapacity = 32 * 1024;
    QByteArray readBuffer(readCapacity, Qt::Uninitialized);
    auto response = [&](const QString &line, QString *out) {
        if (request->isInterruptionRequested())
            return false;
        if (!line.isEmpty() && writeShellLine(statsChannel, line) != line.toUtf8().size() + 1)
            return false;
        QByteArray bytes;
        QElapsedTimer timer;
        timer.start();
        qint64 received = 0;
        while (!request->isInterruptionRequested() && timer.elapsed() < 120000 &&
               timer.elapsed() - received < 45000) {
            const int n = ssh_channel_read_nonblocking(statsChannel, readBuffer.data(), readCapacity, 0);
            if (n > 0) {
                received = timer.elapsed();
                bytes.append(readBuffer.constData(), n);
                if (bytes.size() > 16 * 1024 * 1024 || bytes.right(160).contains("--More--"))
                    return false;
                continue;
            }
            if (n == SSH_ERROR || ssh_channel_is_eof(statsChannel))
                return false;
            if (!bytes.isEmpty() && timer.elapsed() - received >= 150) {
                const auto tail = "response\n" + QString::fromUtf8(bytes.right(512));
                if (tailLooksLikeControllerPrompt(tail) ||
                    (!target.cisco && !parseTowersPrompt(tail).node.isEmpty())) {
                    if (!out)
                        return true;
                    static const QRegularExpression ansi(R"(\x1b\[[0-9;?]*[A-Za-z])");
                    *out = QString::fromUtf8(bytes).remove(ansi).remove('\r');
                    static const QRegularExpression refused(
                        R"(^[ \t]*(?:%|invalid (?:input|command)|error\b|permission denied|access denied|authorization failed|unknown command))",
                        QRegularExpression::CaseInsensitiveOption | QRegularExpression::MultilineOption);
                    return !refused.match(*out).hasMatch() && !out->contains("--More--");
                }
            }
            QThread::msleep(25);
        }
        return false;
    };
    // Cisco shell sign-in already consumed its prompt.
    if (!target.cisco && !refresh && !response({}, nullptr)) {
        result.error = "The Aruba controller did not return a ready prompt.";
        return result;
    }
    result = collectStatistics(target, response);
    retain = target.stations && !active && result.usable();
    return result;
#endif
}
