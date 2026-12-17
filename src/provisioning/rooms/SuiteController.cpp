#include "SuiteWorkflow.h"
#include "SuiteExecution.h"
#include "SuiteAudit.h"
#include <libssh/libssh.h>
#include <QRegularExpression>
#include <QElapsedTimer>
#include <QThread>

namespace Rooms {
// Room moves require the full suite, a live build and the configured Towers target.
bool Session::canDeploy() const {
#if defined(ACS_ROOM_PROVISIONING) && !defined(ACS_QA_BUILD)
    return host == "172.25.121.132" && node == "/md/WYNN-ENCORE";
#else
    return false;
#endif
}

bool InventoryFilter::consume(const QByteArray &part) {
    static const QRegularExpression definition(
        R"(^(?:ap-group|wlan (?:virtual-ap|ssid-profile|ht-ssid-profile)|aaa (?:profile|authentication dot1x))\s+)");
    static const QRegularExpression reference(
        R"(^(?:virtual-ap|essid|aaa-profile|ssid-profile|ht-ssid-profile|authentication-dot1x)\s+)");
    static const QRegularExpression binding(R"(^[A-Za-z0-9-]+-profile\s+)");
    static const QRegularExpression bare(R"(^[A-Za-z0-9_.:-]+\z)");
    static const QRegularExpression quoted(R"rx(^"[^"\x00-\x1f]+"\z)rx");
    static const QRegularExpression ansi(R"(\x1B\[[0-9;?]*[A-Za-z])");
    pending += QByteArray(part).replace('\r', '\n');
    qsizetype start = 0;
    for (;;) {
        const auto split = pending.indexOf('\n', start);
        if (split < 0)
            break;
        const auto raw = QString::fromUtf8(pending.mid(start, split - start)).remove('\r').remove(ansi);
        start = split + 1;
        const auto text = raw.trimmed();
        if (text.isEmpty())
            continue;
        if (text.startsWith('%') || text.contains("--More--", Qt::CaseInsensitive) ||
            text.contains(QChar::ReplacementCharacter))
            return false;
        const bool header = !raw.at(0).isSpace() || text == "!";
        if (header)
            inGroup = text.startsWith("ap-group ");
        auto match = (header ? definition : reference).match(text);
        if (!header && inGroup && !match.hasMatch())
            match = binding.match(text);
        if (!match.hasMatch()) {
            if (header)
                filtered += "!\n";
            else if (inGroup)
                filtered += "  [unsupported setting]\n";
            continue;
        }
        const auto kind = match.captured().trimmed();
        auto name = text.mid(match.capturedEnd());
        if (bare.match(name).hasMatch())
            name = "\"" + name + "\"";
        if (!quoted.match(name).hasMatch())
            return false;
        filtered += (header ? QString() : QString("  ")) + kind + " " + name + "\n";
    }
    pending.remove(0, start);
    return pending.size() < 65536;
}

ControllerReply::ControllerReply(const QString &command) {
    opening = command.isEmpty();
    config =
        command == "show configuration effective" || command.startsWith("show configuration committed ");
    database = command == "show ap database";
    if (opening)
        stage = "Opening prompt";
    else if (database)
        stage = "AP database";
    else if (command == "show switches" || command == "show configuration node-hierarchy")
        stage = "Verifying Towers devices";
    else if (command.startsWith("show configuration committed "))
        stage = "Checking local profile references";
    else if (config)
        stage = "Effective configuration";
    else if (command == "cd /mm")
        stage = "Selecting /mm";
    else if (command == "cd /md/WYNN-ENCORE")
        stage = "Selecting Wynn Towers";
    else if (command == "no paging")
        stage = "Disabling paging";
    else
        stage = "Deployment command";
}

QString ControllerReply::status(qint64 elapsed) const {
    return QString("%1 · %2 s · %3 bytes").arg(stage).arg(elapsed / 1000).arg(received);
}

bool ControllerReply::append(const QByteArray &part, qint64 elapsed) {
    if (part.isEmpty())
        return true;
    lastData = elapsed;
    received += part.size();
    if (received > 32 * 1024 * 1024)
        error = stage + " exceeded the inventory limit.";
    else {
        output += part;
        if (config && output.size() > 4096)
            output = output.right(4096);
        static const QRegularExpression more(R"((?:^|[\s\x08])--More--(?:\s|$))",
                                             QRegularExpression::CaseInsensitiveOption);
        if (more.match(QString::fromUtf8(output.right(256))).hasMatch())
            error = stage + " stopped at a paging prompt. Check session permissions.";
        else if (config && !filter.consume(part))
            error = "Effective configuration is incomplete or in an unrecognized format.";
    }
    return error.isEmpty();
}

bool ControllerReply::complete(const QString &node, bool localEdit, qint64 elapsed) {
    if (!error.isEmpty())
        return false;
    const bool bulk = database || config;
    if (elapsed >= (bulk ? 300000 : 45000) || (bulk && elapsed - lastData >= 45000)) {
        const QString why = !received                     ? "No data received."
                            : elapsed - lastData >= 45000 ? "No final prompt after 45 s idle."
                            : bulk                        ? "Read exceeded five minutes."
                                                          : "Expected prompt missing.";
        error = status(elapsed) + ". " + why;
        return false;
    }
    // Let split terminal redraws settle. Silence never counts as an acknowledgement.
    if (!received || elapsed - lastData < 250)
        return false;
    const auto prompt = roomPrompt(QString::fromUtf8(output.right(512)), opening);
    if (prompt.node.isEmpty())
        return false;
    if (!node.isEmpty() && prompt.node != node)
        error = stage + " returned an unexpected node. Check the controller hierarchy.";
    else if (prompt.pending && !localEdit)
        error = stage + " shows outstanding changes. Check with HN before continuing.";
    else {
        static const QRegularExpression refusal(
            R"((?:^|\n)\s*(?:%|error\b|invalid (?:input|command|parameter)|access denied|permission denied|authorization failed|unknown command|incomplete command|failed\b|warning\b|cannot\b|command failed|.*\bdoes not exist\b)|--More--)",
            QRegularExpression::CaseInsensitiveOption);
        if (QString::fromUtf8(output).replace('\r', '\n').contains(refusal))
            error = stage + " failed. Check command permissions and paging.";
    }
    return error.isEmpty();
}

namespace {
struct Shell {
    ssh_session ssh = ssh_new();
    ssh_channel ch = nullptr;
    QString error;
    Report progress;
    explicit Shell(Report report) : progress(report) {}
    Shell(const Shell &) = delete;
    ~Shell() {
        if (ch) {
            ssh_channel_close(ch);
            ssh_channel_free(ch);
        }
        if (ssh) {
            ssh_disconnect(ssh);
            ssh_free(ssh);
        }
    }
    bool fail(const QString &message) {
        error = message;
        return false;
    }
    bool interrupted() {
        return QThread::currentThread()->isInterruptionRequested();
    }

    bool command(const QString &line, QString *result = nullptr, const QString &node = {},
                 bool localEdit = false, CleanupAudit *audit = nullptr) {
        ControllerReply reply(line);
        if (progress)
            progress(reply.stage + "...");
        if (!error.isEmpty() || interrupted())
            return fail("Stopped. Refresh the controller before continuing.");
        if (!line.isEmpty()) {
            QByteArray data = (line + "\n").toUtf8();
            const int sent = ssh_channel_write(ch, data.constData(), uint32_t(data.size()));
            data.fill(0);
            if (sent != data.size())
                return fail("Incomplete SSH write. Check controller state before retrying.");
        }
        QElapsedTimer timer;
        timer.start();
        qint64 lastReport = 0;
        constexpr uint32_t readCapacity = 32 * 1024;
        QByteArray readBuffer(readCapacity, Qt::Uninitialized);
        bool prompted = false;
        while (!interrupted()) {
            const int n = ssh_channel_read_nonblocking(ch, readBuffer.data(), readCapacity, 0);
            const auto elapsed = timer.elapsed();
            if (n == SSH_ERROR || (n <= 0 && ssh_channel_is_eof(ch)))
                return fail(reply.status(elapsed) + ". SSH session closed.");
            if (n > 0) {
                const QByteArray chunk(readBuffer.constData(), n);
                if (audit && !audit->consume(chunk))
                    return fail("Unexpected reference or unreadable configuration. Cleanup blocked.");
                if (!reply.append(chunk, elapsed))
                    return fail(reply.error);
            }
            if (reply.complete(node, localEdit, elapsed)) {
                if (audit && !audit->complete())
                    return fail("Could not verify local ownership or device identity. Cleanup blocked.");
                if (result)
                    *result = reply.config ? reply.filter.filtered
                                           : QString::fromUtf8(reply.output).replace('\r', '\n');
                return true;
            }
            if (!reply.error.isEmpty())
                return fail(reply.error);
            if (reply.opening && !prompted && elapsed - reply.lastData >= 1500) {
                // Wake a silent login once. Never retry or answer any actual command.
                prompted = true;
                if (ssh_channel_write(ch, "\n", 1) != 1)
                    return fail("Cannot request the opening prompt.");
            }
            if (progress && elapsed - lastReport >= 1000) {
                progress(reply.status(elapsed));
                lastReport = elapsed;
            }
            if (n <= 0)
                QThread::msleep(20);
        }
        return fail("Controller read interrupted.");
    }
    void pause() {
        for (int j = 0; j < 40 && !interrupted(); ++j)
            QThread::msleep(250);
    }
    bool start(const Session &login) {
        if (!ssh || login.username.isEmpty() || login.password.isEmpty() ||
            !QRegularExpression(R"(^[a-zA-Z0-9.:-]+\z)").match(login.host).hasMatch() ||
            !QRegularExpression(R"(^/md/[a-zA-Z0-9_-]+\z)").match(login.node).hasMatch())
            return fail("Check the Towers host, node and sign-in.");
        long timeout = 10;
        int parseConfig = 0;
        ssh_options_set(ssh, SSH_OPTIONS_PROCESS_CONFIG, &parseConfig);
        ssh_options_set(ssh, SSH_OPTIONS_TIMEOUT, &timeout);
        if (ssh_options_set(ssh, SSH_OPTIONS_HOST, login.host.toUtf8().constData()) != SSH_OK ||
            ssh_options_set(ssh, SSH_OPTIONS_USER, login.username.toUtf8().constData()) != SSH_OK ||
            ssh_connect(ssh) != SSH_OK)
            return fail("Cannot connect to the Towers controller.");
        if (ssh_session_is_known_server(ssh) != SSH_KNOWN_HOSTS_OK)
            return fail(
                "Unverified host key. Ask HN to verify the SSH known_hosts entry before signing in.");
        if (ssh_userauth_password(ssh, nullptr, login.password.toUtf8().constData()) != SSH_AUTH_SUCCESS)
            return fail("Controller sign-in failed.");
        ch = ssh_channel_new(ssh);
        if (!ch || ssh_channel_open_session(ch) != SSH_OK)
            return fail("Cannot open controller channel.");
        if (ssh_channel_request_pty_size(ch, "xterm", 256, 48) != SSH_OK &&
            ssh_channel_request_pty(ch) != SSH_OK)
            return fail("Cannot open controller terminal.");
        if (ssh_channel_request_shell(ch) != SSH_OK)
            return fail("Cannot open controller shell.");
        return command({});
    }

    bool exclusive(const Session &login, const QString &group, const QSet<QString> &profiles) {
        const auto node = login.node.section('/', -1);
        auto devices = [&]() {
            QString hierarchy, switches;
            if (!command("show configuration node-hierarchy", &hierarchy, node) ||
                !command("show switches", &switches, node))
                return QMap<QString, QString>{};
            return towersDevices(hierarchy, switches);
        };
        const auto paths = devices();
        if (paths.isEmpty())
            return fail("Cannot account for every Towers device. Cleanup blocked.");
        for (auto it = paths.cbegin(); it != paths.cend(); ++it) {
            CleanupAudit child(group, profiles, it.key());
            if (!command("show configuration committed " + it.value(), nullptr, node, false, &child))
                return false;
        }
        CleanupAudit local(group, profiles), effective(group, profiles);
        if (!command("show configuration committed " + login.node, nullptr, node, false, &local) ||
            !command("show configuration effective", nullptr, node, false, &effective))
            return false;
        if (devices() != paths)
            return fail("Towers device inventory changed. Cleanup blocked.");
        return true;
    }

    bool pagingDisabled = false;
    bool database(const Session &login, QString &data) {
        if (!command("cd /mm", nullptr, "mm"))
            return false;
        if (!pagingDisabled && !command("no paging", nullptr, "mm"))
            return false;
        pagingDisabled = true;
        return command("show ap database", &data, "mm") &&
               command("cd " + login.node, nullptr, login.node.section('/', -1));
    }
    Snapshot poll(const Session &login, const Snapshot &expected) {
        QString data;
        if (!database(login, data))
            return {};
        auto result = expected;
        auto db = parseDatabase(data);
        result.aps = db.aps;
        result.error = db.error;
        if (!db.error.isEmpty())
            error = db.error;
        return result;
    }
    Snapshot read(const Session &login) {
        // Stream the effective configuration, retaining only group membership
        // and named profile relationships. No transcript or credentials on disk.
        QString data, config;
        if (!database(login, data) ||
            !command("show configuration effective", &config, login.node.section('/', -1)))
            return {};
        auto snapshot = parse(data, config);
        if (!snapshot.ready()) {
            error = snapshot.error;
            return {};
        }
        QSet<QString> seen;
        for (const auto &k : snapshot.definitions)
            seen.unite(k);
        if (seen.size() != 5) {
            error = "Incomplete WLAN or AAA profile inventory.";
            return {};
        }
        for (const auto &group : snapshot.groups)
            for (const auto &name : group.wlans)
                if (!snapshot.definitions.value(name).contains("wlan virtual-ap")) {
                    error = "Unresolved virtual AP reference in inventory.";
                    return {};
                }
        return snapshot;
    }
};
}

Result refresh(const Session &session, Report progress) {
    Shell shell(progress);
    Result result;
    if (session.host != "172.25.121.132" || session.node != "/md/WYNN-ENCORE")
        return {{}, "Unexpected Towers inventory target.", false};
    if (shell.start(session))
        result.inventory = shell.read(session);
    result.ok = result.inventory.ready() && shell.error.isEmpty();
    result.message = result.ok ? QString("%1 APs and %2 groups. Verify assignments before planning.")
                                     .arg(result.inventory.aps.size())
                                     .arg(result.inventory.groups.size())
                               : shell.error;
    return result;
}

Result execute(const Session &session, const Snapshot &reviewed, const Request &request, Report progress) {
    if (!session.canDeploy())
        return {{}, "Controller changes are disabled for this target.", false};
#if defined(ACS_ROOM_PROVISIONING) && !defined(ACS_QA_BUILD)
    Shell shell(progress);
    if (!shell.start(session))
        return {{}, shell.error, false};
    return runVerified(shell, session, reviewed, request, progress);
#else
    Q_UNUSED(reviewed);
    Q_UNUSED(request);
    Q_UNUSED(progress);
    return {{}, "Read-only build.", false};
#endif
}
}
