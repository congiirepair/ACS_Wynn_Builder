#include "SuiteWorkflow.h"
#include "SuiteExecution.h"
#include <libssh/libssh.h>
#include <QRegularExpression>
#include <QElapsedTimer>
#include <QThread>

namespace Rooms {
// Only the separate room testing target can issue reviewed changes.
bool Session::canDeploy() const {
#if defined(ACS_ROOM_TESTING) && !defined(ACS_QA_BUILD)
    return host=="172.25.121.132" && node=="/md/WYNN-ENCORE";
#else
    return false;
#endif
}

bool InventoryFilter::consume(const QByteArray &part) {
    static const QRegularExpression definition(R"(^(?:ap-group|wlan (?:virtual-ap|ssid-profile|ht-ssid-profile)|aaa (?:profile|authentication dot1x))\s+)");
    static const QRegularExpression reference(R"(^(?:virtual-ap|essid|aaa-profile|ssid-profile|ht-ssid-profile|authentication-dot1x)\s+)");
    static const QRegularExpression binding(R"(^[A-Za-z0-9-]+-profile\s+)");
    static const QRegularExpression bare(R"(^[A-Za-z0-9_.:-]+\z)");
    static const QRegularExpression quoted(R"rx(^"[^"\x00-\x1f]+"\z)rx");
    static const QRegularExpression ansi(R"(\x1B\[[0-9;?]*[A-Za-z])");
    pending+=part;
    qsizetype start=0;
    for (;;) {
        const auto split=pending.indexOf('\n',start);
        if (split<0) break;
        const auto raw=QString::fromUtf8(pending.mid(start,split-start)).remove('\r').remove(ansi);
        start=split+1;
        const auto text=raw.trimmed();
        if (text.isEmpty()) continue;
        if (text.startsWith('%') || text.contains("--More--",Qt::CaseInsensitive) || text.contains(QChar::ReplacementCharacter))
            return false;
        const bool header=!raw.at(0).isSpace() || text=="!";
        if (header) inGroup=text.startsWith("ap-group ");
        auto match=(header?definition:reference).match(text);
        if (!header && inGroup && !match.hasMatch()) match=binding.match(text);
        if (!match.hasMatch()) {
            if (header) filtered+="!\n";
            else if (inGroup) filtered+="  [unsupported setting]\n";
            continue;
        }
        const auto kind=match.captured().trimmed();
        auto name=text.mid(match.capturedEnd());
        if (bare.match(name).hasMatch()) name="\""+name+"\"";
        if (!quoted.match(name).hasMatch()) return false;
        filtered+=(header?QString():QString("  "))+kind+" "+name+"\n";
    }
    pending.remove(0,start);
    return pending.size()<65536;
}

namespace {
struct Shell {
    ssh_session ssh=ssh_new();
    ssh_channel ch=nullptr;
    QString error;
    Shell()=default;
    Shell(const Shell&)=delete;
    ~Shell() {
        if (ch) { ssh_channel_close(ch); ssh_channel_free(ch); }
        if (ssh) { ssh_disconnect(ssh); ssh_free(ssh); }
    }
    bool fail(const QString &message) { error=message; return false; }
    bool interrupted() { return QThread::currentThread()->isInterruptionRequested(); }

    bool command(const QString &line, QString *result=nullptr, const QString &node={}, bool localEdit=false) {
        const bool inventory=line=="show configuration effective";
        InventoryFilter filter;
        if (!error.isEmpty() || interrupted()) return fail("Stopped. Refresh the controller before continuing.");
        if (!line.isEmpty()) {
            QByteArray data=(line+"\n").toUtf8();
            const int sent=ssh_channel_write(ch,data.constData(),uint32_t(data.size()));
            data.fill(0);
            if (sent!=data.size()) return fail("Incomplete SSH write. Check controller state before retrying.");
        }
        QElapsedTimer timer; timer.start();
        QByteArray output;
        static const QRegularExpression prompt(
            R"rx((?:^|\n)\s*\([^()\r\n]{1,60}\)\s*([*^~]{0,3})\s*\[([^\]\r\n]+)\]\s*(?:\((?:[^()"\r\n]|"[^"\r\n]*")+\)\s*)?#(?:[ \t\x08]*#)?\s*\z)rx");
        qsizetype received=0;
        static const QRegularExpression refusal(
            R"((?:^|\n)\s*(?:%|error\b|invalid (?:input|command|parameter)|access denied|permission denied|authorization failed|unknown command|incomplete command|failed\b|warning\b|cannot\b|command failed|.*\bdoes not exist\b)|--More--)",
            QRegularExpression::CaseInsensitiveOption);
        while (timer.elapsed()<45000 && !interrupted()) {
            char buf[32768];
            int n=ssh_channel_read_timeout(ch,buf,sizeof(buf),0,300);
            if (n==SSH_ERROR || ssh_channel_is_eof(ch)) break;
            if (n<=0) continue;
            received+=n;
            if (received>32*1024*1024) return fail("Controller reply exceeds the inventory limit.");
            if (inventory && !filter.consume(QByteArray(buf,n))) return fail("Incomplete or unrecognized controller inventory.");
            output.append(buf,n);
            if (inventory && output.size()>4096) output=output.right(4096);
            auto tail=QString::fromUtf8(output.right(512)).remove('\r');
            static const QRegularExpression ansi(R"(\x1B\[[0-9;?]*[A-Za-z])");
            tail.remove(ansi);
            auto match=prompt.match(tail);
            if (!line.isEmpty() && received<=512 && match.hasMatch() && tail.left(match.capturedStart()).trimmed().isEmpty()) continue;
            if (!match.hasMatch()) continue;
            if (!node.isEmpty() && match.captured(2)!=node)
                return fail("Unexpected configuration node. Check the controller hierarchy.");
            if (match.captured(1).contains('^') && !localEdit) return fail("Controller has outstanding changes. Check with HN before continuing.");
            auto response=QString::fromUtf8(output).remove('\r');
            if (response.contains(refusal)) return fail("Controller rejected a request or returned paginated output. Verify permissions and inventory.");
            if (result) *result=inventory?filter.filtered:response;
            return true;
        }
        return fail("No complete controller response. Verify the controller before continuing.");
    }
    void pause() {
        for (int j=0;j<40 && !interrupted();++j) QThread::msleep(250);
    }
    bool start(const Session &login) {
        if (!ssh || login.username.isEmpty() || login.password.isEmpty()
            || !QRegularExpression(R"(^[a-zA-Z0-9.:-]+\z)").match(login.host).hasMatch()
            || !QRegularExpression(R"(^/md/[a-zA-Z0-9_-]+\z)").match(login.node).hasMatch())
            return fail("Check the Towers host, node and sign-in.");
        long timeout=10;
        int parseConfig=0;
        ssh_options_set(ssh,SSH_OPTIONS_PROCESS_CONFIG,&parseConfig);
        ssh_options_set(ssh,SSH_OPTIONS_TIMEOUT,&timeout);
        if (ssh_options_set(ssh,SSH_OPTIONS_HOST,login.host.toUtf8().constData())!=SSH_OK ||
            ssh_options_set(ssh,SSH_OPTIONS_USER,login.username.toUtf8().constData())!=SSH_OK ||
            ssh_connect(ssh)!=SSH_OK) return fail("Cannot connect to the Towers controller.");
        if (ssh_session_is_known_server(ssh)!=SSH_KNOWN_HOSTS_OK)
            return fail("Unverified host key. Ask HN to verify the SSH known_hosts entry before signing in.");
        if (ssh_userauth_password(ssh,nullptr,login.password.toUtf8().constData())!=SSH_AUTH_SUCCESS)
            return fail("Controller sign-in failed.");
        ch=ssh_channel_new(ssh);
        if (!ch || ssh_channel_open_session(ch)!=SSH_OK || ssh_channel_request_pty_size(ch,"dumb",512,60)!=SSH_OK
            || ssh_channel_request_shell(ch)!=SSH_OK) return fail("Cannot open controller shell.");
        return command({}) && command("cd /mm",nullptr,"mm") && command("no paging");
    }

    bool database(const Session &login,QString &data) {
        return command("cd /mm",nullptr,"mm") && command("show ap database",&data,"mm")
            && command("cd "+login.node,nullptr,login.node.section('/',-1));
    }
    Snapshot poll(const Session &login,const Snapshot &expected) {
        QString data;
        if (!database(login,data)) return {};
        auto result=expected;
        auto db=parseDatabase(data);
        result.aps=db.aps;
        result.error=db.error;
        if (!db.error.isEmpty()) error=db.error;
        return result;
    }
    Snapshot read(const Session &login) {
        // Stream the effective configuration, retaining only group membership
        // and named profile relationships. No transcript or credentials on disk.
        QString data,config;
        if (!database(login,data) || !command("show configuration effective",&config,login.node.section('/',-1)))
            return {};
        auto snapshot=parse(data,config);
        if (!snapshot.ready()) {error=snapshot.error; return {};}
        QSet<QString> seen;
        for (const auto &k:snapshot.definitions) seen.unite(k);
        if (seen.size()!=5) {error="Incomplete WLAN or AAA profile inventory."; return {};}
        for (const auto &group:snapshot.groups)
            for (const auto &name:group.wlans)
                if (!snapshot.definitions.value(name).contains("wlan virtual-ap")) {
                    error="Unresolved virtual AP reference in inventory."; return {};
                }
        return snapshot;
    }
};
}

Result refresh(const Session &session) {
    Shell shell;
    Result result;
    if (session.host!="172.25.121.132" || session.node!="/md/WYNN-ENCORE")
        return {{},"Unexpected Towers inventory target.",false};
    if (shell.start(session)) result.inventory=shell.read(session);
    result.ok=result.inventory.ready() && shell.error.isEmpty();
    result.message=result.ok?QString("%1 APs and %2 groups. Verify assignments before planning.")
        .arg(result.inventory.aps.size()).arg(result.inventory.groups.size()):shell.error;
    return result;
}

Result execute(const Session &session,const Snapshot &reviewed,const Request &request,Report progress) {
    if (!session.canDeploy()) return {{},"Controller changes are disabled for this target.",false};
#if defined(ACS_ROOM_TESTING) && !defined(ACS_QA_BUILD)
    Shell shell;
    if (!shell.start(session)) return {{},shell.error,false};
    return runVerified(shell,session,reviewed,request,progress);
#else
    Q_UNUSED(reviewed);
    Q_UNUSED(request);
    Q_UNUSED(progress);
    return {{},"Read-only build.",false};
#endif
}
}
