#include "ACS_Wynn_Builder.h"
#ifdef ACS_ROOM_TESTING
#include "rooms/SuitePanel.h"
#endif
#ifdef ACS_ROOM_WORKFLOW
#include "RoomWorkflow.h"
#include "RoomPanel.h"
#endif
#include "OrderImport.h"
#include "PasswordField.h"
#include "ActionButtons.h"
#include "MidnightWorkspace.h"
#include "wifi/Lab.h"
#include "chomp/TechChomp.h"
#ifdef ACS_AIRWAVE
#include "AirWaveReports.h"
#endif
#include <QButtonGroup>
#include <QGuiApplication>
#include <QFontDatabase>
#include <QCoreApplication>
#include <QClipboard>
#include <QMimeData>
#include <QKeyEvent>
#include <QStyledItemDelegate>
#include <QMessageBox>
#include <QTimer>
#include <QIcon>
#include <QThread>
#include <QScopeGuard>
#include <QDebug>
#include <QDesktopServices>
#include <QDateTime>
#include <QElapsedTimer>
#include <QGridLayout>
#include <QCryptographicHash>
#include <QDialogButtonBox>
#include <QScreen>
#include <QWindow>
#include <QStyleHints>
#include <QSplitter>
#include <QProgressBar>
#include <QTcpSocket>
#include <algorithm>
#include <functional>
#include <memory>

QString resolveCiscoInterfaceName(const QString& selection);
QString formatCiscoInterfaceLabel(const QString& interfaceName);
QStringList ciscoWizardMiscGroups();
bool ensureTrustedHost(QWidget* parent, const QString& ip, const QString& user,
    const DeploymentOptions& deployOptions, QString* errorMessage = nullptr);

namespace {
#ifdef ACS_ROOM_WORKFLOW
constexpr auto qaSettingsName="ACS Tool QA";
#else
constexpr auto qaSettingsName="ACS Towers Form QA";
#endif
// Intercept image paste before focused editors consume Ctrl+V. Ordinary text
// and paste events in dialogs stay with the focused control.
class ScreenshotPasteFilter final : public QObject {
    QAction *action;
    QWidget *owner;
    std::function<void(const QImage&)> open;
public:
    ScreenshotPasteFilter(QWidget *window,QAction *importAction,std::function<void(const QImage&)> handler)
        : QObject(importAction),action(importAction),owner(window),open(std::move(handler)) {}
    bool eventFilter(QObject *receiver,QEvent *event) override {
        if (event->type()!=QEvent::KeyPress) return false;
        auto *key=static_cast<QKeyEvent*>(event);
        if (!key->matches(QKeySequence::Paste) || QApplication::activeModalWidget()
            || !owner->isVisible() || !action->isEnabled()) return false;
        auto *widget=qobject_cast<QWidget*>(receiver);
        if (!widget || widget->window()!=owner) return false;
        const auto *clipboard=QApplication::clipboard();
        if (!clipboard->mimeData() || !clipboard->mimeData()->hasImage()) return false;
        if (!key->isAutoRepeat()) open(clipboard->image());
        return true;
    }
};

constexpr int kCiscoPromptTimeoutMs = 20000;
constexpr int kCiscoQuietWindowMs = 1200;
constexpr int kCiscoReadPollMs = 100;
constexpr int kCiscoLoginRetryTimeoutMs = 3000;
constexpr int kCiscoLoginOverallTimeoutMs = 15000;
constexpr int kUpdateChannelStable = 0;
constexpr int kUpdateChannelTesting = 1;
constexpr int kControllerTcpProbeTimeoutMs = 2500;
constexpr int kUpdateMetadataTransferTimeoutMs = 12000;
constexpr int kUpdatePackageTransferTimeoutMs = 30000;
constexpr qint64 kTrustedControllerPreflightCacheMs = 30000;
constexpr long kCiscoTrustCheckTimeoutSeconds = 8;
constexpr long kCiscoSessionConnectTimeoutSeconds = 20;
constexpr long kArubaTrustCheckTimeoutSeconds = 10;
constexpr long kArubaSessionConnectTimeoutSeconds = 10;

void applySshOptions(ssh_session session, const QString& host, const QString& user, bool isCiscoMode, long timeoutSeconds);
void closeSshSession(ssh_session& session);

QString normalizeVersionLabel(QString version)
{
    version = version.trimmed();
    if (version.startsWith('v', Qt::CaseInsensitive))
        version.remove(0, 1);
    return version;
}

QStringList splitVersionTokenParts(const QString& token)
{
    return token.split(QRegularExpression(R"([.-])"), Qt::SkipEmptyParts);
}

QString versionCore(const QString& version)
{
    return normalizeVersionLabel(version).section('-', 0, 0);
}

QString versionPrerelease(const QString& version)
{
    const QString normalized = normalizeVersionLabel(version);
    return normalized.contains('-') ? normalized.section('-', 1) : QString();
}

int commandMaxWaitMs(const QString& rawLine, const QString& previousRawLine = QString())
{
    const QString line = rawLine.trimmed().toLower();
    const QString previousLine = previousRawLine.trimmed().toLower();
    if (line.isEmpty())
        return 2000;

    if (line == "configuration commit"
        || line == "write memory"
        || line == "save config"
        || line.startsWith("copy running-config startup-config")) {
        return 15000;
    }

    if (line == "y"
        && (previousLine == "save config"
            || previousLine.startsWith("copy running-config startup-config"))) {
        return 15000;
    }

    return 2000;
}

struct ControllerPreflightCacheEntry
{
    QString ip;
    QString user;
    bool isCiscoMode = false;
    qint64 verifiedAtMs = 0;
};

ControllerPreflightCacheEntry g_controllerPreflightCache;

QString normalizedControllerIdentity(QString value)
{
    return value.trimmed().toLower();
}

bool hasFreshTrustedControllerPreflight(const QString& ip, const QString& user, const DeploymentOptions& deployOptions)
{
    if (g_controllerPreflightCache.verifiedAtMs <= 0)
        return false;

    const qint64 ageMs = QDateTime::currentMSecsSinceEpoch() - g_controllerPreflightCache.verifiedAtMs;
    if (ageMs < 0 || ageMs > kTrustedControllerPreflightCacheMs)
        return false;

    return g_controllerPreflightCache.isCiscoMode == deployOptions.useCiscoShellLogin
        && normalizedControllerIdentity(g_controllerPreflightCache.ip) == normalizedControllerIdentity(ip)
        && normalizedControllerIdentity(g_controllerPreflightCache.user) == normalizedControllerIdentity(user);
}

void rememberTrustedControllerPreflight(const QString& ip, const QString& user, const DeploymentOptions& deployOptions)
{
    g_controllerPreflightCache.ip = ip.trimmed();
    g_controllerPreflightCache.user = user.trimmed();
    g_controllerPreflightCache.isCiscoMode = deployOptions.useCiscoShellLogin;
    g_controllerPreflightCache.verifiedAtMs = QDateTime::currentMSecsSinceEpoch();
}

void clearTrustedControllerPreflightCache()
{
    g_controllerPreflightCache = ControllerPreflightCacheEntry();
}

bool selectGithubReleaseObject(const QJsonDocument& document, bool preferPrerelease, QJsonObject* selectedRelease)
{
    if (!selectedRelease)
        return false;

    if (document.isObject()) {
        *selectedRelease = document.object();
        return true;
    }

    if (!document.isArray())
        return false;

    const QJsonArray releases = document.array();
    for (const QJsonValue& releaseValue : releases) {
        if (!releaseValue.isObject())
            continue;

        const QJsonObject release = releaseValue.toObject();
        if (release.value("draft").toBool(false))
            continue;
        if (release.value("prerelease").toBool(false) != preferPrerelease)
            continue;
        *selectedRelease = release;
        return true;
    }

    return false;
}

bool probeControllerEndpoint(const QString& ip, int port, int timeoutMs, QString* errorMessage)
{
    if (errorMessage)
        errorMessage->clear();

    QTcpSocket socket;
    socket.connectToHost(ip.trimmed(), quint16(port));
    if (socket.waitForConnected(timeoutMs)) {
        socket.abort();
        return true;
    }

    if (errorMessage) {
        *errorMessage = QString("Could not reach %1:%2 within %3 ms. Check the controller IP and VPN connection.")
            .arg(ip.trimmed())
            .arg(port)
            .arg(timeoutMs);
        const QString socketError = socket.errorString().trimmed();
        if (!socketError.isEmpty())
            *errorMessage += "\n\nSocket error: " + socketError;
    }

    socket.abort();
    return false;
}

struct HostTrustProbeResult
{
    bool trusted = false;
    bool needsApproval = false;
    QString errorMessage;
    QString stateLabel;
    QString fingerprint = "<unavailable>";
};

QString sshFingerprint(ssh_session session) {
    ssh_key key=nullptr;
    unsigned char *hash=nullptr;
    size_t length=0;
    QString result;
    if (ssh_get_server_publickey(session,&key)==SSH_OK &&
        ssh_get_publickey_hash(key,SSH_PUBLICKEY_HASH_SHA256,&hash,&length)==SSH_OK && hash && length) {
        char *printed=ssh_get_fingerprint_hash(SSH_PUBLICKEY_HASH_SHA256,hash,length);
        if (printed) {
            result=QString::fromUtf8(printed);
            ssh_string_free_char(printed);
        }
    }
    if (hash) ssh_clean_pubkey_hash(&hash);
    if (key) ssh_key_free(key);
    return result;
}

HostTrustProbeResult inspectTrustedHost(const QString& ip, const QString& user, const DeploymentOptions& deployOptions)
{
    HostTrustProbeResult result;

    QString probeError;
    if (!probeControllerEndpoint(ip, 22, kControllerTcpProbeTimeoutMs, &probeError)) {
        result.errorMessage = probeError;
        return result;
    }

    ssh_session session = ssh_new();
    if (!session) {
        result.errorMessage = "Unable to create SSH session for host trust check.";
        return result;
    }

    const long sshTimeoutSeconds = deployOptions.useCiscoShellLogin
        ? kCiscoTrustCheckTimeoutSeconds
        : kArubaTrustCheckTimeoutSeconds;
    applySshOptions(session, ip, user, deployOptions.useCiscoShellLogin, sshTimeoutSeconds);

    const auto cleanupSession = [&]() {
        closeSshSession(session);
    };

    if (ssh_connect(session) != SSH_OK) {
        result.errorMessage = QString("Connection failed during host trust check: %1").arg(ssh_get_error(session));
        cleanupSession();
        return result;
    }

    const int knownState = ssh_session_is_known_server(session);
    if (knownState == SSH_KNOWN_HOSTS_OK) {
        result.trusted = true;
        cleanupSession();
        return result;
    }

    result.fingerprint=sshFingerprint(session);
    if (result.fingerprint.isEmpty())
        result.errorMessage="Could not read the controller fingerprint.";

    switch (knownState) {
    case SSH_KNOWN_HOSTS_CHANGED:
        result.stateLabel = "The controller host key has changed.";
        break;
    case SSH_KNOWN_HOSTS_OTHER:
        result.stateLabel = "A different host key type is already stored for this controller.";
        break;
    case SSH_KNOWN_HOSTS_NOT_FOUND:
        result.stateLabel = "No known_hosts file was found for this Windows profile yet.";
        break;
    case SSH_KNOWN_HOSTS_UNKNOWN:
        result.stateLabel = "This controller is not present in known_hosts.";
        break;
    case SSH_KNOWN_HOSTS_ERROR:
    default:
        result.errorMessage = QString("Unable to verify the controller host key: %1").arg(ssh_get_error(session));
        break;
    }

    if (result.errorMessage.isEmpty())
        result.needsApproval = true;

    cleanupSession();
    return result;
}

bool saveTrustedHost(const QString& ip, const QString& user, const DeploymentOptions& deployOptions, const QString &expected, QString* errorMessage)
{
    if (errorMessage)
        errorMessage->clear();

    ssh_session session = ssh_new();
    if (!session) {
        if (errorMessage)
            *errorMessage = "Unable to create SSH session for host trust acceptance.";
        return false;
    }

    const long sshTimeoutSeconds = deployOptions.useCiscoShellLogin
        ? kCiscoTrustCheckTimeoutSeconds
        : kArubaTrustCheckTimeoutSeconds;
    applySshOptions(session, ip, user, deployOptions.useCiscoShellLogin, sshTimeoutSeconds);

    const auto cleanupSession = [&]() {
        closeSshSession(session);
    };

    if (ssh_connect(session) != SSH_OK) {
        if (errorMessage)
            *errorMessage = QString("Connection failed while saving host trust: %1").arg(ssh_get_error(session));
        cleanupSession();
        return false;
    }

    if (expected.isEmpty() || sshFingerprint(session)!=expected) {
        if (errorMessage) *errorMessage="Host key changed during approval. No key was saved.";
        cleanupSession();
        return false;
    }
    if (ssh_session_update_known_hosts(session) != SSH_OK) {
        if (errorMessage)
            *errorMessage = QString("Failed to save trusted host key: %1").arg(ssh_get_error(session));
        cleanupSession();
        return false;
    }

    cleanupSession();
    return true;
}

void applySshOptions(ssh_session session, const QString& host, const QString& user, bool isCiscoMode, long timeoutSeconds)
{
    const QByteArray hostUtf8 = host.toUtf8();
    const QByteArray userUtf8 = user.toUtf8();
    const int sshPort = 22;

    ssh_options_set(session, SSH_OPTIONS_HOST, hostUtf8.constData());
    if (!userUtf8.isEmpty())
        ssh_options_set(session, SSH_OPTIONS_USER, userUtf8.constData());
    ssh_options_set(session, SSH_OPTIONS_PORT, &sshPort);
    ssh_options_set(session, SSH_OPTIONS_TIMEOUT, &timeoutSeconds);

    if (!isCiscoMode)
        return;

    const char* preferredHostKeys = "ssh-rsa,rsa-sha2-256,rsa-sha2-512,ecdsa-sha2-nistp256,ssh-ed25519";
    const char* preferredKex = "diffie-hellman-group14-sha1,diffie-hellman-group14-sha256,diffie-hellman-group1-sha1,diffie-hellman-group-exchange-sha1,diffie-hellman-group-exchange-sha256,ecdh-sha2-nistp256,curve25519-sha256";
    const char* preferredCiphers = "aes128-ctr,aes192-ctr,aes256-ctr,aes128-cbc,aes256-cbc,3des-cbc";
    const char* preferredHmacs = "hmac-sha1,hmac-sha2-256,hmac-sha2-512";

    ssh_options_set(session, SSH_OPTIONS_HOSTKEYS, preferredHostKeys);
    ssh_options_set(session, SSH_OPTIONS_KEY_EXCHANGE, preferredKex);
    ssh_options_set(session, SSH_OPTIONS_CIPHERS_C_S, preferredCiphers);
    ssh_options_set(session, SSH_OPTIONS_CIPHERS_S_C, preferredCiphers);
    ssh_options_set(session, SSH_OPTIONS_HMAC_C_S, preferredHmacs);
    ssh_options_set(session, SSH_OPTIONS_HMAC_S_C, preferredHmacs);
}

void closeSshChannel(ssh_channel& channel)
{
    if (!channel)
        return;

    ssh_channel_send_eof(channel);
    ssh_channel_close(channel);
    ssh_channel_free(channel);
    channel = nullptr;
}

void closeSshSession(ssh_session& session)
{
    if (!session)
        return;

    ssh_disconnect(session);
    ssh_free(session);
    session = nullptr;
}

bool readNonBlockingShell(ssh_channel channel, char* readBuf, int readBufSize, QString* collected, std::function<void(const QString&)> onChunk = {})
{
    bool receivedData = false;
    int n = 0;
    while ((n = ssh_channel_read_nonblocking(channel, readBuf, readBufSize - 1, 0)) > 0) {
        readBuf[n] = '\0';
        const QString chunk = QString::fromLocal8Bit(readBuf, n);
        if (collected)
            collected->append(chunk);
        if (onChunk)
            onChunk(chunk);
        receivedData = true;
    }
    return receivedData;
}

bool waitForPrompt(ssh_channel channel,
    char* readBuf,
    int readBufSize,
    const QStringList& prompts,
    int timeoutMs,
    QString* transcript,
    QString* errorMessage,
    const QString& stageLabel,
    std::function<void(const QString&)> onChunk = {})
{
    QString collected = transcript ? *transcript : QString();
    QElapsedTimer timer;
    timer.start();

    while (timer.elapsed() < timeoutMs) {
        const bool receivedData = readNonBlockingShell(channel, readBuf, readBufSize, &collected, onChunk);
        const QString lowered = collected.toLower();
        for (const QString& prompt : prompts) {
            if (lowered.contains(prompt.toLower())) {
                if (transcript)
                    *transcript = collected;
                return true;
            }
        }

        if (!receivedData)
            QThread::msleep(kCiscoReadPollMs);
    }

    if (transcript)
        *transcript = collected;
    if (errorMessage) {
        QString snippet = collected.simplified();
        if (snippet.length() > 220)
            snippet = snippet.left(220) + "...";
        if (snippet.isEmpty())
            snippet = "(no controller output received)";
        *errorMessage = QString("Timed out during %1. Last output: %2").arg(stageLabel, snippet);
    }
    return false;
}

bool waitForShellQuiet(ssh_channel channel,
    char* readBuf,
    int readBufSize,
    int quietWindowMs,
    int maxWaitMs,
    QString* transcript = nullptr,
    std::function<void(const QString&)> onChunk = {})
{
    QElapsedTimer totalTimer;
    QElapsedTimer quietTimer;
    totalTimer.start();
    quietTimer.start();

    while (totalTimer.elapsed() < maxWaitMs) {
        const bool receivedData = readNonBlockingShell(channel, readBuf, readBufSize, transcript, onChunk);
        if (receivedData) {
            quietTimer.restart();
        } else if (quietTimer.elapsed() >= quietWindowMs) {
            return true;
        } else {
            QThread::msleep(kCiscoReadPollMs);
        }
    }

    return false;
}

int writeShellLine(ssh_channel channel, const QString& line)
{
    const QByteArray payload = (line + "\n").toUtf8();
    return ssh_channel_write(channel, payload.constData(), static_cast<uint32_t>(payload.size()));
}

bool completeCiscoShellLogin(ssh_channel channel,
    const QString& user,
    const QString& pass,
    char* readBuf,
    int readBufSize,
    QString* errorMessage = nullptr,
    std::function<void(const QString&)> onChunk = {},
    std::function<void(const QString&)> onLog = {},
    int overallTimeoutMs = kCiscoLoginOverallTimeoutMs)
{
    auto log = [&](const QString& message) {
        if (onLog)
            onLog(message);
    };

    QElapsedTimer loginTimer;
    loginTimer.start();
    auto remainingLoginBudget = [&]() {
        return overallTimeoutMs - static_cast<int>(loginTimer.elapsed());
    };
    auto failIfOutOfBudget = [&](const QString& stageLabel) {
        if (remainingLoginBudget() > 0)
            return false;

        if (errorMessage)
            *errorMessage = QString("Timed out during %1. The Cisco controller did not finish shell login before the safety deadline.")
                .arg(stageLabel);
        return true;
    };

    auto waitForCiscoPrompt = [&](const QStringList& prompts, const QString& stageLabel, QString* transcript) {
        if (failIfOutOfBudget(stageLabel))
            return false;

        const int firstAttemptTimeout = qMin(kCiscoPromptTimeoutMs, remainingLoginBudget());
        if (waitForPrompt(channel, readBuf, readBufSize, prompts, firstAttemptTimeout, transcript, errorMessage, stageLabel, onChunk))
            return true;

        if (failIfOutOfBudget(stageLabel + " retry"))
            return false;
        log(">>> Cisco shell login: no prompt detected, sending another Enter...");
        writeShellLine(channel, QString());
        const int retryTimeout = qMin(kCiscoLoginRetryTimeoutMs, remainingLoginBudget());
        if (retryTimeout > 0
            && waitForPrompt(channel, readBuf, readBufSize, prompts, retryTimeout, transcript, errorMessage, stageLabel + " retry", onChunk))
            return true;

        if (failIfOutOfBudget(stageLabel + " final retry"))
            return false;
        log(">>> Cisco shell login: still waiting, sending one final Enter...");
        writeShellLine(channel, QString());
        const int finalRetryTimeout = qMin(kCiscoLoginRetryTimeoutMs, remainingLoginBudget());
        return finalRetryTimeout > 0
            && waitForPrompt(channel, readBuf, readBufSize, prompts, finalRetryTimeout, transcript, errorMessage, stageLabel + " final retry", onChunk);
    };

    ssh_channel_write(channel, "\n", 1);
    QThread::msleep(300);

    QString transcript;
    if (!waitForCiscoPrompt({ "login as:", "please enter the user", "user:", "password:", ">", "#" }, "initial Cisco controller prompt", &transcript))
        return false;

    QString loweredTranscript = transcript.toLower();
    if (loweredTranscript.contains("login as:")) {
        log(">>> Cisco shell login: sending blank login name...");
        writeShellLine(channel, QString());
        transcript.clear();
        if (!waitForCiscoPrompt({ "please enter the user", "user:", "password:", ">", "#" }, "blank login name handoff", &transcript))
            return false;
        loweredTranscript = transcript.toLower();
    }

    if (loweredTranscript.contains("user:")) {
        log(">>> Cisco shell login: sending username...");
        writeShellLine(channel, user);
        transcript.clear();
        if (!waitForCiscoPrompt({ "password:", "user:", ">", "#" }, "username submission", &transcript))
            return false;
        loweredTranscript = transcript.toLower();

        if (loweredTranscript.contains("user:")) {
            log(">>> Cisco shell login: controller repeated user prompt, sending username again...");
            writeShellLine(channel, user);
            transcript.clear();
            if (!waitForCiscoPrompt({ "password:", ">", "#" }, "username resubmission", &transcript))
                return false;
            loweredTranscript = transcript.toLower();
        }
    }

    if (loweredTranscript.contains("password:")) {
        log(">>> Cisco shell login: sending password...");
        writeShellLine(channel, pass);
        transcript.clear();
        if (failIfOutOfBudget("password submission"))
            return false;
        const int passwordTimeout = qMin(kCiscoPromptTimeoutMs, remainingLoginBudget());
        if (!waitForPrompt(channel, readBuf, readBufSize, { ">", "#", "save config", "config wlan" }, passwordTimeout, &transcript, errorMessage, "password submission", onChunk))
            return false;
    }

    return true;
}

QString stripCiscoPagerTokens(QString chunk)
{
    chunk.replace("--More-- or (q)uit", "", Qt::CaseInsensitive);
    chunk.replace("--More--", "", Qt::CaseInsensitive);
    chunk.replace("(q)uit", "", Qt::CaseInsensitive);
    return chunk;
}

// ====================================================
// PROMPT-DETECTION FAST PATH FOR THE DEPLOY LOOPS
// ====================================================
//
// Historically both deploy loops paid a fixed 250 ms "channel went quiet"
// window after every single command. On a 130-line script that is ~30 s of
// pure waiting. Detecting the CLI prompt lets us advance the instant the
// controller hands the shell back.
//
// SAFETY CONTRACT (this is config being pushed to live casino controllers):
//
//   * Detection is an ADDITIONAL early exit only. If nothing is detected the
//     loop falls through to the exact same quiet-window / max-wait / WARNING
//     behaviour that shipped before, so the worst case is byte-for-byte
//     today's behaviour and never slower.
//   * The commands that git history singled out for longer waits
//     ("Wait longer after commit and save commands" 4515a7a, "Wait longer
//     after save confirmations" e8e5d1a) are excluded from the fast path
//     entirely and keep their quiet-window behaviour.
//   * Detection is deliberately conservative. A '#' or '>' anywhere inside
//     command output cannot trigger it: the character has to be the last
//     non-whitespace character of the buffer AND sit on a line shaped like a
//     real controller prompt.

constexpr int kCommandQuietWindowMs = 250;
constexpr int kDefaultCommandMaxWaitMs = 2000;
constexpr int kPromptTailScanChars = 400;

// How a per-command wait is allowed to finish early.
enum class CommandCompletionSignal {
    RequiredPrompt, // Towers must acknowledge each command at the selected node
    QuietOnly,   // exactly the pre-existing behaviour: quiet window only
    Prompt,      // quiet window OR the controller prompt reappearing
    Question     // quiet window OR a "(y/n)" confirmation question
};

// Returns the last non-empty line of the buffer tail with terminal noise
// removed. `hasPrecedingContent` reports whether anything came before that
// line, which is how we make sure the command echo has already landed.
QString controllerTailLine(const QString& buffer, bool* hasPrecedingContent = nullptr)
{
    // Only the tail can hold a prompt, so the scan cost stays constant no
    // matter how much output a command produced.
    const bool truncated = buffer.size() > kPromptTailScanChars;
    QString tail = truncated ? buffer.right(kPromptTailScanChars) : buffer;

    static const QRegularExpression ansiEscape(R"(\x1B\[[0-9;?]*[A-Za-z])");
    tail.remove(ansiEscape);
    tail = stripCiscoPagerTokens(tail);
    tail.replace('\r', '\n');

    while (!tail.isEmpty() && tail.at(tail.size() - 1).isSpace())
        tail.chop(1);

    const int lastBreak = tail.lastIndexOf('\n');
    if (hasPrecedingContent) {
        // A bare line break is NOT preceding content. A command whose wait ended
        // on the quiet window can leave the trailing "\r\n" of the previous
        // response unread, so the next command's very first read can be nothing
        // but "\r\n(WYNN-MC1) #" - a stale prompt that would otherwise be
        // mistaken for this command already finishing. Requiring real text
        // before the prompt means the command echo has genuinely landed.
        *hasPrecedingContent = truncated
            || (lastBreak >= 0 && !QStringView(tail).left(lastBreak).trimmed().isEmpty());
    }

    return lastBreak >= 0 ? tail.mid(lastBreak + 1) : tail;
}

// True when the buffer ends with something that really looks like a
// controller prompt handed back to us.
//
//   Aruba : "(WYNN-MC1) #", "(WYNN-MC1) [mynode] #", "(WYNN-MC1) *[mynode] (config) #"
//   Cisco : "(Cisco Controller) >"
//
// The leading "(hostname)" group is required, which is what keeps a stray '#'
// in command output from ever advancing the loop.
bool tailLooksLikeControllerPrompt(const QString& buffer)
{
    bool hasPrecedingContent = false;
    const QString line = controllerTailLine(buffer, &hasPrecedingContent);

    // A buffer that is nothing but a prompt is treated as leftover output from
    // the previous command, never as this command finishing.
    if (!hasPrecedingContent || line.isEmpty() || line.size() > 160)
        return false;

    static const QRegularExpression promptShape(
        R"(^\s*\([^()\r\n]{1,60}\)(?:\s*[*^~]?\s*[\[(][^\[\]()\r\n]{0,60}[\])])*\s*[#>]$)");
    return promptShape.match(line).hasMatch();
}

// AOS can redraw the final # at the terminal margin, leaving "# #" in
// the SSH stream. Keep the node separate from any quoted profile name.
struct TowersPrompt {
    QString node;
    bool pending = false;
};

TowersPrompt parseTowersPrompt(const QString &reply)
{
    bool hasContent=false;
    const QString line=controllerTailLine(reply,&hasContent);
    if (!hasContent || line.size()>256) return {};
    static const QRegularExpression shape(
        R"rx(^\s*\([^()\r\n]{1,60}\)\s*([*^~]{0,3})\s*\[([^\[\]\r\n]{1,60})\]\s*)rx"
        R"rx((?:\((?:[^()"\r\n]|"[^"\r\n]*")+\)\s*)?#(?:[ \t\x08]*#)?[ \t\x08]*$)rx");
    const auto match=shape.match(line);
    if (!match.hasMatch()) return {};
    return {match.captured(2),match.captured(1).contains('^')};
}

bool towersPromptMatches(const QString &reply,const QString &node)
{
    const auto prompt=parseTowersPrompt(reply);
    return !prompt.node.isEmpty() && prompt.node==node.section('/',-1);
}

// True when the buffer ends with a yes/no confirmation question. Used only for
// commands whose very next script line answers the question (a bare "y"), so a
// detected question means "the controller is ready for the answer".
bool tailLooksLikeConfirmationQuestion(const QString& buffer)
{
    bool hasPrecedingContent = false;
    const QString line = controllerTailLine(buffer, &hasPrecedingContent);
    if (!hasPrecedingContent || line.isEmpty() || line.size() > 300)
        return false;

    static const QRegularExpression questionShape(
        R"((?:\(\s*y\s*/\s*n\s*\)|\(\s*yes\s*/\s*no\s*\))\s*[:?]?\s*$)",
        QRegularExpression::CaseInsensitiveOption);
    return questionShape.match(line).hasMatch();
}

bool isScriptComment(const QString& rawLine)
{
    const QString line = rawLine.trimmed();
    return line.isEmpty() || line.startsWith('!');
}

// Decides how a given script line is allowed to complete early.
CommandCompletionSignal completionSignalForCommand(const QString& rawLine,
    const QString& previousRawLine,
    const QString& nextRawLine)
{
    // Commands that git history explicitly gave a longer wait ("configuration
    // commit", "write memory", "save config", "copy running-config
    // startup-config", and the "y" that confirms a save) keep the old
    // quiet-window behaviour verbatim. These are the commands where the
    // controller can go silent mid-work and where a stale prompt would be the
    // most dangerous thing to advance on.
    if (commandMaxWaitMs(rawLine, previousRawLine) > kDefaultCommandMaxWaitMs)
        return CommandCompletionSignal::QuietOnly;

    // If the next script line answers a confirmation question, then what this
    // command produces is a question, not a prompt. Watch for the question
    // instead; anything else falls back to the quiet window.
    const QString nextLine = nextRawLine.trimmed().toLower();
    if (nextLine == "y" || nextLine == "yes" || nextLine == "n" || nextLine == "no")
        return CommandCompletionSignal::Question;

    return CommandCompletionSignal::Prompt;
}

bool commandCanFinishAfterQuiet(CommandCompletionSignal signal,const QString &response)
{
    return signal!=CommandCompletionSignal::RequiredPrompt || !parseTowersPrompt(response).node.isEmpty();
}

// Drop-in replacement for waitForShellQuiet() that additionally captures the
// individual command's response and can finish early on a prompt/question.
// With CommandCompletionSignal::QuietOnly it is behaviourally identical to
// waitForShellQuiet(), including the false-on-timeout return value that both
// deploy loops turn into the existing WARNING message.
bool waitForCommandCompletion(ssh_channel channel,
    char* readBuf,
    int readBufSize,
    int quietWindowMs,
    int maxWaitMs,
    CommandCompletionSignal signal,
    QString* commandOutput,
    QString* transcript = nullptr,
    std::function<void(const QString&)> onChunk = {})
{
    QString localOutput;
    QString* response = commandOutput ? commandOutput : &localOutput;

    QElapsedTimer totalTimer;
    QElapsedTimer quietTimer;
    totalTimer.start();
    quietTimer.start();

    while (totalTimer.elapsed() < maxWaitMs) {
        QString chunk;
        const bool receivedData = readNonBlockingShell(channel, readBuf, readBufSize, &chunk, onChunk);
        if (!chunk.isEmpty()) {
            response->append(chunk);
            if (transcript)
                transcript->append(chunk);
        }

        if (receivedData) {
            switch (signal) {
            case CommandCompletionSignal::RequiredPrompt:
            case CommandCompletionSignal::Prompt:
                if (tailLooksLikeControllerPrompt(*response))
                    return true;
                break;
            case CommandCompletionSignal::Question:
                if (tailLooksLikeConfirmationQuestion(*response))
                    return true;
                break;
            case CommandCompletionSignal::QuietOnly:
                break;
            }
            quietTimer.restart();
        }
        else {
            // Use the same quiet window as Wynn & Encore. On Towers the final
            // redraw must still be a complete prompt with an explicit node.
            if (quietTimer.elapsed() >= quietWindowMs && commandCanFinishAfterQuiet(signal,*response))
                return true;
            QThread::msleep(kCiscoReadPollMs);
        }
    }

    return false;
}

// ====================================================
// PER-COMMAND ERROR DETECTION
// ====================================================
//
// Extend these lists as new controller wording shows up. Matching is
// case-insensitive substring matching against the command's own response, with
// the echoed command line skipped so an unlucky SSID can never trip a match.

const QStringList& arubaErrorPatterns()
{
    static const QStringList patterns = {
        "invalid input detected",
        "permission denied",
        "command authorization failed",
        "not authorized",
        "command not allowed",
        "does not exist",
        "cannot be found",
        "invalid command",
        "% invalid input",
        "% parse error",
        "% unrecognized command",
        "% incomplete command",
        "% access denied",
        "error:",
    };
    return patterns;
}

const QStringList& ciscoErrorPatterns()
{
    static const QStringList patterns = {
        "incorrect usage",
        // A WLC rejects a mistyped command with "Incorrect input! Use '?' for
        // help." Without this the summary reports "no errors" for a deployment
        // where a command never ran, which is the one failure mode this whole
        // feature exists to prevent.
        "incorrect input",
        "request failed",
        "error!!",
        "invalid ",
        "already in use",
    };
    return patterns;
}

// Returns the first response line that matches a vendor error pattern, or an
// empty string when the response looks clean.
QString findCommandErrorLine(const QString& command, const QString& response, bool isCiscoMode)
{
    if (response.trimmed().isEmpty())
        return QString();

    const QStringList& patterns = isCiscoMode ? ciscoErrorPatterns() : arubaErrorPatterns();
    const QString normalizedCommand = command.trimmed();

    QString cleaned = response;
    static const QRegularExpression ansiEscape(R"(\x1B\[[0-9;?]*[A-Za-z])");
    cleaned.remove(ansiEscape);
    cleaned = stripCiscoPagerTokens(cleaned);
    cleaned.replace("\r\n", "\n");
    cleaned.replace('\r', '\n');

    const QStringList responseLines = cleaned.split('\n');
    for (const QString& rawResponseLine : responseLines) {
        const QString line = rawResponseLine.trimmed();
        if (line.isEmpty())
            continue;

        // Skip the shell echo of the command we just sent.
        if (line == normalizedCommand)
            continue;

        // The echo often arrives with the previous command's prompt still glued
        // to the front of it ("(Cisco Controller) >config wlan create ..."),
        // which is still an echo and not an error line. Without this an SSID or
        // company name containing "invalid", "error:" or "already in use" makes
        // a perfectly good deployment report COMMAND FAILED. The prompt-suffix
        // test keeps a genuine error line from ever being skipped here.
        if (!normalizedCommand.isEmpty() && line.endsWith(normalizedCommand)) {
            const QString echoPrefix =
                line.left(line.size() - normalizedCommand.size()).trimmed();
            if (echoPrefix.endsWith('#') || echoPrefix.endsWith('>'))
                continue;
        }

        const QString lowered = line.toLower();
        for (const QString& pattern : patterns) {
            if (lowered.contains(pattern))
                return line;
        }
    }

    return QString();
}

// Builds the end-of-deployment summary block. Success and failure are made
// deliberately different so a bad deploy cannot be mistaken for a good one at
// a glance in the log.
QStringList deploymentSummaryLines(int commandCount,
    const QList<QPair<QString, QString>>& failures,
    qint64 elapsedMs)
{
    const QString elapsed = QString::number(elapsedMs / 1000.0, 'f', 1);
    QStringList summary;
    summary << QString();

    if (failures.isEmpty()) {
        summary << ">>> ============================================================";
        summary << QString(">>> DEPLOYMENT COMPLETE - %1 commands, no errors, %2s")
                       .arg(commandCount)
                       .arg(elapsed);
        summary << ">>> ============================================================";
        return summary;
    }

    summary << ">>> !!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!";
    summary << QString(">>> DEPLOYMENT FINISHED WITH ERRORS - %1 of %2 commands failed, %3s:")
                   .arg(failures.size())
                   .arg(commandCount)
                   .arg(elapsed);
    for (const QPair<QString, QString>& failure : failures)
        summary << QString(">>>     FAILED: '%1' -> %2").arg(failure.first, failure.second);
    summary << ">>> Review the transcript above and re-check these commands on the";
    summary << ">>> controller before treating this deployment as done.";
    summary << ">>> !!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!";
    return summary;
}

// Progress markers: quiet enough not to drown the transcript, frequent enough
// to show that a long script is moving.
int progressStepForCommandCount(int commandCount)
{
    return qMax(10, commandCount / 10);
}

// ACS_Office is shared and must already exist, even though it has the custom prefix.
const QString kOfficeGroup = QStringLiteral("ACS_Office");

bool existingTowersDestination(const QString &name) {
    static const QRegularExpression digi(R"(^DigiValet-Villa-RM-[0-9]{3,5}\z)");
    return name==kOfficeGroup || name=="Fairway-Villa-Wireless" || digi.match(name).hasMatch();
}

#ifdef ACS_ROOM_WORKFLOW
const QStringList& kTowersRoles = Rooms::roles();
#else
const QStringList kTowersRoles{"10Mbps-Per-User","25Mbps-Per-User","50Mbps-Per-User","100Mbps-Per-User"};
enum TowersOperation { NewWlan, LinkWlan, GroupOnly };

bool customDestination(const QString &name) {
    static const QRegularExpression acs(R"(^ACS_[A-Za-z0-9][A-Za-z0-9_-]{0,26}\z)");
    return acs.match(name).hasMatch() && name.compare(kOfficeGroup,Qt::CaseInsensitive)!=0
        && !name.contains("DigiValet",Qt::CaseInsensitive);
}

bool allowedTowersGroup(const QString &name,const ApGroupData &data) {
    if (customDestination(name)) return true;
    if (!existingTowersDestination(name)) return false;
    for (const auto &category:data.towersCategories)
        if (category.second.contains(name)) return true;
    return false;
}

#endif

// Role names on Stations are case-sensitive. Its existing 10 Mbps role
// uses a lowercase m, unlike the similarly named role on Towers.
const QStringList kStationsRoles{"50Mbps-Per-User", "10mbps-Per-User"};

QComboBox* createStationsRolePicker(QWidget* parent)
{
    auto* picker = new QComboBox(parent);
    picker->setObjectName("stationsRole");
    picker->setAccessibleName("Stations Casinos role");
    picker->addItems(kStationsRoles);
    return picker;
}

QComboBox* createTowersRolePicker(QWidget* parent)
{
    auto* picker = new QComboBox(parent);
    picker->setObjectName("towersRole");
    picker->setAccessibleName("Wynn Towers role");
    picker->addItems(kTowersRoles);
    picker->setCurrentText("50Mbps-Per-User");
    return picker;
}

const QString towersConfigNode = QStringLiteral("/md/WYNN-ENCORE");

QString siteDisplayName(int site)
{
    switch (site) {
    case WynnEncore: return QStringLiteral("Wynn & Encore");
    case Stations: return QStringLiteral("Stations Casinos");
    case WynnTowers: return QStringLiteral("Wynn Towers");
    default: return {};
    }
}

// Two controllers can use the same node path, and different sites can share
// a Conductor. Verify both the target stamps and the actual node commands.
bool matchesArubaTarget(const QString& script, int site, const ApGroupData& data)
{
    const auto target = data.target(site);
    if (target.ip.isEmpty() || target.path.isEmpty() || script.startsWith("! ERROR:"))
        return false;

    if (site == WynnTowers && (target.path!=towersConfigNode
        || !script.contains("\n! CONFIG NODE: "+towersConfigNode+"\n")))
        return false;
    static const QRegularExpression nodeCommand(
        R"(^(?:cd|change-config-node)\s+(.+)$)", QRegularExpression::CaseInsensitiveOption);
    bool hasNode = false;
    bool hasController = false;
    bool hasSite = false;
    for (const auto& raw : script.split('\n')) {
        const QString line = raw.trimmed();
        const auto node = nodeCommand.match(line);
        if (node.hasMatch()) {
            if (site==WynnTowers && (hasNode || line!="cd "+towersConfigNode))
                return false;
            if (node.captured(1).compare(target.path, Qt::CaseInsensitive) != 0)
                return false;
            hasNode = true;
        } else if (line.startsWith("! TARGET CONTROLLER:", Qt::CaseInsensitive)) {
            if (line.section(':', 1).trimmed().compare(target.ip, Qt::CaseInsensitive) != 0)
                return false;
            hasController = true;
        } else if (line.startsWith("! TARGET SITE:", Qt::CaseInsensitive)) {
            if (line.section(':', 1).trimmed() != siteDisplayName(site))
                return false;
            hasSite = true;
        }
    }
    const bool needsStamps = site == WynnTowers
        || target.path.compare(data.towers.path, Qt::CaseInsensitive) == 0;
    return hasNode && (!needsStamps || (hasSite && hasController));
}

QString nodeCommandForSite(int site, const QString& path)
{
    return (site == Stations ? "change-config-node " : "cd ") + path;
}

QList<Statistics::Target> statisticsTargets(const ApGroupData &data)
{
    QList<Statistics::Target> targets;
    for (int site:{WynnEncore,Stations,WynnTowers}) {
        const auto deployment=data.target(site);
        targets.append({siteDisplayName(site)+"  ·  Aruba",deployment.ip,false,
                        nodeCommandForSite(site,deployment.path),site==Stations});
    }
    targets.append({"Wynn  ·  Cisco",data.ciscoControllerIp,true,{}});
    return targets;
}

Statistics::Snapshot collectStatistics(const Statistics::Target &target,
        const std::function<bool(const QString &,QString *)> &response)
{
    Statistics::Snapshot result;
    const auto commands=Statistics::commands(target);
    if (commands.isEmpty()) {
        result.error="Invalid statistics node. Check the deployment path for "+target.name+".";
        return result;
    }
    QStringList replies;
    for (const auto &command:commands) {
        QString text;
        const bool ok=response(command,&text);
        // A refused summary with a complete prompt need not hide the other
        // summary. A dropped SSH session or incomplete response still stops us.
        if (!ok && (target.cisco || replies.size()<2 || text.isEmpty())) {
            result.error="No complete response to "+command+". Check the connection and command access.";
            return result;
        }
        // Only paging setup precedes node selection. Check the selection
        // and both data replies before accepting any counts.
        if (!target.cisco && !replies.isEmpty() && !towersPromptMatches(text,target.nodePath())) {
            result.error="Couldn’t verify "+target.nodePath()+" after "+command+". Statistics stopped.";
            return result;
        }
        replies.append(ok ? text : QString());
    }
    result=Statistics::parse(target.cisco,replies);
    if (target.cisco || result.hasAPs()) return result;

    // Ask for counts only, on the same verified node. Do not fetch AP
    // identities or infer a total by adding the APs on overlapping SSIDs.
    const QStringList counts={"show ap database status up | include Total",
                              "show ap database status down | include Total",
                              "show ap database | include Total"};
    QList<int> totals;
    for (const auto &command:counts) {
        QString text;
        const bool ok=response(command,&text);
        if (text.isEmpty()) break;
        if (!towersPromptMatches(text,target.nodePath())) {
            result={};
            result.error="Couldn’t verify "+target.nodePath()+" during the AP count. Statistics stopped.";
            return result;
        }
        if (!ok) break;
        const int n=Statistics::databaseTotal(text);
        if (n<0) break;
        totals.append(n);
    }
    if (totals.size()==3 && totals[0]+totals[1]==totals[2]) {
        result.online=totals[0];
        result.offline=totals[1];
        result.error.clear();
    } else if (!result.hasNetworks()) {
        result.error="No verified AP or SSID totals at "+target.nodePath()+
                     ". Check access to show ap database and show ap essid on this node.";
    }
    return result;
}
}

QList<int> extractCiscoUsedWlanIds(const QString& rawSummary) {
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

int findLowestAvailableCiscoWlanId(const QList<int>& usedIds, int minimumExclusive = 60) {
    const QSet<int> usedIdSet(usedIds.begin(), usedIds.end());
    for (int candidate = minimumExclusive + 1; candidate <= 512; ++candidate) {
        if (!usedIdSet.contains(candidate))
            return candidate;
    }

    return -1;
}

int extractSuggestedCiscoWlanId(const QString& summarizedOutput) {
    QRegularExpression suggestedRegex(R"((?im)^Lowest available ID above 60:\s*(\d+)\s*$)");
    const QRegularExpressionMatch match = suggestedRegex.match(summarizedOutput);
    if (!match.hasMatch())
        return -1;

    bool ok = false;
    const int suggestedId = match.captured(1).toInt(&ok);
    return ok ? suggestedId : -1;
}

QString sanitizeCiscoWlanSummaryTranscript(const QString& rawSummary) {
    const QString normalized = rawSummary;
    const QStringList lines = normalized.split(QRegularExpression(R"(\r?\n)"));
    QStringList cleanedLines;

    const QList<QRegularExpression> skipPatterns = {
        QRegularExpression(R"(^\s*$)"),
        QRegularExpression(R"(^\s*config paging disable\s*$)", QRegularExpression::CaseInsensitiveOption),
        QRegularExpression(R"(^\s*show wlan summary\s*$)", QRegularExpression::CaseInsensitiveOption),
        QRegularExpression(R"(^\s*[-\w().:@/]+\s*[>#]\s*$)"),
        QRegularExpression(R"(^\s*[-\w().:@/]+\s*[>#]\s*(config paging disable|show wlan summary)\s*$)", QRegularExpression::CaseInsensitiveOption),
        QRegularExpression(R"(^\s*--more--(?:\s+or\s+\(q\)uit)?\s*$)", QRegularExpression::CaseInsensitiveOption),
        QRegularExpression(R"(^\s*\(q\)uit\s*$)", QRegularExpression::CaseInsensitiveOption)
    };

    for (const QString& line : lines) {
        const QString trimmed = line.trimmed();
        bool skip = false;
        for (const QRegularExpression& pattern : skipPatterns) {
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

QString summarizeCiscoWlanIds(const QString& rawSummary) {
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
    report << "Used IDs: " + (usedIdStrings.isEmpty() ? QString("<none detected>") : usedIdStrings.join(", "));
    report << "Lowest available ID above 60: " + (suggestedId > 0 ? QString::number(suggestedId) : QString("<none detected>"));
    report << "Next available IDs: " + (nextAvailable.isEmpty() ? QString("<none detected>") : nextAvailable.join(", "));
    report << "";
    report << "Raw controller output:";
    report << (cleanedSummary.isEmpty() ? QString("<no WLAN summary returned>") : cleanedSummary);
    return report.join("\n");
}

// ====================================================
// SYNTAX HIGHLIGHTER
// ====================================================

ArubaHighlighter::ArubaHighlighter(QTextDocument* parent) : QSyntaxHighlighter(parent) {
    keywordFormat.setForeground(QColor("#acdfff"));
    keywordFormat.setFontWeight(QFont::Bold);
    stringFormat.setForeground(QColor("#aedbc7"));
    commentFormat.setForeground(QColor("#bcbec4"));
}

void ArubaHighlighter::highlightBlock(const QString& text) {
    if (document()->property("preview").toBool()) {
        const int tab = text.indexOf('\t');
        if (tab > 0) {
            setFormat(0, tab, commentFormat);
            if (text.startsWith("SSID\t"))
                setFormat(tab + 1, text.size() - tab - 1, keywordFormat);
        } else if (text.startsWith("AP groups")) {
            QTextCharFormat heading;
            heading.setFontWeight(QFont::DemiBold);
            setFormat(0, text.size(), heading);
        }
        return;
    }
    if (text.startsWith("! ERROR:")) {
        setFormat(0, text.size(), QColor("#ffb6ae"));
        return;
    }
    QRegularExpression stringRegex("\".*?\"");
    QRegularExpressionMatchIterator i = stringRegex.globalMatch(text);
    while (i.hasNext()) {
        QRegularExpressionMatch match = i.next();
        setFormat(match.capturedStart(), match.capturedLength(), stringFormat);
    }

    static const QStringList keywords = {
        "aaa", "authentication", "profile", "wlan", "ssid-profile",
        "virtual-ap", "ap-group", "vlan", "opmode", "configuration",
        "write", "memory", "change-config-node", "configure", "terminal", "no", "end"
    };
    for (const QString& kw : keywords) {
        QRegularExpression kwRegex("\\b" + kw + "\\b");
        QRegularExpressionMatchIterator j = kwRegex.globalMatch(text);
        while (j.hasNext()) {
            QRegularExpressionMatch match = j.next();
            setFormat(match.capturedStart(), match.capturedLength(), keywordFormat);
        }
    }

    if (text.startsWith("!")) {
        setFormat(0, text.length(), commentFormat);
    }
}

// ====================================================
// SHARED CONFIG BUILDER (FIX: single source of truth)
// ====================================================

// FIX (C++ Code): This free function replaces the duplicated config-generation
// blocks that previously existed independently in buildConfigScript() and
// WizardPage5::initializePage(). Both now call this function.
static bool safeCliValue(const QString &value) {
    static const QRegularExpression unsafe(R"(["\\\x00-\x1f\x7f-\x9f\x{2028}\x{2029}])");
    return !value.contains(unsafe);
}

static bool validGroupList(const QStringList &groups) {
    return std::all_of(groups.begin(),groups.end(),[](const QString &g) {
        return !g.trimmed().isEmpty() && safeCliValue(g);
    });
}

static bool numberInRange(const QString &value,int max) {
    static const QRegularExpression number(R"(^[0-9]{1,4}\z)");
    return number.match(value).hasMatch() && value.toInt()>0 && value.toInt()<=max;
}

static bool validPassphrase(const QString &psk) {
    static const QRegularExpression printable(R"(^[ -~]{8,63}\z)");
    return printable.match(psk).hasMatch() && safeCliValue(psk);
}

#ifdef ACS_ROOM_TESTING
Rooms::RoomPrompt Rooms::roomPrompt(const QString &tail,bool opening)
{
    // The initial greeting is the only response without a preceding command.
    const auto prompt=parseTowersPrompt(opening ? "login\n"+tail : tail);
    return {prompt.node,prompt.pending};
}
#endif

QString buildArubaConfig(const QString& ssid,
    const QString& vlan,
    const QString& auth,
    const QString& psk,
    const QString& role,
    bool           hideSsid,
    bool           splashPage,
    int            siteIdx,
    const QStringList& groups,
    const ApGroupData& apData,
    const QString& internalName)
{
    const QString profile=internalName.isEmpty()?ssid:internalName;
    const auto target = apData.target(siteIdx);
    if (ssid.trimmed().isEmpty() || ssid.toUtf8().size()>32 || !safeCliValue(ssid)
        || !safeCliValue(profile) || !safeCliValue(role) || !safeCliValue(target.role)
        || !validGroupList(groups) || !safeCliValue(target.path))
        return "! ERROR: Check the SSID (1-32 bytes), role and group names. Quotes, backslashes and control characters are not allowed.";
    if (!vlan.isEmpty() && !numberInRange(vlan,4094))
        return "! ERROR: Enter VLAN 1-4094 or leave it blank.";
#ifdef ACS_ROOM_WORKFLOW
    if (siteIdx==WynnTowers && internalName.isEmpty())
        return "! ERROR: Use Room WiFi for a reviewed Towers change.";
#else
    if (siteIdx==WynnTowers) {
        if (target.path!=towersConfigNode)
            return "! ERROR: Verify the Towers configuration node.";
        // Towers creation goes through the reviewed form. Only AP groups get an automatic prefix.
        if (internalName!=ssid)
            return "! ERROR: Use the SSID as the profile name in the Towers form.";
        for (const auto &g:groups)
            if (!allowedTowersGroup(g,apData))
                return "! ERROR: Towers only supports custom ACS groups and the listed existing groups.";
    }
#endif
    if (!splashPage && auth!="Open" && auth!="WPA2-PSK")
        return "! ERROR: Unknown security mode.";
    if (!splashPage && auth=="WPA2-PSK" && !validPassphrase(psk))
        return "! ERROR: Enter 8-63 printable ASCII characters without double quotes or backslashes.";
    if (target.ip.isEmpty() || target.path.isEmpty())
        return "! ERROR: This Aruba site is not configured.";
#ifdef ACS_ROOM_WORKFLOW
    if (siteIdx == WynnTowers && groups.isEmpty())
        return "! ERROR: Select at least one Wynn Towers AP group.";
#endif
    const QString htProfile = profile;
    const QString effectiveRole = role.trimmed().isEmpty() ? target.role : role.trimmed();
    if (siteIdx == Stations && !kStationsRoles.contains(effectiveRole))
        return "! ERROR: Select a valid Stations Casinos role.";
    if (siteIdx == WynnTowers && !kTowersRoles.contains(effectiveRole))
        return "! ERROR: Select a valid Wynn Towers role.";
    const QString effectiveAuth = splashPage ? "Open" : auth;


    QStringList config;
    config << "! ==========================================";
    // The site, its controller and its config node are stamped into the header so
    // the script says out loud which property it belongs to - the AP groups below
    // are only meaningful on that one controller.
    config << "! TARGET SITE: " + siteDisplayName(siteIdx);
    config << "! TARGET CONTROLLER: " + target.ip;
    config << "! CONFIG NODE: " + target.path;
    config << "! TARGET SSID: " + ssid;
#ifndef ACS_ROOM_WORKFLOW
    if (siteIdx==WynnTowers) {
        config << "! NEW WLAN PROFILE: " + profile
               << "! Confirm the profile name is unused before applying.";
        if (groups.isEmpty()) config << "! Unassigned WLAN. No AP group will broadcast it.";
    }
#endif
    config << "! TARGET AP GROUPS (" + QString::number(groups.size()) + " Total):";
    for (const QString& g : groups) config << "!   - " + g;
    config << "! ==========================================\n";

    config << nodeCommandForSite(siteIdx, target.path);
    config << "configure terminal";

    config << "aaa authentication dot1x \"" + profile + "\"" << "!";
    config << "aaa profile \"" + profile + "\""
        << "  authentication-dot1x \"" + profile + "\""
        << "  initial-role \"" + effectiveRole + "\""
        << "  enforce-dhcp" << "!";

    config << "wlan ht-ssid-profile \"" + htProfile + "\""
        << "  no 80mhz-enable"
        << "  no 40mhz-enable" << "!";

    config << "wlan ssid-profile \"" + profile + "\""
        << "  essid \"" + ssid + "\"";

    if (hideSsid)
        config << "  hide-ssid";

    if (effectiveAuth == "WPA2-PSK")
        config << "  wpa-passphrase \"" + psk + "\""
        << "  opmode wpa2-psk-aes";
    else
        config << "  opmode opensystem";

    config << "  opmode-transition"
        << "  dot11r-profile \"default\""
        << "  dtim-period 1"
        << "  no qbss-load-enable"
        << "  advertise-location"
        << "  advertise-ap-name"
        << "  g-tx-rates 24 36 48 54"
        << "  a-tx-rates 24 36 48 54"
        << "  g-basic-rates 24"
        << "  a-basic-rates 24"
        << "  a-beacon-rate 24"
        << "  g-beacon-rate 24"
        << "  Max-clients 250"
        << "  local-probe-req-thresh 6"
        << "  ht-ssid-profile \"" + htProfile + "\"" << "!";

    config << "wlan virtual-ap \"" + profile + "\""
        << "  aaa-profile \"" + profile + "\""
        << "  dot11k-profile \"default\"";

    if (!vlan.isEmpty()) config << "  vlan " + vlan;

    config << "  forward-mode " + target.forwardMode;

    config << "  band-steering"
        << "  broadcast-filter all"
        << "  ssid-profile \"" + profile + "\"" << "!";

    for (const QString& g : groups) {
        config << "ap-group \"" + g + "\"" << "  virtual-ap \"" + profile + "\"" << "!";
    }

    config << "end";
    // "configuration commit" is not a valid command on these AOS 8 nodes - every
    // controller answered it with "% Invalid input", so it applied nothing and
    // only ever produced a false failure in the deployment summary. Changes apply
    // at the node as they are made; "write memory" is what persists them.
    config << "write memory";

    return config.join("\n");
}

QString buildCiscoWlanConfig(const QString& ssid,
    const QString& vlan,
    const QString& psk,
    const QString& wlanId,
    const QString& companyName,
    const QString& removalDate,
    const QString& maxClients,
    CiscoWlanSecurity security,
    const QStringList& groups)
{
    if (ssid.trimmed().isEmpty())
        return "! ERROR: Please enter a Broadcast SSID.";

    if (groups.isEmpty())
        return "! ERROR: Select at least one Wynn AP group for the Cisco generator.";

    if (companyName.trimmed().isEmpty())
        return "! ERROR: Please enter a Company Name.";

    if (removalDate.trimmed().isEmpty())
        return "! ERROR: Please enter a Removal Date.";

    if (wlanId.trimmed().isEmpty())
        return "! ERROR: Please enter a WLAN ID.";

    if (maxClients.trimmed().isEmpty())
        return "! ERROR: Please enter Max Clients.";

    if (vlan.trimmed().isEmpty())
        return "! ERROR: Please select a VLAN or interface.";


    if (!numberInRange(wlanId.trimmed(),512) || !numberInRange(maxClients.trimmed(),5000))
        return "! ERROR: WLAN ID must be 1-512 and max clients 1-5000.";
    const auto date=QDate::fromString(removalDate.trimmed(),"MM/dd/yyyy");
    if (!date.isValid() || date<QDate::currentDate())
        return "! ERROR: Enter a valid removal date today or later (MM/DD/YYYY).";
    if (!validGroupList(groups) || !safeCliValue(ssid) || ssid.toUtf8().size()>32 ||
        !safeCliValue(companyName) || !safeCliValue(vlan) ||
        (security==CiscoWlanSecurity::Wpa2Psk && !validPassphrase(psk)))
        return "! ERROR: Check SSID length, passphrase and command characters.";
    if (!QRegularExpression(R"(^[A-Za-z0-9_.:-]+\z)").match(resolveCiscoInterfaceName(vlan)).hasMatch()
        || (vlan.trimmed().contains(QRegularExpression("^[0-9]+$")) && !numberInRange(vlan.trimmed(),4094)))
        return "! ERROR: Select a valid interface or enter VLAN 1-4094.";
    const QString trimmedWlanId = wlanId.trimmed();
    const QString profileLabel = companyName.trimmed() + " " + removalDate.trimmed();
    const QString interfaceName = resolveCiscoInterfaceName(vlan);

    QStringList config;
    config << "! ==========================================";
    config << "! CISCO WYNN WLAN TEMPLATE";
    config << "! Review the company/date label, interface/VLAN, and selected AP groups before deployment.";
    config << "! TARGET AP GROUPS (" + QString::number(groups.size()) + " Total):";
    for (const QString& group : groups)
        config << "!   - " + group;
    config << "! ==========================================";
    config << "";
    config << "config wlan create " + trimmedWlanId + " \"" + profileLabel + "\" \"" + ssid + "\"";
    config << "config wlan interface " + trimmedWlanId + " \"" + interfaceName + "\"";
    config << "config wlan max-associated-clients " + maxClients.trimmed() + " " + trimmedWlanId;
    config << "config wlan exclusionlist " + trimmedWlanId + " disabled";
    if (security != CiscoWlanSecurity::Wpa2Psk) {
        config << "config wlan security wpa disable " + trimmedWlanId;
        config << "config wlan security wpa akm 802.1x disable " + trimmedWlanId;
        config << "config wlan security wpa akm psk disable " + trimmedWlanId;
        config << "config wlan security wpa akm ft psk disable " + trimmedWlanId;
    } else {
        config << "config wlan security ft enable " + trimmedWlanId;
        config << "y";
        config << "config wlan security ft over-the-ds disable " + trimmedWlanId;
        config << "config wlan security wpa wpa2 ciphers aes enable " + trimmedWlanId;
        config << "config wlan security wpa akm 802.1x disable " + trimmedWlanId;
        config << "config wlan security wpa akm ft 802.1x disable " + trimmedWlanId;
        config << "config wlan security wpa akm psk enable " + trimmedWlanId;
        config << "config wlan security wpa akm ft psk enable " + trimmedWlanId;
        config << "config wlan security wpa akm psk set-key ascii \"" + psk + "\" " + trimmedWlanId;
    }
    const QString redirect = security == CiscoWlanSecurity::SplashPage ? "enable" : "disable";
    config << "config wlan security splash-page-web-redir " + redirect + " " + trimmedWlanId;
    config << "config wlan band-select allow enable " + trimmedWlanId;
    config << "y";
    config << "config wlan assisted-roaming neighbor-list enable " + trimmedWlanId;
    config << "config wlan ccx aironetieSupport disable " + trimmedWlanId;
    config << "config wlan override-rate-limit " + trimmedWlanId + " average-data-rate per-client downstream 51000";
    config << "config wlan override-rate-limit " + trimmedWlanId + " average-data-rate per-client upstream 51000";
    config << "config wlan override-rate-limit " + trimmedWlanId + " average-realtime-rate per-client downstream 51000";
    config << "config wlan override-rate-limit " + trimmedWlanId + " average-realtime-rate per-client upstream 51000";
    config << "config wlan override-rate-limit " + trimmedWlanId + " burst-data-rate per-client downstream 52000";
    config << "config wlan override-rate-limit " + trimmedWlanId + " burst-data-rate per-client upstream 52000";
    config << "config wlan override-rate-limit " + trimmedWlanId + " burst-realtime-rate per-client downstream 52000";
    config << "config wlan override-rate-limit " + trimmedWlanId + " burst-realtime-rate per-client upstream 52000";
    config << "config wlan enable " + trimmedWlanId;
    config << "save config";
    config << "y";

    for (const QString& group : groups)
        config << "config wlan apgroup interface-mapping add " + group + " " + trimmedWlanId + " \"" + interfaceName + "\"";

    config << "save config";
    config << "y";

    return config.join("\n");
}

// ====================================================
// NAME MASKING HELPER
// ====================================================

// FIX (C++ Code): Replaced 14 chained replace() calls with a static QMap.
// Adding or editing a mapping is now one line instead of a hunt-and-paste.
QString getCleanName(const QString& raw) {
    if (raw==kOfficeGroup) return raw;
    static const QList<QPair<QString, QString>> replacements = {
        {"ACS-RR-Office",                  "ACS Office"},
        {"ACS_GVR_Office",                 "ACS Office"},
        {"WYNN|ENCORE-THEATRE|LOBBY",      "Theater Lobby"},
        {"WYNN|ENCORE-THEATRE",            "Theater"},
        {".Boulder-Convention",            "Boulder Conv"},
        {".FiestaHenderson-Convention",    "Fiesta Henderson Conv"},
        {".Palace-Convention",             "Palace Conv"},
        {".SantaFe-Convention",            "Santa Fe Conv"},
        {".Sunset-Convention",             "Sunset Conv"},
        {".Texas-Convention",              "Texas Conv"},
        {"RedRock",                        "Red Rock"},
        {"RR-",                            ""},
        {"RR_",                            ""},
        {"GVR-",                           ""},
        {"DUR-",                           ""},
        {"_",                              " "},
    };

    QString clean = raw;
    for (const auto& pair : replacements)
        clean.replace(pair.first, pair.second);
    return clean;
}

QStringList defaultCiscoInterfaceList() {
    return {
        "wynn-acs-1",
        "wynn-acs-2",
        "wynn-acs-3",
        "wynn-acs-4",
        "wynn-acs-5",
        "wynn-acs-6",
        "convention_vl321_public",
        "convention_vl322_public",
        "convention_vl323_public",
        "convention_vl325_public",
        "convention_vl326_public",
        "convention_vl327_public",
        "convention_vl328_public",
        "convention_vl350_private",
        "convention_vl351_private",
        "convention_vl352_private",
        "convention_vl353_private",
        "convention_vl354_private",
        "convention_vl355_private",
        "convention_vl356_private",
        "convention_vl357_private",
        "convention_vl358_private",
        "convention_vl359_private",
        "convention_vl360_private",
        "dry650",
        "dry651",
        "dry652",
        "dry653",
        "dry654",
        "dry655",
        "dry656",
        "dry657",
        "dry658",
        "dry659",
        "dry660",
        "wynn_convention_wireless",
        "encore_convention_wireless",
        "encore_wired"
    };
}

QString resolveCiscoInterfaceName(const QString& selection) {
    const QString trimmed = selection.trimmed();
    if (trimmed.isEmpty())
        return QString();

    const int separatorIndex = trimmed.indexOf(" - ");
    if (separatorIndex > 0)
        return trimmed.mid(separatorIndex + 3).trimmed();

    bool isNumeric = false;
    const int vlan = trimmed.toInt(&isNumeric);
    if (isNumeric)
        return QString("convention_vl%1_private").arg(vlan);

    return trimmed;
}

QString formatCiscoInterfaceLabel(const QString& interfaceName) {
    const QString trimmed = interfaceName.trimmed();
    if (trimmed.isEmpty())
        return QString();

    QRegularExpression conventionRegex("^convention_vl(\\d+)_(public|private)$");
    QRegularExpressionMatch conventionMatch = conventionRegex.match(trimmed);
    if (conventionMatch.hasMatch())
        return conventionMatch.captured(1) + " - " + trimmed;

    QRegularExpression dryRegex("^dry(\\d+)$");
    QRegularExpressionMatch dryMatch = dryRegex.match(trimmed);
    if (dryMatch.hasMatch())
        return dryMatch.captured(1) + " - " + trimmed;

    QRegularExpression acsRegex("^wynn-acs-(\\d+)$");
    QRegularExpressionMatch acsMatch = acsRegex.match(trimmed);
    if (acsMatch.hasMatch()) {
        bool ok = false;
        const int suffix = acsMatch.captured(1).toInt(&ok);
        if (ok)
            return QString::number(311 + suffix) + " - " + trimmed;
    }

    if (trimmed.compare("wynn_convention_wireless", Qt::CaseInsensitive) == 0)
        return "Wynn-Convention - " + trimmed;

    if (trimmed.compare("encore_convention_wireless", Qt::CaseInsensitive) == 0)
        return "Encore-Convention - " + trimmed;

    if (trimmed.compare("encore_wired", Qt::CaseInsensitive) == 0)
        return "encore_wired - " + trimmed;

    return trimmed;
}

QStringList ciscoWizardMiscGroups() {
    return {
        "C4",
        "B10AP",
        "Catering_Office",
        "Delilah",
        "Encore-Rooms-Wireless",
        "EncoreBusinessCenter",
        "Spa-Villa-Wireless",
        "Wing-Lei",
        "WYNN|ENCORE-THEATRE",
        "WYNN|ENCORE-THEATRE|LOBBY",
        "New_Wynn_BOH",
        "Pavillion/Garden",
        "Wynn-Catwalk-Wireless",
        "Wynn-Roof-Wireless",
        "WynnBusinessCenter",
        "Wynn_Convention",
        "Wynn_Expansion_test",
        "XS Encore Beachclub"
    };
}

bool ensureTrustedHost(QWidget* parent, const QString& ip, const QString& user,
    const DeploymentOptions& deployOptions, QString* errorMessage)
{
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

    QMessageBox trustPrompt(parent);
    trustPrompt.setIcon(QMessageBox::Warning);
    trustPrompt.setWindowTitle("Trust Controller Host Key");
    trustPrompt.setText(QString("Trust this %1 controller?").arg(deployOptions.useCiscoShellLogin ? "Cisco" : "Aruba"));
    trustPrompt.setInformativeText(
        QString("Controller: %1\nStatus: %2\nSHA-256 fingerprint: %3")
        .arg(ip, trustResult.stateLabel, trustResult.fingerprint));
    QPushButton* trustButton = trustPrompt.addButton("Trust", QMessageBox::AcceptRole);
    trustPrompt.addButton(QMessageBox::Cancel);
    trustPrompt.exec();

    const bool accepted = (trustPrompt.clickedButton() == trustButton);
    if (!accepted) {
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

bool fetchCiscoWlanSummaryTrusted(const QString& ip, const QString& user, const QString& pass,
    QString* output, QString* errorMessage)
{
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

    if (ssh_session_is_known_server(session)!=SSH_KNOWN_HOSTS_OK) {
        if (errorMessage) *errorMessage="Controller key mismatch. Authentication stopped.";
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
    if (!channel || ssh_channel_open_session(channel) != SSH_OK || ssh_channel_request_pty(channel) != SSH_OK || ssh_channel_request_shell(channel) != SSH_OK) {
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
            while (chunk.contains("--More--", Qt::CaseInsensitive) || chunk.contains("(q)uit", Qt::CaseInsensitive)) {
                chunk = stripCiscoPagerTokens(chunk);
                if (sendPagerContinue() == SSH_ERROR) {
                    if (errorMessage)
                        *errorMessage = "Cisco paging prompt appeared, but the app could not continue reading.";
                    cleanup();
                    return false;
                }
            }
            summaryOutput.append(chunk);
            receivedData = true;
        }

        if (receivedData) {
            quietTimer.restart();
        } else if (quietTimer.elapsed() >= 1200 && !sanitizeCiscoWlanSummaryTranscript(summaryOutput).isEmpty()) {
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

void loadWorkspaceFonts() {
    static const bool loaded = [] {
        for (const auto *face : {"SemiBold", "Bold"}) {
            const auto path = QString(":/fonts/Montserrat/Montserrat-%1.otf").arg(face);
            if (QFontDatabase::addApplicationFont(path) < 0)
                qWarning() << "Unable to load embedded heading font" << path;
        }
#ifdef ACS_BUNDLED_SATOSHI
        for (const auto* face : {"Regular", "Medium", "Bold"}) {
            const auto path = QString(":/fonts/Satoshi-%1.otf").arg(face);
            if (QFontDatabase::addApplicationFont(path) < 0)
                qWarning() << "Unable to load embedded font" << path;
        }
#endif
        QFont font("Satoshi");
        font.setPixelSize(14);
        font.setWeight(QFont::Normal);
        QApplication::setFont(font);
        return true;
    }();
    Q_UNUSED(loaded);
}

static QString buildAppStyleSheet() {
    QFile theme(":/graphite.qss");
    if (!theme.open(QIODevice::ReadOnly))
        qFatal("Missing embedded Graphite stylesheet");
    return QString::fromUtf8(theme.readAll());
}

static QFrame* sectionRule() {
    auto* rule = new QFrame;
    rule->setObjectName("sectionRule");
    rule->setFixedHeight(1);
    rule->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    return rule;
}

// ====================================================
// TREE HELPER
// ====================================================

// Keep Qt's native checkbox and keyboard handling. Only a left click that
// starts and ends on the same AP group label adds a new way to toggle it.
class ApGroupDelegate final : public QStyledItemDelegate {
    QPersistentModelIndex pressedLabel;
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    bool editorEvent(QEvent *event, QAbstractItemModel *model,
                     const QStyleOptionViewItem &option, const QModelIndex &index) override {
        const bool press = event->type() == QEvent::MouseButtonPress;
        const bool release = event->type() == QEvent::MouseButtonRelease;
        const bool sameLabel = release && pressedLabel == index;
        if (press || release || event->type() == QEvent::MouseButtonDblClick)
            pressedLabel = QModelIndex();
        if (QStyledItemDelegate::editorEvent(event, model, option, index)) return true;
        if ((!press && !sameLabel) || !index.parent().isValid() || index.column() != 0 ||
            !(index.flags() & Qt::ItemIsEnabled) || !(index.flags() & Qt::ItemIsUserCheckable) ||
            !index.data(Qt::CheckStateRole).isValid()) return false;

        const auto *mouse = static_cast<QMouseEvent*>(event);
        if (mouse->button() != Qt::LeftButton) return false;
        auto opt = option;
        initStyleOption(&opt, index);
        auto *style = opt.widget ? opt.widget->style() : QApplication::style();
        auto label = style->subElementRect(QStyle::SE_ItemViewItemText, &opt, opt.widget);
        label.setWidth(qMin(label.width(), opt.fontMetrics.horizontalAdvance(opt.text) + 6));
        if (!label.contains(mouse->position().toPoint())) return false;
        if (press) {
            pressedLabel = index;
            return false;
        }
        const auto state = index.data(Qt::CheckStateRole).toInt();
        return model->setData(index, state == Qt::Checked ? Qt::Unchecked : Qt::Checked, Qt::CheckStateRole);
    }
};

static QTreeWidget *apGroupPicker(QWidget *parent) {
    auto *tree = new QTreeWidget(parent);
    tree->setHeaderHidden(true);
    tree->setItemDelegate(new ApGroupDelegate(tree));
    return tree;
}

void addTreeCategory(QTreeWidget* tree, const QString& title,
    const QStringList& items)
{
    QTreeWidgetItem* header = new QTreeWidgetItem(tree);
    header->setText(0, title);
    header->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
    QFont font = tree->font();
    font.setWeight(QFont::DemiBold);
    header->setFont(0, font);

    for (const QString& name : items) {
        if (name.isEmpty()) continue;
        QTreeWidgetItem* item = new QTreeWidgetItem(header);
        item->setText(0, getCleanName(name));
        item->setData(0, Qt::UserRole, name);
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable | Qt::ItemIsSelectable);
        item->setCheckState(0, Qt::Unchecked);
    }
}

// ====================================================
// SSH WORKER
// ====================================================

struct SshAuthApi {
    decltype(&ssh_userauth_password) password = ssh_userauth_password;
    decltype(&ssh_userauth_kbdint) interactive = ssh_userauth_kbdint;
    decltype(&ssh_userauth_kbdint_getnprompts) count = ssh_userauth_kbdint_getnprompts;
    decltype(&ssh_userauth_kbdint_getprompt) prompt = ssh_userauth_kbdint_getprompt;
    decltype(&ssh_userauth_kbdint_setanswer) answer = ssh_userauth_kbdint_setanswer;
    decltype(&ssh_userauth_list) methods = ssh_userauth_list;
};

// Check libssh's effective options after ssh_connect processes local SSH config.
// Host-key trust is checked separately before either authentication method runs.
static QString controllerLoginMismatch(ssh_session session, const QString &host, const QString &user) {
    auto matches = [session](ssh_options_e option, const QString &expected) {
        char *value = nullptr;
        const bool ok = ssh_options_get(session, option, &value) == SSH_OK
            && value && !expected.isEmpty() && expected.toUtf8() == QByteArray(value);
        if (value) ssh_string_free_char(value);
        return ok;
    };
    unsigned int port = 0;
    if (!matches(SSH_OPTIONS_HOST, host) || ssh_options_get_port(session, &port) != SSH_OK || port != 22)
        return "SSH could not confirm the selected controller and port 22. No password was sent.";
    if (!matches(SSH_OPTIONS_USER, user))
        return "SSH could not confirm the username entered on the form. No password was sent.";
    return {};
}

static QString sshDenial(bool interactive, bool answered, int methods) {
    QString reason;
    if (interactive && !answered)
        reason = "SSH rejected keyboard-interactive before a password prompt. No password was sent.";
    else if (interactive)
        reason = "SSH rejected the login after the app answered the keyboard-interactive password prompt.";
    else
        reason = "SSH rejected the password sign-in request.";

    // Only report the method flags from the failure packet. No server text,
    // entered values or extra authentication requests are needed.
    QStringList offered;
    if (methods > 0) {
        if (methods & SSH_AUTH_METHOD_PASSWORD) offered << "password";
        if (methods & SSH_AUTH_METHOD_INTERACTIVE) offered << "keyboard-interactive";
        if (methods & SSH_AUTH_METHOD_PUBLICKEY) offered << "public key";
        if (methods & SSH_AUTH_METHOD_GSSAPI_MIC) offered << "GSSAPI";
        if (methods & SSH_AUTH_METHOD_HOSTBASED) offered << "host-based";
    }
    if (!offered.isEmpty()) reason += "\nServer listed " + offered.join(", ") + ".";
    return reason + "\nNo retry was made. Rejection time " +
        QDateTime::currentDateTimeUtc().toString("yyyy-MM-dd HH:mm:ss 'UTC'");
}

// Run exactly the chosen method after host verification. Never try a second
// password on denial or substitute the password for an OTP or a new password.
static QString authenticateController(ssh_session session, const QString &pass,
                                      bool keyboardInteractive, const SshAuthApi &api = {}) {
    if (pass.isEmpty() || pass.contains(QChar::Null))
        return "Enter a valid controller password.";
    int result;
    bool answered = false;
    if (!keyboardInteractive) {
        auto bytes = pass.toUtf8();
        result = api.password(session, nullptr, bytes.constData());
        bytes.fill(0);
    } else {
        int exchanges = 0;
        while ((result = api.interactive(session, nullptr, nullptr)) == SSH_AUTH_INFO) {
            if (++exchanges > 4)
                return "SSH sign-in stopped after repeated challenges.";
            const int count = api.count(session);
            if (count == 0) continue; // Informational message with no input.
            char echo = 1;
            const auto prompt = count == 1
                ? QString::fromUtf8(api.prompt(session, 0, &echo)).trimmed().toLower() : QString();
            if (answered || echo || (prompt != "password:" && prompt != "password" && prompt != "enter password:"))
                return "SSH requested extra or unrecognized input. The prompt was left unanswered.";
            auto bytes = pass.toUtf8();
            const int rc = api.answer(session, 0, bytes.constData());
            bytes.fill(0);
            if (rc != SSH_OK) return "Could not answer the SSH password prompt.";
            answered = true;
        }
    }
    if (result == SSH_AUTH_SUCCESS) return {};
    if (result == SSH_AUTH_PARTIAL) return "SSH requires additional verification. Check with the controller administrator.";
    if (result == SSH_AUTH_DENIED)
        return sshDenial(keyboardInteractive, answered, api.methods(session, nullptr));
    return "SSH sign-in could not finish. Check the connection to the controller.";
}

SshWorker::SshWorker(QString ip, QString user, QString pass,
    QString script, DeploymentOptions options, QObject* parent)
    : QThread(parent), targetIp(ip), username(user),
    password(pass), configScript(script), deployOptions(options) {}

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
        emit updateLog(">>> ERROR: SSH transport failed before authentication: " + QString(ssh_get_error(session)));
        closeSshSession(session);
        emit deployFinished();
        return;
    }

    if (ssh_session_is_known_server(session)!=SSH_KNOWN_HOSTS_OK) {
        closeSshSession(session);
        emit updateLog(">>> Host identity could not be verified. Authentication stopped.");
        emit deployFinished();
        return;
    }
    emit updateLog(">>> Stage: SSH transport established.");
    emit updateLog(">>> Stage: authenticating...");
    auto authError = controllerLoginMismatch(session, targetIp, username);
    if (authError.isEmpty())
        authError = authenticateController(session, password, !isCiscoDeploy && deployOptions.keyboardInteractive);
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
    auto emitChunk = [this](const QString& chunk) { emit updateLog(chunk); };
    auto drainShellOutput = [&](int timeoutMs, QString* combinedOutput = nullptr) {
        waitForShellQuiet(channel, readBuf, sizeof(readBuf), timeoutMs, timeoutMs, combinedOutput, emitChunk);
    };
    auto waitForShellPrompt = [&](const QStringList& prompts, int timeoutMs, QString* combinedOutput = nullptr, const QString& stageLabel = QString()) {
        QString error;
        const bool ok = waitForPrompt(channel, readBuf, sizeof(readBuf), prompts, timeoutMs, combinedOutput, &error, stageLabel, emitChunk);
        if (!ok && !stageLabel.isEmpty())
            emit updateLog(">>> ERROR: " + error);
        return ok;
    };
    auto drainUntilQuiet = [&](int quietWindowMs, int maxWaitMs) {
        return waitForShellQuiet(channel, readBuf, sizeof(readBuf), quietWindowMs, maxWaitMs, nullptr, emitChunk);
    };

    if (deployOptions.sendInitialEnter) {
        ssh_channel_write(channel, "\n", 1);
        drainShellOutput(400);
    }

    if (deployOptions.useCiscoShellLogin) {
        emit updateLog(">>> Cisco shell login: waiting for controller prompts...");
        QString loginError;
        if (!completeCiscoShellLogin(
                channel,
                username,
                password,
                readBuf,
                sizeof(readBuf),
                &loginError,
                emitChunk,
                [this](const QString& message) { emit updateLog(message); })) {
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

    // FIX (Security): Wipe the password from memory after any shell-level login steps.
    password.fill('0');
    password.clear();

    if (deployOptions.testOnly) {
        emit updateLog(">>> SUCCESS: SSH connectivity test completed. Controller accepted the session and shell access is ready.");
        ssh_channel_send_eof(channel);
        ssh_channel_close(channel);
        ssh_channel_free(channel);
        ssh_disconnect(session);
        ssh_free(session);
        emit deployFinished();
        return;
    }

    emit updateLog(">>> Pushing configuration to controller...\n");

    // FIX (C++ Code): Send one command at a time instead of one giant write
    // followed by a hardcoded 4-second sleep. The Aruba shell can drop or
    // interleave lines when fed the entire script at once.
    QString cleanScript = configScript;
    cleanScript.replace("\r\n", "\n");
    QStringList lines = cleanScript.split('\n', Qt::SkipEmptyParts);
    QString previousLine;

    // Comments are not commands: they are neither counted nor error-scanned.
    int commandTotal = 0;
    for (const QString& line : lines) {
        if (!isScriptComment(line))
            ++commandTotal;
    }

    const int progressStep = progressStepForCommandCount(commandTotal);
    int commandsSent = 0;
    QList<QPair<QString, QString>> failures;
    QElapsedTimer deployTimer;
    deployTimer.start();

    for (int i = 0; i < lines.size(); ++i) {
        const QString& line = lines.at(i);
        const QString nextLine = (i + 1 < lines.size()) ? lines.at(i + 1) : QString();
        if (line.trimmed().startsWith("!") && line.trimmed()!="!") continue;
        const bool sensitive=line.contains("wpa-passphrase",Qt::CaseInsensitive)
            || line.contains("set-key",Qt::CaseInsensitive);
        const auto onReply=[&](const QString &chunk) { if (!sensitive) emitChunk(chunk); };

        const QByteArray payload = (line + "\n").toUtf8();
        if (ssh_channel_write(channel, payload.constData(),
            static_cast<uint32_t>(payload.size())) != payload.size()) {
            emit updateLog(">>> ERROR: Command transmission was incomplete. Verify the controller before retrying.");
            closeSshChannel(channel);
            closeSshSession(session);
            emit deployFinished();
            return;
        }

        // Advance as soon as the controller hands the prompt back; otherwise
        // fall through to exactly the previous quiet-window behaviour.
        const int maxWaitMs = commandMaxWaitMs(line, previousLine);
        const CommandCompletionSignal signal = completionSignalForCommand(line, previousLine, nextLine);
        QString commandOutput;
        if (!waitForCommandCompletion(channel, readBuf, sizeof(readBuf),
                kCommandQuietWindowMs, maxWaitMs, signal, &commandOutput, nullptr, onReply)) {
            ++commandsSent;
            failures.append(qMakePair(QString("Command %1").arg(commandsSent),QString("Timed out. Verify partial changes.")));
            emit updateLog(">>> Timeout. Stopped without sending any remaining commands.");
            break;
        }

        if (!isScriptComment(line)) {
            ++commandsSent;
            const QString errorLine=findCommandErrorLine(line,commandOutput,isCiscoDeploy);
            if (!errorLine.isEmpty()) {
                failures.append(qMakePair(sensitive?QString("WLAN key"):line,
                    sensitive?QString("Controller rejected the key."):errorLine));
                emit updateLog(">>> Controller rejected a command. Stopped before the next change.");
                break;
            }

            if (commandTotal > 0 && commandsSent % progressStep == 0 && commandsSent < commandTotal) {
                emit updateLog(QString(">>> Progress: %1/%2 commands...").arg(commandsSent).arg(commandTotal));
            }
            emit progressChanged(commandsSent, commandTotal);
        }

        previousLine = line;
    }

    // Final drain after the last command: only report completion once the
    // controller has been quiet for a moment or the safety timeout expires.
    if (!drainUntilQuiet(1200, 10000)) {
        emit updateLog(">>> WARNING: Controller output did not go quiet before the final timeout. Review the last response carefully.");
    }

    for (const QString& summaryLine : deploymentSummaryLines(commandsSent, failures, deployTimer.elapsed()))
        emit updateLog(summaryLine);
    emit updateLog(">>> Disconnecting...");

    closeSshChannel(channel);
    closeSshSession(session);

    emit deployFinished();
}

ControllerSessionManager::ControllerSessionManager(QObject* parent)
    : QObject(parent) {}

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

static QJsonObject bundledTowersConfig();

void ControllerSessionManager::connectPersistent(QString ip, QString user, QString pass, bool isCiscoMode, bool keyboardInteractive) {
    if (connected && currentIp == ip && currentUser == user && currentCiscoMode == isCiscoMode) {
        emit connectFinished(true, (isCiscoMode ? "Cisco" : "Aruba") + QString(" controller session is already connected."));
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

    const long sshTimeoutSeconds = isCiscoMode
        ? kCiscoSessionConnectTimeoutSeconds
        : kArubaSessionConnectTimeoutSeconds;
    applySshOptions(session, ip, user, isCiscoMode, sshTimeoutSeconds);

    if (ssh_connect(session) != SSH_OK) {
        const QString error = controllerLabel + " SSH transport failed before authentication: " + QString(ssh_get_error(session));
        closeSession();
        emit connectFinished(false, error);
        emit connectionStateChanged(false, isCiscoMode, QString(), QString());
        return;
    }

    if (ssh_session_is_known_server(session)!=SSH_KNOWN_HOSTS_OK) {
        closeSession();
        emit connectFinished(false, "Host identity changed. Verify the controller before reconnecting.");
        emit connectionStateChanged(false,isCiscoMode,QString(),QString());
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
    const bool towers=!isCiscoMode && ip==bundledTowersConfig()["controller_ip"].toString();
    if (!towers || ssh_channel_request_pty_size(channel,"xterm",256,48)!=SSH_OK)
        ssh_channel_request_pty(channel);
    if (ssh_channel_request_shell(channel) != SSH_OK) {
        const QString error = controllerLabel + " session failed to request shell access.";
        closeSession();
        emit connectFinished(false, error);
        emit connectionStateChanged(false, isCiscoMode, QString(), QString());
        return;
    }

    char readBuf[4096];
    auto emitChunk = [this](const QString& chunk) { emit logMessage(chunk); };

    if (isCiscoMode) {
        QString loginError;
        if (!completeCiscoShellLogin(
                channel,
                user,
                pass,
                readBuf,
                sizeof(readBuf),
                &loginError,
                emitChunk,
                [this](const QString& message) { emit logMessage(message); })) {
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
    emit logMessage(">>> SUCCESS: " + controllerLabel + " controller session is connected and ready to reuse.");
    emit connectionStateChanged(true, isCiscoMode, currentIp, currentUser);
    emit connectFinished(true, controllerLabel + " controller session is connected.");
}

Statistics::Snapshot ControllerSessionManager::readStatistics(const Statistics::Target &target,
        const QString &user,const QString &pass,Statistics::SignIn signIn,QThread *request,
        ControllerSessionManager *deployment) {
    Statistics::Snapshot result;
#if defined(ACS_QA_BUILD) || defined(ACS_FORM_CHECKS)
    Q_UNUSED(target)
    Q_UNUSED(user)
    Q_UNUSED(pass)
    Q_UNUSED(signIn)
    Q_UNUSED(request)
    Q_UNUSED(deployment)
    result.error="Offline checks cannot connect to controllers.";
    return result;
#else
    // This object owns only Statistics connections. Run on the SSH owner's
    // thread even when borrowing the transport of an idle deployment.
    Q_ASSERT(thread()==QThread::currentThread() && this!=deployment);
    const bool active=signIn==Statistics::SignIn::ActiveDeployment;
    const bool refresh=signIn==Statistics::SignIn::Refresh;
    ssh_channel extra=nullptr;
    bool retain=false;
    auto cleanup=qScopeGuard([&]{
        closeSshChannel(extra);
        if (!retain) closeSession();
    });
    if (active || refresh) {
        auto *owner=active ? deployment : this;
        if (!owner || owner->thread()!=thread() || !target.stations || target.cisco ||
            !owner->connected || owner->currentCiscoMode || owner->currentIp!=target.ip ||
            user.isEmpty() || owner->currentUser!=user || !owner->session || !owner->channel ||
            !ssh_is_connected(owner->session) || !ssh_channel_is_open(owner->channel) ||
            ssh_channel_is_eof(owner->channel) ||
            !controllerLoginMismatch(owner->session,target.ip,user).isEmpty() ||
            ssh_session_is_known_server(owner->session)!=SSH_KNOWN_HOSTS_OK) {
            result.error="Couldn’t verify the Stations session. Sign in again. No password was sent.";
            return result;
        }
        if (active) {
            extra=ssh_channel_new(owner->session);
            if (!extra || ssh_channel_open_session(extra)!=SSH_OK ||
                (ssh_channel_request_pty_size(extra,"xterm",256,48)!=SSH_OK && ssh_channel_request_pty(extra)!=SSH_OK) ||
                ssh_channel_request_shell(extra)!=SSH_OK) {
                result.error="Stations couldn’t open a separate statistics shell. Sign in separately.";
                return result;
            }
        }
    } else {
        closeSession();
        const auto connection=QObject::connect(this,&ControllerSessionManager::connectFinished,
            [&](bool ok,const QString &message){ if (!ok) result.error=message; });
        connectPersistent(target.ip,user,pass,target.cisco,false);
        QObject::disconnect(connection);
        currentPassword.fill(QChar::Null);
        currentPassword.clear();
        if (!connected) return result;
    }
    const auto statsChannel=active ? extra : channel;
    // Keep the wider AP and ESSID tables on one line when supported.
    if (!target.cisco && !active && !refresh) ssh_channel_change_pty_size(statsChannel,256,48);
    auto response=[&](const QString &line,QString *out) {
        if (request->isInterruptionRequested()) return false;
        if (!line.isEmpty() && writeShellLine(statsChannel,line)!=line.toUtf8().size()+1) return false;
        QByteArray bytes;
        QElapsedTimer timer;
        timer.start();
        qint64 received=0;
        while (!request->isInterruptionRequested() &&
               timer.elapsed()<120000 && timer.elapsed()-received<45000) {
            char buf[32768];
            const int n=ssh_channel_read_nonblocking(statsChannel,buf,sizeof(buf),0);
            if (n>0) {
                received=timer.elapsed();
                bytes.append(buf,n);
                if (bytes.size()>16*1024*1024 || bytes.right(160).contains("--More--")) return false;
                continue;
            }
            if (n==SSH_ERROR || ssh_channel_is_eof(statsChannel)) return false;
            if (!bytes.isEmpty() && timer.elapsed()-received>=150) {
                const auto tail="response\n"+QString::fromUtf8(bytes.right(512));
                if (tailLooksLikeControllerPrompt(tail) || (!target.cisco && !parseTowersPrompt(tail).node.isEmpty())) {
                    if (!out) return true;
                    static const QRegularExpression ansi(R"(\x1b\[[0-9;?]*[A-Za-z])");
                    *out=QString::fromUtf8(bytes).remove(ansi).remove('\r');
                    static const QRegularExpression refused(
                        R"(^[ \t]*(?:%|invalid (?:input|command)|error\b|permission denied|access denied|authorization failed|unknown command))",
                        QRegularExpression::CaseInsensitiveOption|QRegularExpression::MultilineOption);
                    return !refused.match(*out).hasMatch() && !out->contains("--More--");
                }
            }
            QThread::msleep(25);
        }
        return false;
    };
    // Cisco shell sign-in already consumed its prompt.
    if (!target.cisco && !refresh && !response({},nullptr)) {
        result.error="The Aruba controller did not return a ready prompt.";
        return result;
    }
    result=collectStatistics(target,response);
    retain=target.stations && !active && result.usable();
    return result;
#endif
}

void ControllerSessionManager::deployPersistent(QString script) {
    deployPersistentInternal(script);
}

// Compare the actual session with the reviewed script again on the SSH thread.
static bool sessionMatchesScript(const QString &script, const QString &ip, bool cisco) {
    for (const auto &raw : script.split('\n')) {
        const QString line=raw.trimmed();
        if (line.startsWith("! TARGET CONTROLLER:",Qt::CaseInsensitive)
            && (cisco || normalizedControllerIdentity(line.section(':',1))!=normalizedControllerIdentity(ip)))
            return false;
        if (line.startsWith("! CISCO WYNN WLAN TEMPLATE") && !cisco) return false;
    }
    return true;
}

static const QStringList towersDefinitionTypes{"ap-group","wlan virtual-ap","wlan ssid-profile",
    "wlan ht-ssid-profile","aaa authentication dot1x","aaa profile"};

static QString towersDefinitionType(const QString &line) {
    for (const auto &type:towersDefinitionTypes)
        if (line.startsWith(type) && (line.size()==type.size() || line.at(type.size()).isSpace()))
            return type;
    return {};
}

static QString normalizeTowersListing(QString reply) {
    static const QRegularExpression ansi(R"(\x1B\[[0-9;?]*[A-Za-z])");
    return reply.remove(ansi).replace('\r','\n');
}

// The shared node may already have a profile with this name, even when the
// selected group does not use it. Read definition names only, before config mode.
static QString checkTowersDefinitions(const QString &script,const QString &listing) {
    static const QRegularExpression definition(
        R"rx(^(ap-group|wlan virtual-ap|wlan ssid-profile|wlan ht-ssid-profile|aaa authentication dot1x|aaa profile)\s+(?:"([^"]+)"|([A-Za-z0-9_.:-]+))$)rx");
    const QString incomplete="Cannot verify controller profile and group names. No configuration commands sent.";
    QMap<QString,QSet<QString>> names;
    // Literal include filters also return references and unrelated AAA lines.
    // Count only definitions. A malformed relevant line could hide a collision.
    const QString clean=normalizeTowersListing(listing);
    if (clean.contains("--More--",Qt::CaseInsensitive)) return incomplete;
    for (const auto &raw:clean.split('\n')) {
        const QString line=raw.trimmed();
        const QString type=towersDefinitionType(line);
        if (type.isEmpty()) continue;
        const auto match=definition.match(line);
        const QString name=match.captured(2).isEmpty()?match.captured(3):match.captured(2);
        if (!match.hasMatch() || name.trimmed().isEmpty() || !safeCliValue(name))
            return "Cannot read a "+type+" name. No configuration commands sent.";
        names[type].insert(name);
    }
    for (const auto &type:towersDefinitionTypes)
        if (!names.contains(type))
            return "No "+type+" definitions returned at the Towers node. No configuration commands sent.";
    const bool creating=script.contains("\nwlan virtual-ap ");
    const bool groupOnly=!creating && !script.contains("\n  virtual-ap ") && !script.contains("\n  no virtual-ap ");
    const bool detach=script.contains("\n  no virtual-ap ");
    for (const auto &raw:script.split('\n')) {
        const QString line=raw.trimmed();
        const auto match=definition.match(line);
        if (match.hasMatch()) {
            const auto type=match.captured(1);
            const auto name=match.captured(2).isEmpty()?match.captured(3):match.captured(2);
            const bool exists=names.value(type).contains(name);
            if (type=="ap-group") {
                if (!exists && (existingTowersDestination(name) || detach))
                    return "Selected group is missing. No configuration commands sent.";
                if (exists && groupOnly)
                    return "This ACS group already exists. No configuration commands sent.";
            } else {
                for (const auto &existing:names.value(type))
                    if (existing.compare(name,Qt::CaseInsensitive)==0)
                        return "An existing WLAN or AAA profile would be changed. Use Link existing WLAN or choose a different name.";
            }
        } else if (!creating && (line.startsWith("virtual-ap ") || line.startsWith("no virtual-ap "))) {
            const auto profile=line.section('"',1,1);
            if (!names.value("wlan virtual-ap").contains(profile))
                return "Existing virtual AP profile not found. No configuration commands sent.";
            if (line.startsWith("no virtual-ap ")) {
                // This check works on another PC without saving customer data.
                // Ownership is confirmed separately in the deployment review.
                if (profile.compare("default",Qt::CaseInsensitive)==0)
                    return "The default profile is protected. No configuration commands sent.";
                for (const auto &type:towersDefinitionTypes)
                    if (type!="ap-group" && !names.value(type).contains(profile))
                        return "No exact "+type+" match for this WLAN. No configuration commands sent.";
            }
        }
    }
    return {};
}

// Keep replies in memory only. Never include controller output in diagnostics.
static QString verifyTowersBeforeConfig(const QString &script,const QString &node,
                                       const std::function<bool(const QString&,QString&)> &readCommand) {
    QString listing;
    bool pending=false;
    for (const QString &filter:QStringList{"","ap-group","virtual-ap","ssid-profile","aaa"}) {
        const QString command=filter.isEmpty()?"no paging":"show configuration effective | include "+filter;
        const QString step=filter.isEmpty()?"disable paging":"read "+filter+" definitions";
        QString reply;
        const bool finished=readCommand(command,reply);
        const auto failed=[&](const QString &why) {
            return "Could not "+step+" ("+why+"). No configuration commands sent.";
        };
        if (reply.contains("--More--",Qt::CaseInsensitive)) return failed("paged output");
        if (!findCommandErrorLine(command,reply,false).isEmpty()) return failed("controller rejected the command");
        if (!finished) return failed("incomplete response or timeout");
        const auto prompt=parseTowersPrompt(reply);
        if (prompt.node!=node.section('/',-1)) return failed("wrong configuration node");
        pending=pending || prompt.pending;
        if (filter.isEmpty()) continue;
        // Only take definitions from their own query. An incidental match in
        // another response cannot stand in for a missing inventory.
        const auto rows=normalizeTowersListing(reply).split('\n');
        for (const auto &raw:rows) {
            const auto line=raw.trimmed();
            if (towersDefinitionType(line).contains(filter)) listing+=line+"\n";
        }
    }
    // Before entering configuration mode, a caret can refer to any node.
    // Never save an earlier partial deployment or another admin's pending work here.
    if (pending) {
        const QString command="show configuration unsaved-nodes";
        QString reply;
        const QString unresolved="Cannot verify pending changes. Review unsaved nodes before retrying. No configuration commands sent.";
        if (!readCommand(command,reply) || !towersPromptMatches(reply,node)
            || reply.contains("--More--",Qt::CaseInsensitive) || !findCommandErrorLine(command,reply,false).isEmpty())
            return unresolved;
        bool foundNode=false;
        for (auto path:normalizeTowersListing(reply).split('\n')) {
            path=path.trimmed();
            if (!path.startsWith('/')) continue;
            if (path.endsWith('/')) path.chop(1);
            if (path.contains(' ') || path.contains('\t')) return unresolved;
            if (path.compare(node,Qt::CaseInsensitive)==0)
                return "Wynn Towers has pending changes. Review them before retrying. No configuration commands sent.";
            if (path.startsWith("/md/") || path.startsWith("/mm/")) foundNode=true;
        }
        if (!foundNode) return unresolved;
    }
    return checkTowersDefinitions(script,listing);
}

void ControllerSessionManager::deployPersistentInternal(QString script) {
#ifdef ACS_QA_BUILD
    emit deployFinished(false, "Controller writes are disabled in QA.");
    return;
#endif
    if (!connected || !session || !channel || !ssh_channel_is_open(channel) || ssh_channel_is_eof(channel)) {
        const bool cisco = currentCiscoMode;
        closeSession();
        emit connectionStateChanged(false, cisco, QString(), QString());
        emit deployFinished(false, cisco
            ? "No active Cisco session is available. Click Connect first."
            : "The Aruba session closed before deployment. Review the script and click Deploy to sign in again.");
        return;
    }

    if (!sessionMatchesScript(script,currentIp,currentCiscoMode)) {
        emit deployFinished(false,"The connected controller changed. Regenerate and review the script.");
        return;
    }
    const bool towers = !currentCiscoMode && script.split('\n').contains("! TARGET SITE: Wynn Towers");
    const QString towersNode = towers ? script.section("\n! CONFIG NODE: ",1,1).section('\n',0,0).trimmed() : QString();
    if (towers && (towersNode!=towersConfigNode || !script.contains("\ncd "+towersConfigNode+"\n"))) {
        emit deployFinished(false,"The Towers configuration node could not be verified.");
        return;
    }
    const QString controllerLabel = currentCiscoMode ? "Cisco" : "Aruba";
    emit logMessage(">>> Reusing active " + controllerLabel + " session for deployment...");

    char readBuf[4096];
    auto emitChunk = [this](const QString& chunk) { emit logMessage(chunk); };
    QString cleanScript = script;
    cleanScript.replace("\r\n", "\n");
    const QStringList lines = cleanScript.split('\n', Qt::SkipEmptyParts);
    QString shellOutput;
    QString previousLine;
    const bool isCiscoDeploy = currentCiscoMode;

    // Comments are not commands: they are neither counted nor error-scanned.
    int commandTotal = 0;
    for (const QString& line : lines) {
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
        const QString& line = lines.at(i);
        const QString nextLine = (i + 1 < lines.size()) ? lines.at(i + 1) : QString();
        if (line.trimmed().startsWith("!") && line.trimmed()!="!") continue;
        if (towers && line=="configure terminal") {
            emit logMessage(">>> Checking existing Towers profiles and groups before configuration...");
            const auto readNames=[&](const QString &command,QString &reply) {
                const QByteArray bytes=(command+"\n").toUtf8();
                return ssh_channel_write(channel,bytes.constData(),uint32_t(bytes.size()))==bytes.size()
                    && waitForCommandCompletion(channel,readBuf,sizeof(readBuf),kCommandQuietWindowMs,30000,
                        CommandCompletionSignal::RequiredPrompt,&reply);
            };
            const QString problem=verifyTowersBeforeConfig(script,towersNode,readNames);
            if (!problem.isEmpty()) {
                closeSession();
                emit connectionStateChanged(false,false,QString(),QString());
                emit deployFinished(false,problem);
                return;
            }
        }
        const bool sensitive=line.contains("wpa-passphrase",Qt::CaseInsensitive)
            || line.contains("set-key",Qt::CaseInsensitive);
        const auto onReply=[&](const QString &chunk) { if (!sensitive) emitChunk(chunk); };

        const QByteArray payload = (line + "\n").toUtf8();
        // Delivery after a short or failed write is ambiguous. Never replay a partial deployment.
        if (ssh_channel_write(channel, payload.constData(), static_cast<uint32_t>(payload.size())) != payload.size()) {

            closeSession();
            emit connectionStateChanged(false, currentCiscoMode, QString(), QString());
            emit deployFinished(false, controllerLabel + " session write failed. Please reconnect.");
            return;
        }

        // Advance as soon as the controller hands the prompt back; otherwise
        // fall through to exactly the previous quiet-window behaviour.
        const int maxWaitMs = towers ? qMax(10000, commandMaxWaitMs(line,previousLine)) : commandMaxWaitMs(line,previousLine);
        const CommandCompletionSignal signal = towers ? CommandCompletionSignal::RequiredPrompt : completionSignalForCommand(line, previousLine, nextLine);
        QString commandOutput;
        if (!waitForCommandCompletion(channel, readBuf, sizeof(readBuf),
                kCommandQuietWindowMs, maxWaitMs, signal, &commandOutput, &shellOutput, onReply)) {
            ++commandsSent;
            failures.append(qMakePair(QString("Command %1").arg(commandsSent),QString("Timed out. Verify partial changes.")));
            emit logMessage(">>> Timeout. Stopped without sending any remaining commands.");
            break;
        }

        if (towers && !towersPromptMatches(commandOutput,towersNode)) {
            failures.append(qMakePair(QString("Command %1").arg(commandsSent+1),QString("Unexpected Towers node prompt.")));
            ++commandsSent;
            emit logMessage(">>> Unexpected controller prompt. Stopped. Check for partial changes.");
            break;
        }
        if (!isScriptComment(line)) {
            ++commandsSent;
            const QString errorLine=findCommandErrorLine(line,commandOutput,isCiscoDeploy);
            if (!errorLine.isEmpty()) {
                failures.append(qMakePair(sensitive?QString("WLAN key"):line,
                    sensitive?QString("Controller rejected the key."):errorLine));
                emit logMessage(">>> Controller rejected a command. Stopped before the next change.");
                break;
            }

            if (commandTotal > 0 && commandsSent % progressStep == 0 && commandsSent < commandTotal) {
                emit logMessage(QString(">>> Progress: %1/%2 commands...").arg(commandsSent).arg(commandTotal));
            }
            emit progressChanged(commandsSent, commandTotal);
        }

        previousLine = line;
    }

    if (failures.isEmpty()) waitForShellQuiet(channel, readBuf, sizeof(readBuf), 1200, 10000, &shellOutput, emitChunk);

    for (const QString& summaryLine : deploymentSummaryLines(commandsSent, failures, deployTimer.elapsed()))
        emit logMessage(summaryLine);

    // FIX (Correctness): success now means the DEPLOYMENT succeeded - every command
    // was accepted - not merely that the socket survived. A script that failed
    // partway and still ran "write memory" leaves a partially applied config on the
    // controller, and reporting that as a clean deploy is how it goes unnoticed.
    // Session health is tracked separately by connectionStateChanged, which is what
    // the post-deploy Cisco refresh keys off now.
    const bool allCommandsAccepted = failures.isEmpty();
    if (!allCommandsAccepted) {
        closeSession();
        emit connectionStateChanged(false,isCiscoDeploy,QString(),QString());
        emit deployFinished(false,"Deployment stopped. Review partial changes before retrying.");
        return;
    }
    const QString failureSuffix = allCommandsAccepted
        ? QString()
        : QString(" %1 of %2 commands reported errors - review the deployment log.")
              .arg(failures.size())
              .arg(commandsSent);

    if (!ssh_channel_is_open(channel) || ssh_channel_is_eof(channel)) {
        const QString reconnectIp = currentIp;
        const QString reconnectUser = currentUser;
        const QString reconnectPassword = currentPassword;
        const bool reconnectCiscoMode = currentCiscoMode;

        const bool reconnectInteractive = currentKeyboardInteractive;
        emit logMessage(">>> " + controllerLabel + " shell closed after deployment. Reconnecting persistent session...");
        closeSession();
        emit connectionStateChanged(false, reconnectCiscoMode, QString(), QString());
        QString probeError;
        if (!probeControllerEndpoint(reconnectIp, 22, kControllerTcpProbeTimeoutMs, &probeError)) {
            emit logMessage(">>> ERROR: " + probeError);
            emit deployFinished(false, controllerLabel + " deployment completed, but the controller could not be reached to restore the session.");
            return;
        }
        connectPersistent(reconnectIp, reconnectUser, reconnectPassword, reconnectCiscoMode, reconnectInteractive);

        if (connected && currentIp == reconnectIp && currentUser == reconnectUser && currentCiscoMode == reconnectCiscoMode) {
            emit logMessage(">>> " + controllerLabel + " session restored after deployment.");
            emit deployFinished(allCommandsAccepted, allCommandsAccepted
                ? controllerLabel + " deployment complete. Session reconnected and ready."
                : controllerLabel + " deployment FAILED." + failureSuffix + " Session reconnected.");
            return;
        }

        emit deployFinished(false, controllerLabel + " SSH reconnect failed after commands were sent. Verify the WLAN before trying again.");
        return;
    }

    emit logMessage(">>> " + controllerLabel + " deployment finished on active session.");
    emit deployFinished(allCommandsAccepted, allCommandsAccepted
        ? controllerLabel + " deployment complete on active session."
        : controllerLabel + " deployment FAILED." + failureSuffix);
}

void ControllerSessionManager::checkWlanIdsPersistent() {
    checkWlanIdsPersistentInternal(true);
}

void ControllerSessionManager::checkWlanIdsPersistentInternal(bool allowReconnect) {
    auto reconnectAndRetry = [&]() -> bool {
        if (!allowReconnect || !currentCiscoMode || currentIp.trimmed().isEmpty() || currentUser.trimmed().isEmpty() || currentPassword.isEmpty())
            return false;

        const QString reconnectIp = currentIp;
        const QString reconnectUser = currentUser;
        const QString reconnectPassword = currentPassword;
        const bool reconnectCiscoMode = currentCiscoMode;

        emit logMessage(">>> Cisco session dropped during WLAN ID check. Attempting automatic reconnect...");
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

    if (!connected || !session || !channel || !ssh_channel_is_open(channel) || ssh_channel_is_eof(channel)) {
        if (reconnectAndRetry())
            return;

        emit wlanIdCheckFinished(false, "No active Cisco session is available. Connect first.", QString());
        return;
    }

    if (!currentCiscoMode) {
        emit wlanIdCheckFinished(false, "WLAN ID checks are only available for the Cisco controller session.", QString());
        return;
    }

    char readBuf[4096];
    auto sendPagerContinue = [&]() {
        const char space = ' ';
        return ssh_channel_write(channel, &space, 1);
    };
    auto emitChunk = [this](const QString& chunk) { emit logMessage(chunk); };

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
        emit wlanIdCheckFinished(false, "Failed to send 'show wlan summary' to the Cisco controller. Please reconnect.", QString());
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

            while (chunk.contains("--More--", Qt::CaseInsensitive) || chunk.contains("(q)uit", Qt::CaseInsensitive)) {
                chunk = stripCiscoPagerTokens(chunk);
                if (sendPagerContinue() == SSH_ERROR) {
                    if (reconnectAndRetry())
                        return;

                    closeSession();
                    emit connectionStateChanged(false, currentCiscoMode, QString(), QString());
                    emit wlanIdCheckFinished(false, "Cisco paging prompt appeared, but the app could not continue reading. Please reconnect.", QString());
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
        }
        else if (quietTimer.elapsed() >= 1200 && !sanitizeCiscoWlanSummaryTranscript(transcript).isEmpty()) {
            break;
        }

        QThread::msleep(kCiscoReadPollMs);
    }

    if (sanitizeCiscoWlanSummaryTranscript(transcript).isEmpty()) {
        emit wlanIdCheckFinished(false, "No WLAN summary was returned from 'show wlan summary'.", QString());
        return;
    }

    emit wlanIdCheckFinished(true, "Cisco WLAN ID summary retrieved.", summarizeCiscoWlanIds(transcript));
}

namespace {
QHBoxLayout* wlanPasswordRow(QLineEdit* password, QCheckBox*& noPassword,
    QCheckBox* splashPage, QComboBox* auth = nullptr)
{
    configurePasswordField(password, PasswordKind::Wifi);
    noPassword = new QCheckBox("No password", password->parentWidget());
    auto* row = new QHBoxLayout;
    row->addWidget(password, 1);
    row->addWidget(noPassword);

    QObject::connect(noPassword, &QCheckBox::toggled, password, [password, auth](bool open) {
        password->setEnabled(!open);
        password->setPlaceholderText(open ? "Not required" : "At least 8 characters");
        if (open)
            password->clear();
        if (auth)
            auth->setCurrentText(open ? "Open" : "WPA2-PSK");
    });
    if (auth) {
        QObject::connect(auth, &QComboBox::currentTextChanged, noPassword, [noPassword](const QString& mode) {
            noPassword->setChecked(mode == "Open");
        });
    }
    QObject::connect(splashPage, &QCheckBox::toggled, noPassword, [noPassword, auth](bool splash) {
        noPassword->setChecked(splash);
        noPassword->setEnabled(!splash);
        if (auth)
            auth->setEnabled(!splash);
    });
    return row;
}

CiscoWlanSecurity ciscoSecurity(bool noPassword, bool splashPage)
{
    if (splashPage)
        return CiscoWlanSecurity::SplashPage;
    return noPassword ? CiscoWlanSecurity::Open : CiscoWlanSecurity::Wpa2Psk;
}
}

// ====================================================
// WIZARD — PAGE 1: Network Basics
// ====================================================

WizardPage1::WizardPage1(QWidget* parent) : QWizardPage(parent) {
    setTitle("Step 1: Network Basics");
    QVBoxLayout* l = new QVBoxLayout(this);
    QLineEdit* le = new QLineEdit(this);
    registerField("ssid*", le);
    l->addWidget(new QLabel("Broadcast SSID:"));
    l->addWidget(le);
    setLayout(l);
}

// ====================================================
// WIZARD — PAGE 2: Security & Networking
// ====================================================

WizardPage2::WizardPage2(QWidget* parent) : QWizardPage(parent) {
    setTitle("Step 2: Security & Networking");
    QVBoxLayout* l = new QVBoxLayout(this);
    QComboBox* cb = new QComboBox(this);
    cb->addItems({ "WPA2-PSK", "Open" });
    QLineEdit* lp = new QLineEdit(this);
    QLineEdit* lv = new QLineEdit(this);
    QCheckBox* splashPage = new QCheckBox("This WLAN uses a splash page (no password required)", this);
    registerField("auth", cb, "currentText");
    registerField("psk", lp);
    registerField("vlan*", lv);
    registerField("splash_page_aruba", splashPage, "checked");
    l->addWidget(new QLabel("Auth Type:"));   l->addWidget(cb);
    QCheckBox* noPassword;
    l->addWidget(new QLabel("PSK:"));
    l->addLayout(wlanPasswordRow(lp, noPassword, splashPage, cb));
    l->addWidget(new QLabel("VLAN:"));        l->addWidget(lv);
    l->addWidget(splashPage);

    lp->setPlaceholderText("At least 8 characters");
    connect(cb, &QComboBox::currentTextChanged, this, &QWizardPage::completeChanged);
    connect(lp, &QLineEdit::textChanged, this, &QWizardPage::completeChanged);
    setLayout(l);
}

bool WizardPage2::isComplete() const {
    return QWizardPage::isComplete()
        && (field("auth").toString() == "Open" || field("psk").toString().length() >= 8);
}

// ====================================================
// WIZARD — PAGE SITE: Property Selection
// ====================================================

WizardPageSite::WizardPageSite(bool towersAvailable, QWidget* parent) : QWizardPage(parent) {
    setTitle("Step 3: Property Selection");
    QVBoxLayout* l = new QVBoxLayout(this);
    QComboBox* cb = new QComboBox(this);
    cb->addItems({ siteDisplayName(WynnEncore), siteDisplayName(Stations) });
    if (towersAvailable)
        cb->addItem(siteDisplayName(WynnTowers));
    registerField("site", cb, "currentIndex");
    l->addWidget(new QLabel("Select Property:"));
    l->addWidget(cb);

    auto* stationsLabel = new QLabel("Stations Casinos role", this);
    auto* stationsPicker = createStationsRolePicker(this);
    stationsLabel->setBuddy(stationsPicker);
    registerField("stationsRole", stationsPicker, "currentText", SIGNAL(currentTextChanged(QString)));
    l->addWidget(stationsLabel);
    l->addWidget(stationsPicker);
    stationsLabel->hide();
    stationsPicker->hide();
    auto* label = new QLabel("Wynn Towers role:", this);
    auto* picker = createTowersRolePicker(this);
    registerField("towersRole", picker, "currentText", SIGNAL(currentTextChanged(QString)));
    l->addWidget(label);
    l->addWidget(picker);
    label->hide();
    picker->hide();
    connect(cb, &QComboBox::currentIndexChanged, this, [label, picker, stationsLabel, stationsPicker](int site) {
        stationsLabel->setVisible(site == Stations);
        stationsPicker->setVisible(site == Stations);
        label->setVisible(site == WynnTowers);
        picker->setVisible(site == WynnTowers);
    });
    setLayout(l);
}

// ====================================================
// CISCO WIZARD - CONNECTION PAGE
// ====================================================

CiscoConnectWizardPage::CiscoConnectWizardPage(ACS_Wynn_Builder* owner, QString title, QWidget* parent)
    : QWizardPage(parent), wizardOwner(owner), pageTitle(std::move(title))
{
    setTitle(pageTitle);

    QVBoxLayout* layout = new QVBoxLayout(this);
    ipField = new QLineEdit(this);
    userField = new QLineEdit(this);
    passField = new QLineEdit(this);
    configurePasswordField(passField, PasswordKind::Controller);
    statusLabel = new QLabel(this);
    statusLabel->setWordWrap(true);
    connectButton = new QPushButton("Connect", this);
    connectButton->setObjectName("connectWizard");

    registerField("ip*", ipField);
    registerField("user*", userField);
    registerField("pass*", passField);

    layout->addWidget(new QLabel("Controller IP:", this));
    layout->addWidget(ipField);
    layout->addWidget(new QLabel("Username:", this));
    layout->addWidget(userField);
    layout->addWidget(new QLabel("Password:", this));
    layout->addWidget(passField);
    layout->addWidget(connectButton, 0, Qt::AlignLeft);
    layout->addWidget(statusLabel);
    layout->addStretch(1);

    connect(connectButton, &QPushButton::clicked, this, [this]() {
        if (!wizardOwner || wizardOwner->hasActiveCiscoSession())
            return;

        wizardOwner->setCiscoSessionCredentials(
            ipField ? ipField->text().trimmed() : QString(),
            userField ? userField->text().trimmed() : QString(),
            passField ? passField->text() : QString()
        );
        QMetaObject::invokeMethod(wizardOwner, "on_btn_test_ssh_clicked", Qt::DirectConnection);
        refreshState();
        });

    if (wizardOwner) {
        connect(wizardOwner, &ACS_Wynn_Builder::ciscoSessionStateChanged, this, [this]() {
            refreshState();
            emit completeChanged();
            });
        connect(wizardOwner, &ACS_Wynn_Builder::ciscoSuggestedWlanIdChanged, this, [this](const QString& wlanId) {
            if (wizard())
                wizard()->setField("cisco_wlan_id", wlanId);
        });
    }
}

void CiscoConnectWizardPage::initializePage() {
    if (!wizardOwner)
        return;

    const QString activeIp = wizardOwner->activeCiscoSessionIp();
    ipField->setText(activeIp.isEmpty() ? wizardOwner->defaultCiscoControllerIp() : activeIp);
    userField->setText(wizardOwner->activeCiscoSessionUser());
    refreshState();
}

bool CiscoConnectWizardPage::isComplete() const {
    return wizardOwner && wizardOwner->hasActiveCiscoSession();
}

void CiscoConnectWizardPage::refreshState() {
    const bool connected = wizardOwner && wizardOwner->hasActiveCiscoSession();
    if (statusLabel) {
        statusLabel->setText(connected
            ? QString("Cisco controller connected to %1 as %2. Continue to the WLAN form.")
            .arg(wizardOwner->activeCiscoSessionIp(),
                wizardOwner->activeCiscoSessionUser().isEmpty() ? QString("<unknown user>") : wizardOwner->activeCiscoSessionUser())
            : "Connect to the Cisco controller before continuing.");
    }
    if (connectButton) {
        connectButton->setText(connected ? "CONNECTED" : "Connect");
        connectButton->setEnabled(!connected);
    }
}

// ====================================================
// CISCO WIZARD — PAGE 1: WLAN DETAILS
// ====================================================

CiscoWizardPage1::CiscoWizardPage1(const QStringList& interfaces, QString title, QWidget* parent) : QWizardPage(parent) {
    setTitle(title);

    QGridLayout* layout = new QGridLayout(this);
    int row = 0;

    QLineEdit* company = new QLineEdit(this);
    QLineEdit* removal = new QLineEdit(this);
    removal->setPlaceholderText("MM/DD/YYYY");
    QLineEdit* ssid = new QLineEdit(this);
    QLineEdit* password = new QLineEdit(this);
    QLineEdit* wlanId = new QLineEdit(this);
    wlanId->setValidator(new QIntValidator(1, 512, this));
    QLineEdit* maxClients = new QLineEdit(this);
    maxClients->setValidator(new QIntValidator(1, 5000, this));
    maxClients->setPlaceholderText("10");

    QComboBox* vlan = new QComboBox(this);
    vlan->setEditable(true);
    vlan->setMinimumContentsLength(14);
    vlan->setInsertPolicy(QComboBox::NoInsert);
    for (const QString& interfaceName : interfaces)
        vlan->addItem(formatCiscoInterfaceLabel(interfaceName), interfaceName);
    vlan->setCurrentIndex(-1);
    if (vlan->lineEdit())
        vlan->lineEdit()->setPlaceholderText("VLAN or interface");

    QCheckBox* splashPage = new QCheckBox("This WLAN uses a splash page (no password required)", this);

    registerField("cisco_company*", company);
    registerField("cisco_removal*", removal);
    registerField("cisco_ssid*", ssid);
    registerField("cisco_psk", password);
    registerField("cisco_wlan_id*", wlanId);
    registerField("cisco_max_clients*", maxClients);
    registerField("cisco_vlan*", vlan, "currentText", SIGNAL(currentTextChanged(QString)));
    registerField("cisco_splash_page", splashPage, "checked");

    layout->addWidget(new QLabel("Company Name:"), row, 0);
    layout->addWidget(company, row++, 1);
    layout->addWidget(new QLabel("Removal Date:"), row, 0);
    layout->addWidget(removal, row++, 1);
    layout->addWidget(new QLabel("Broadcast SSID:"), row, 0);
    layout->addWidget(ssid, row++, 1);
    layout->addWidget(new QLabel("Password:"), row, 0);
    QCheckBox* noPassword;
    layout->addLayout(wlanPasswordRow(password, noPassword, splashPage), row++, 1);
    registerField("cisco_no_password", noPassword);
    layout->addWidget(splashPage, row++, 0, 1, 2);
    layout->addWidget(new QLabel("WLAN ID:"), row, 0);
    layout->addWidget(wlanId, row++, 1);
    layout->addWidget(new QLabel("Max Clients:"), row, 0);
    layout->addWidget(maxClients, row++, 1);
    layout->addWidget(new QLabel("Interface / VLAN:"), row, 0);
    layout->addWidget(vlan, row++, 1);

    password->setPlaceholderText("At least 8 characters");
    connect(password, &QLineEdit::textChanged, this, &QWizardPage::completeChanged);
    connect(noPassword, &QCheckBox::toggled, this, &QWizardPage::completeChanged);
}

bool CiscoWizardPage1::isComplete() const {
    return QWizardPage::isComplete()
        && (field("cisco_no_password").toBool() || field("cisco_psk").toString().length() >= 8);
}

// ====================================================
// CISCO WIZARD — PAGE 2: AP GROUP SELECTION
// ====================================================

CiscoWizardPage2::CiscoWizardPage2(ApGroupData data, QString title, QWidget* parent)
    : QWizardPage(parent), apData(std::move(data))
{
    setTitle(title);

    QVBoxLayout* layout = new QVBoxLayout(this);
    QGridLayout* bulkLayout = new QGridLayout();

    chkLegacy = new QCheckBox("Legacy buyout", this);
    chkEncore = new QCheckBox("Encore buyout", this);
    chkExpansion = new QCheckBox("Expansion buyout", this);
    bulkLayout->addWidget(chkLegacy, 0, 0);
    bulkLayout->addWidget(chkEncore, 0, 1);
    bulkLayout->addWidget(chkExpansion, 1, 0);
    layout->addLayout(bulkLayout);

    searchBox = new QLineEdit(this);
    searchBox->setPlaceholderText("Search Cisco AP Groups...");
    layout->addWidget(searchBox);

    apTreeWidget = apGroupPicker(this);
    layout->addWidget(apTreeWidget);

    connect(searchBox, &QLineEdit::textChanged, [this](const QString& text) {
        for (int i = 0; i < apTreeWidget->topLevelItemCount(); ++i) {
            QTreeWidgetItem* parent = apTreeWidget->topLevelItem(i);
            bool parentMatches = parent->text(0).contains(text, Qt::CaseInsensitive);
            bool hasVisibleChild = false;
            for (int j = 0; j < parent->childCount(); ++j) {
                QTreeWidgetItem* child = parent->child(j);
                bool childMatches = child->text(0).contains(text, Qt::CaseInsensitive);
                child->setHidden(!(parentMatches || childMatches));
                if (!child->isHidden())
                    hasVisibleChild = true;
            }
            parent->setHidden(!(parentMatches || hasVisibleChild));
            if (!text.isEmpty())
                parent->setExpanded(true);
        }
    });

    connect(chkLegacy, &QCheckBox::toggled, this, [this]() { applyBulkSelections(); });
    connect(chkEncore, &QCheckBox::toggled, this, [this]() { applyBulkSelections(); });
    connect(chkExpansion, &QCheckBox::toggled, this, [this]() { applyBulkSelections(); });
}

void CiscoWizardPage2::initializePage() {
    apTreeWidget->clear();
    addTreeCategory(apTreeWidget, "Wynn legacy", apData.wynnLegacy);
    addTreeCategory(apTreeWidget, "Encore", apData.encoreMain);
    addTreeCategory(apTreeWidget, "Expansion", apData.wynnExpansion);
    addTreeCategory(apTreeWidget, "Miscellaneous", ciscoWizardMiscGroups());
    applyBulkSelections();

    if (!initialCheckedGroups.isEmpty()) {
        for (int i = 0; i < apTreeWidget->topLevelItemCount(); ++i) {
            QTreeWidgetItem* parent = apTreeWidget->topLevelItem(i);
            for (int j = 0; j < parent->childCount(); ++j) {
                QTreeWidgetItem* child = parent->child(j);
                if (initialCheckedGroups.contains(child->data(0, Qt::UserRole).toString()))
                    child->setCheckState(0, Qt::Checked);
            }
        }
    }
}

void CiscoWizardPage2::applyBulkSelections() {
    auto applyList = [&](const QStringList& groups, bool checked) {
        for (int i = 0; i < apTreeWidget->topLevelItemCount(); ++i) {
            QTreeWidgetItem* parent = apTreeWidget->topLevelItem(i);
            for (int j = 0; j < parent->childCount(); ++j) {
                QTreeWidgetItem* child = parent->child(j);
                if (groups.contains(child->data(0, Qt::UserRole).toString()))
                    child->setCheckState(0, checked ? Qt::Checked : Qt::Unchecked);
            }
        }
    };

    applyList(apData.wynnLegacy, chkLegacy->isChecked());
    applyList(apData.encoreMain, chkEncore->isChecked());
    applyList(apData.wynnExpansion, chkExpansion->isChecked());
}

// ====================================================
// WIZARD — PAGE 4: AP Group Selection
// ====================================================

// FIX (Architecture): Accepts ApGroupData instead of casting to main window.
WizardPage4::WizardPage4(ApGroupData data, QWidget* parent)
    : QWizardPage(parent), apData(std::move(data))
{
    setTitle("Step 4: AP Group Selection");
    QVBoxLayout* l = new QVBoxLayout(this);

    searchBox = new QLineEdit(this);
    searchBox->setPlaceholderText("Search AP groups");
    l->addWidget(searchBox);

    apTreeWidget = apGroupPicker(this);
    l->addWidget(apTreeWidget);
    setLayout(l);

    connect(searchBox, &QLineEdit::textChanged, [this](const QString& text) {
        for (int i = 0; i < apTreeWidget->topLevelItemCount(); ++i) {
            QTreeWidgetItem* parent = apTreeWidget->topLevelItem(i);
            bool parentMatches = parent->text(0).contains(text, Qt::CaseInsensitive);
            bool hasVisibleChild = false;
            for (int j = 0; j < parent->childCount(); ++j) {
                QTreeWidgetItem* child = parent->child(j);
                bool childMatches = child->text(0).contains(text, Qt::CaseInsensitive);
                child->setHidden(!(parentMatches || childMatches));
                if (!child->isHidden()) hasVisibleChild = true;
            }
            parent->setHidden(!(parentMatches || hasVisibleChild));
            if (!text.isEmpty()) parent->setExpanded(true);
        }
        });
}

static void populateArubaTree(QTreeWidget* tree, int siteIndex, const ApGroupData& apData) {
    tree->clear();
    if (siteIndex == WynnEncore) {
        addTreeCategory(tree, "Wynn legacy", apData.wynnLegacy);
        addTreeCategory(tree, "Encore", apData.encoreMain);
        addTreeCategory(tree, "Expansion", apData.wynnExpansion);
        addTreeCategory(tree, "Miscellaneous", apData.wynnMisc);
    }
    else if (siteIndex == Stations) {
        addTreeCategory(tree, "Red Rock", apData.redRock);
        addTreeCategory(tree, "GVR", apData.gvr);
        addTreeCategory(tree, "Durango", apData.durango);
        addTreeCategory(tree, "Other sites", apData.stationsMisc);
    }
    else if (siteIndex == WynnTowers) {
#ifdef ACS_ROOM_WORKFLOW
        for (const auto& category : apData.towersCategories)
            addTreeCategory(tree, category.first, category.second);
#else
        QStringList office, fairway, digi;
        for (const auto &category:apData.towersCategories) {
            for (const auto &g:category.second) {
                if (!existingTowersDestination(g)) continue;
                if (g==kOfficeGroup) office<<g;
                else if (g.startsWith("DigiValet")) digi<<g;
                else fairway<<g;
            }
        }
        if (!office.isEmpty()) addTreeCategory(tree,"ACS",office);
        if (!fairway.isEmpty()) addTreeCategory(tree,"Fairway Villa",fairway);
        if (!digi.isEmpty()) addTreeCategory(tree,"DigiValet Villa Rooms",digi);
#endif
    }
}

void WizardPage4::initializePage() {
    searchBox->clear();
    populateArubaTree(apTreeWidget, field("site").toInt(), apData);
}

// ====================================================
// WIZARD — PAGE TARGET: Controller Credentials
// ====================================================

// FIX (Architecture): Reads IPs from ApGroupData, not from hardcoded literals.
WizardPageTarget::WizardPageTarget(ApGroupData data, QString explicitIp, QString explicitUser, QString title, QWidget* parent)
    : QWizardPage(parent), apData(std::move(data)),
    configuredIp(std::move(explicitIp)), configuredUser(std::move(explicitUser)), pageTitle(std::move(title))
{
    setTitle(pageTitle);
    enableCiscoTools = pageTitle.contains("Cisco", Qt::CaseInsensitive);
    QVBoxLayout* l = new QVBoxLayout(this);
    leIP = new QLineEdit(this);
    leUser = new QLineEdit(this);
    leUser->setText(configuredUser);
    lePass = new QLineEdit(this);
    configurePasswordField(lePass, PasswordKind::Controller);
    registerField("ip*", leIP);
    registerField("user*", leUser);
    registerField("pass*", lePass);
    l->addWidget(new QLabel("Controller IP:"));  l->addWidget(leIP);
    l->addWidget(new QLabel("Username:"));       l->addWidget(leUser);
    l->addWidget(new QLabel("Password:"));       l->addWidget(lePass);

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
                QMessageBox::warning(this, "Missing Cisco Credentials",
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
                QThread* summaryThread = QThread::create([summaryText, summaryError, ip, user, pass]() {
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
                wlanSummaryOutput->setPlainText("Reusing recent controller preflight...\nChecking Cisco WLAN IDs...");
                startSummaryLookup();
                return;
            }

            auto trustResult = std::make_shared<HostTrustProbeResult>();
            QThread* trustThread = QThread::create([trustResult, ip, user, deployOptions]() {
                *trustResult = inspectTrustedHost(ip, user, deployOptions);
            });
            connect(trustThread, &QThread::finished, trustThread, &QObject::deleteLater);
            connect(trustThread, &QThread::finished, this, [this, trustResult, ip, user, deployOptions, startSummaryLookup]() {
                auto finishSummary = [this](const QString& text) {
                    wlanSummaryOutput->setPlainText(text);
                    btnCheckWlanIds->setEnabled(true);
                };

                if (!trustResult->errorMessage.isEmpty()) {
                    clearTrustedControllerPreflightCache();
                    finishSummary(">>> ERROR: " + trustResult->errorMessage);
                    return;
                }

                if (trustResult->needsApproval) {
                    QMessageBox trustPrompt(this);
                    trustPrompt.setIcon(QMessageBox::Warning);
                    trustPrompt.setWindowTitle("Trust Controller Host Key");
                    trustPrompt.setText("Trust this Cisco controller?");
                    trustPrompt.setInformativeText(
                        QString("Controller: %1\nStatus: %2\nSHA-256 fingerprint: %3")
                            .arg(ip, trustResult->stateLabel, trustResult->fingerprint));
                    QPushButton* trustButton = trustPrompt.addButton("Trust", QMessageBox::AcceptRole);
                    trustPrompt.addButton(QMessageBox::Cancel);
                    trustPrompt.exec();

                    if (trustPrompt.clickedButton() != trustButton) {
                        clearTrustedControllerPreflightCache();
                        finishSummary(">>> ERROR: Host trust was cancelled.");
                        return;
                    }

                    QString trustError;
                    if (!saveTrustedHost(ip, user, deployOptions, trustResult->fingerprint, &trustError)) {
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

void WizardPageTarget::initializePage() {
    if (!configuredIp.isEmpty()) {
        leIP->setText(configuredIp);
        return;
    }
    int idx = field("site").toInt();
    leIP->setText(apData.target(idx).ip);
    leIP->setReadOnly(true);
}

// ====================================================
// WIZARD — PAGE 5: Config Preview
// ====================================================

WizardPage5::WizardPage5(WizardPage4* apPage, ApGroupData data, QWidget* parent)
    : QWizardPage(parent), p4(apPage), apData(std::move(data))
{
    setTitle("Step 6: Configuration Preview");
    QVBoxLayout* l = new QVBoxLayout(this);
    configPreview = new QPlainTextEdit(this);
    new ArubaHighlighter(configPreview->document());
    l->addWidget(configPreview);
    setLayout(l);
    setCommitPage(true);
}

bool WizardPage5::validatePage() {
    const int site = field("site").toInt();
    const auto target = apData.target(site);
    if (field("ip").toString().trimmed() == target.ip
        && matchesArubaTarget(configPreview->toPlainText(), site, apData))
        return true;
    QMessageBox::warning(this, "Check Aruba target",
        "Go back and verify the site and AP groups, then regenerate the preview.");
    return false;
}

void WizardPage5::initializePage() {
    QString ssid = field("ssid").toString();
    QString vlan = field("vlan").toString();
    QString psk = field("psk").toString();
    QString auth = field("auth").toString();
    int     idx = field("site").toInt();

    QStringList selectedGroups;
    for (int i = 0; i < p4->apTreeWidget->topLevelItemCount(); ++i) {
        QTreeWidgetItem* parent = p4->apTreeWidget->topLevelItem(i);
        for (int j = 0; j < parent->childCount(); ++j) {
            if (parent->child(j)->checkState(0) == Qt::Checked)
                selectedGroups << parent->child(j)->data(0, Qt::UserRole).toString();
        }
    }
    selectedGroups.removeDuplicates();
    selectedGroups.sort();

    // FIX (C++ Code): Uses the shared buildArubaConfig() — no duplicated logic.
    configPreview->setPlainText(
        buildArubaConfig(ssid, vlan, auth, psk,
            idx == Stations ? field("stationsRole").toString() :
            idx == WynnTowers ? field("towersRole").toString() : apData.target(idx).role, false,
            field("splash_page_aruba").toBool(),
            idx, selectedGroups, apData)
    );
}

// ====================================================
// CISCO WIZARD — PAGE 3: CONFIG PREVIEW
// ====================================================

CiscoWizardPage3::CiscoWizardPage3(CiscoWizardPage2* apPage, QString title, QWidget* parent)
    : QWizardPage(parent), p2(apPage)
{
    setTitle(title);
    QVBoxLayout* l = new QVBoxLayout(this);
    configPreview = new QPlainTextEdit(this);
    new ArubaHighlighter(configPreview->document());
    l->addWidget(configPreview);
    setLayout(l);
    setCommitPage(true);
}

void CiscoWizardPage3::initializePage() {
    QStringList selectedGroups;
    for (int i = 0; i < p2->apTreeWidget->topLevelItemCount(); ++i) {
        QTreeWidgetItem* parent = p2->apTreeWidget->topLevelItem(i);
        for (int j = 0; j < parent->childCount(); ++j) {
            if (parent->child(j)->checkState(0) == Qt::Checked)
                selectedGroups << parent->child(j)->data(0, Qt::UserRole).toString();
        }
    }
    selectedGroups.removeDuplicates();
    selectedGroups.sort();

    configPreview->setPlainText(
        buildCiscoWlanConfig(
            field("cisco_ssid").toString().trimmed(),
            field("cisco_vlan").toString().trimmed(),
            field("cisco_psk").toString(),
            field("cisco_wlan_id").toString().trimmed(),
            field("cisco_company").toString().trimmed(),
            field("cisco_removal").toString().trimmed(),
            field("cisco_max_clients").toString().trimmed(),
            ciscoSecurity(field("cisco_no_password").toBool(), field("cisco_splash_page").toBool()),
            selectedGroups
        )
    );
}

// ====================================================
// WIZARD — PAGE 6: Deployment
// ====================================================

WizardPage6::WizardPage6(QPlainTextEdit* preview, ACS_Wynn_Builder* owner, DeploymentOptions options, QString title, QWidget* parent)
    : QWizardPage(parent), wizardOwner(owner), previewOutput(preview), deployComplete(false),
    deployOptions(options), pageTitle(std::move(title))
{
    setTitle(pageTitle);
    QVBoxLayout* l = new QVBoxLayout(this);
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
void WizardPage6::updateDeployProgress(int done, int total) {
    if (!deployProgressBar || total <= 0)
        return;

    if (deployProgressBar->maximum() != total)
        deployProgressBar->setRange(0, total);
    deployProgressBar->setValue(done);
    deployProgressBar->show();
}

void WizardPage6::initializePage() {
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
    if (ip.isEmpty() && deployOptions.useCiscoShellLogin && wizardOwner
        && wizardOwner->hasControllerSessionInMode(true)) {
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

    auto finishWithError = [this](const QString& message) {
        sshLogOutput->appendPlainText(">>> ERROR: " + message);
        deployComplete = true;
        emit completeChanged();
    };

    if (ip.isEmpty()) {
        finishWithError("No controller IP was supplied for this deployment.");
        return;
    }

    auto startWorkerDeploy = [this, ip, user, pass, script]() {
        SshWorker* worker = new SshWorker(ip, user, pass, script, deployOptions, this);
        connect(worker, &SshWorker::updateLog, this, [this](const QString& msg) {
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

    auto runAsyncTrustPreflight = [this, ip, user, pass, script, finishWithError, startWorkerDeploy](std::function<void()> onTrusted) {
        if (hasFreshTrustedControllerPreflight(ip, user, deployOptions)) {
            sshLogOutput->appendPlainText(">>> Reusing recent controller preflight result.");
            onTrusted();
            return;
        }

        sshLogOutput->appendPlainText(">>> Verifying controller reachability and host trust...");

        auto trustResult = std::make_shared<HostTrustProbeResult>();
        QThread* trustThread = QThread::create([trustResult, ip, user, options = deployOptions]() {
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
                    QMessageBox trustPrompt(this);
                    trustPrompt.setIcon(QMessageBox::Warning);
                    trustPrompt.setWindowTitle("Trust Controller Host Key");
                    trustPrompt.setText(QString("Trust this %1 controller?").arg(options.useCiscoShellLogin ? "Cisco" : "Aruba"));
                    trustPrompt.setInformativeText(
                        QString("Controller: %1\nStatus: %2\nSHA-256 fingerprint: %3")
                        .arg(ip, trustResult->stateLabel, trustResult->fingerprint));
                    QPushButton* trustButton = trustPrompt.addButton("Trust", QMessageBox::AcceptRole);
                    trustPrompt.addButton(QMessageBox::Cancel);
                    trustPrompt.exec();

                    if (trustPrompt.clickedButton() != trustButton) {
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
        ControllerSessionManager* manager = wizardOwner->controllerSessionManager();
        pendingScript = script;

        logConnection = connect(manager, &ControllerSessionManager::logMessage, this,
            [this](const QString& msg) {
                sshLogOutput->appendPlainText(msg);
            });

        progressConnection = connect(manager, &ControllerSessionManager::progressChanged, this,
            [this](int done, int total) {
                updateDeployProgress(done, total);
            });

        connectFinishedConnection = connect(manager, &ControllerSessionManager::connectFinished, this,
            [this, manager](bool success, const QString& message) {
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
            [this](bool success, const QString& message) {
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
                QString(deployOptions.useCiscoShellLogin
                    ? ">>> Using the active Cisco session from CONNECT to %1. No new login will be attempted."
                    : ">>> Using the active Aruba session to %1. No new login will be attempted.").arg(ip));
            persistentDeployStarted = true;
            QMetaObject::invokeMethod(manager, "deployPersistent", Qt::QueuedConnection,
                Q_ARG(QString, pendingScript));
            return;
        }

        if (wizardOwner->hasControllerSessionInMode(deployOptions.useCiscoShellLogin)) {
            const QString activeIp = wizardOwner->activeCiscoSessionIp();
            sshLogOutput->appendPlainText(
                QString(">>> The open %1 session is logged in to %2. Closing it and logging in to %3 for this deploy.")
                    .arg(deployOptions.useCiscoShellLogin ? "Cisco" : "Aruba",
                         activeIp.isEmpty() ? QString("another controller") : activeIp,
                         ip));
        }

        runAsyncTrustPreflight([this, manager, ip, user, pass]() {
            waitingForPersistentConnect = true;
            QMetaObject::invokeMethod(manager, "connectPersistent", Qt::QueuedConnection,
                Q_ARG(QString, ip),
                Q_ARG(QString, user),
                Q_ARG(QString, pass),
                Q_ARG(bool, deployOptions.useCiscoShellLogin), Q_ARG(bool, deployOptions.keyboardInteractive));
            });
        return;
    }

    runAsyncTrustPreflight(startWorkerDeploy);
}

bool WizardPage6::isComplete() const { return deployComplete; }
bool WizardPage6::validatePage() { return true; }

// ====================================================
// MAIN WINDOW
// ====================================================

ACS_Wynn_Builder::ACS_Wynn_Builder(QWidget* parent)
    : QMainWindow(parent), ui(new Ui::ACS_Wynn_BuilderClass)
{
    loadWorkspaceFonts();
    ui->setupUi(this);
    setWindowIcon(QIcon(":/logo.png"));
    setWindowTitle("ACS Hotel WiFi Builder");
    const QRect available = screen() ? screen()->availableGeometry() : QRect(0, 0, 1280, 720);
    const int targetWidth = qBound(860, available.width() - 28, 1220);
    const int targetHeight = qBound(560, available.height() - 46, 740);
    resize(targetWidth, targetHeight);
    setMinimumSize(860, 560);
    setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
    applyWorkspaceTheme();

    this->setWindowFlags(Qt::Window
        | Qt::WindowSystemMenuHint
        | Qt::WindowMinimizeButtonHint
        | Qt::WindowMaximizeButtonHint
        | Qt::WindowCloseButtonHint);

    if (ui->titleBar)
        ui->titleBar->hide();
    if (ui->btn_close)
        connect(ui->btn_close, &QPushButton::clicked, this, &QWidget::close);
    if (ui->btn_minimize)
        connect(ui->btn_minimize, &QPushButton::clicked, this, &QWidget::showMinimized);

    if (ui->mainLayout) {
        ui->mainLayout->setContentsMargins(0, 0, 0, 0);
        ui->mainLayout->setSpacing(0);
    }

    auto detachWidgetFromLayout = [&](QLayout* layout, QWidget* widget, const auto& self) -> bool {
        if (!layout || !widget)
            return false;

        for (int i = 0; i < layout->count(); ++i) {
            QLayoutItem* item = layout->itemAt(i);
            if (!item)
                continue;

            if (item->widget() == widget) {
                layout->removeWidget(widget);
                return true;
            }

            if (QLayout* childLayout = item->layout()) {
                if (self(childLayout, widget, self))
                    return true;
            }
        }

        return false;
    };

    ui->text_output->setLineWrapMode(QPlainTextEdit::NoWrap);
    ui->text_output->setAccessibleName("Configuration preview and output");
    ui->text_output->document()->setDocumentMargin(0);
    ui->btn_open_mremote->hide();
    ui->btn_wizard->hide();

    // Script creation stays with the form. Copy and deploy act on the editor.
    auto* actionPanelFrame = new QFrame(this);
    actionPanelFrame->setObjectName("formFooter");
    auto* actions = new QHBoxLayout(actionPanelFrame);
    actions->setContentsMargins(22, 4, 22, 8);
    actions->setSpacing(8);
    actions->addWidget(ui->btn_reset);
    actions->addStretch();
    actions->addWidget(ui->btn_remove);
    actions->addWidget(ui->btn_generate);
    actions->addWidget(ui->btn_generate_cisco);

    auto* outputPanel = new QFrame(this);
    outputPanel->setObjectName("outputPanel");
    auto* outputPanelLayout = new QVBoxLayout(outputPanel);
    outputPanelLayout->setContentsMargins(14, 9, 14, 4);
    outputPanelLayout->setSpacing(12);
    auto* outputHeader = new QHBoxLayout;
    outputTitleLabel = new QLabel("Live preview", outputPanel);
    outputTitleLabel->setWordWrap(true);
    outputTitleLabel->setObjectName("panelTitle");
    outputHeader->addWidget(outputTitleLabel);
    outputHeader->addStretch();
    ui->btn_copy->setIcon(QIcon(":/copy.svg"));
    outputHeader->addWidget(ui->btn_copy);
    outputPanelLayout->addLayout(outputHeader);
    outputPanelLayout->addWidget(sectionRule());

    // Deployment progress. Hidden until a deploy actually reports progress, so
    // the preview panel looks exactly as it does today the rest of the time.
    deployProgressBar = new QProgressBar(outputPanel);
    deployProgressBar->setObjectName("deployProgressBar");
    deployProgressBar->setRange(0, 100);
    deployProgressBar->setValue(0);
    deployProgressBar->setTextVisible(true);
    deployProgressBar->setFormat("Deploying  %v / %m commands");
    deployProgressBar->setMaximumHeight(16);
    deployProgressBar->hide();
    outputPanelLayout->addWidget(deployProgressBar);

    if (ui->text_output)
        ui->mainLayout->removeWidget(ui->text_output);
    outputPanelLayout->addWidget(ui->text_output, 1);
    // The controller connection and editor independently enable deployment.
    // Keep a preview, validation error or log out of the deployment path.
    auto* deployRow = new QWidget(outputPanel);
    auto* outputActions = new QHBoxLayout(deployRow);
    outputActions->setContentsMargins(0, 0, 0, 0);
    outputActions->addStretch();
    outputActions->addWidget(ui->btn_deploy);
    ui->btn_deploy->setAccessibleName("Deploy");
    outputPanelLayout->addWidget(sectionRule());
    outputPanelLayout->addWidget(deployRow);
    connect(ui->text_output, &QPlainTextEdit::textChanged, deployRow, [this, deployRow]() {
        const auto* document = ui->text_output->document();
        const auto firstLine = document->firstBlock().text();
        const bool pasted = document->isModified() && !firstLine.contains('\t')
            && (firstLine.startsWith("!") || firstLine.startsWith("cd ")
                || firstLine.startsWith("change-config-node ") || firstLine.startsWith("config "));
        const bool script = !document->isEmpty() && !firstLine.startsWith("! ERROR:")
            && (document->property("script").toBool() || pasted);
#ifdef ACS_QA_BUILD
        Q_UNUSED(script);
        deployRow->setEnabled(false);
#else
        const bool cisco = modeTabs && modeTabs->currentIndex()==1;
        const bool validMode = cisco
            ? !ui->text_output->toPlainText().contains("! TARGET SITE:", Qt::CaseInsensitive)
            : ui->siteTabs->currentIndex()!=WynnTowers
                || (document->property("script").toBool()
                    && document->property("generatedHash").toByteArray()==QCryptographicHash::hash(
                        ui->text_output->toPlainText().toUtf8(),QCryptographicHash::Sha256));
        deployRow->setEnabled(script && validMode);
#endif
    });

    // FIX (Architecture): Two separate QNetworkAccessManagers so the
    // version-check finished signal never fires for download replies.
    versionCheckManager = new QNetworkAccessManager(this);
    downloadManager = new QNetworkAccessManager(this);
    connect(versionCheckManager, &QNetworkAccessManager::finished,
        this, &ACS_Wynn_Builder::onVersionCheckComplete);

    ui->entry_vlan->setValidator(new QIntValidator(1, 4094, this));
    ui->entry_path->setReadOnly(true);
    ui->entry_path->setToolTip("Controller configuration path is managed by site policy.");
    ui->entry_vlan->setPlaceholderText("1-4094 (optional)");
    ui->entry_ip->setAccessibleName("Controller IP");
    ui->entry_psk->setPlaceholderText("At least 8 characters");
    auto* controllerHeading = new QHBoxLayout;
    controllerHeading->setSpacing(12);
    ui->gridLayoutSSH->removeWidget(ui->controllerTitle);
    controllerHeading->addWidget(ui->controllerTitle);
    controllerHeading->addWidget(sectionRule(), 1);
    ui->gridLayoutSSH->addLayout(controllerHeading, 0, 0, 1, 3);
    ui->gridLayoutSSH->setContentsMargins(0, 0, 0, 0);
    ui->gridLayoutSSH->setHorizontalSpacing(12);
    ui->gridLayoutSSH->setVerticalSpacing(5);
    configurePasswordField(ui->entry_ssh_pass, PasswordKind::Controller);
    auto* network = ui->gridLayout1;
    network->setContentsMargins(0, 4, 0, 0);
    network->setVerticalSpacing(5);
    network->setHorizontalSpacing(12);
    stationsRole = createStationsRolePicker(ui->card1);
    network->addWidget(stationsRole, 6, 1);
    stationsRole->hide();
    connect(stationsRole, &QComboBox::currentTextChanged, this, &ACS_Wynn_Builder::updateLivePreview);
    towersRole = createTowersRolePicker(ui->card1);
    network->addWidget(towersRole, 6, 1);
    towersRole->hide();
    connect(towersRole, &QComboBox::currentTextChanged, this, &ACS_Wynn_Builder::updateLivePreview);
    chkHideSsid = new QCheckBox("Hide SSID", ui->card1);
    chkArubaSplashPage = new QCheckBox("Splash page (open WLAN)", ui->card1);
    network->removeWidget(ui->entry_psk);
    auto* passRow = wlanPasswordRow(ui->entry_psk, chkArubaNoPassword, chkArubaSplashPage, ui->combo_auth);
    network->addLayout(passRow, 4, 1);
    passRow->removeWidget(chkArubaNoPassword);
    auto* options = new QHBoxLayout;
    options->setContentsMargins(0, 4, 0, 0);
    options->setSpacing(10);
    options->addWidget(chkHideSsid);
    options->addWidget(chkArubaNoPassword);
    options->addWidget(chkArubaSplashPage);
    options->addStretch();
    network->addLayout(options, 7, 0, 1, 2);
    network->removeWidget(ui->networkTitle);
    auto* networkHeading = new QHBoxLayout;
    networkHeading->setSpacing(12);
    networkHeading->addWidget(ui->networkTitle);
    networkHeading->addWidget(sectionRule(), 1);
    network->addLayout(networkHeading, 0, 0, 1, 2);
#ifndef ACS_ROOM_WORKFLOW
    towersAction=new QComboBox(ui->card1);
    towersAction->setObjectName("towersAction");
    towersAction->setAccessibleName("Towers script type");
    towersAction->addItems({"Create WLAN","Link existing WLAN","Create group only"});
    networkHeading->addWidget(towersAction);
    towersExisting=new QLineEdit(ui->card1);
    towersExisting->setObjectName("towersExisting");
    towersExisting->setAccessibleName("Existing virtual AP profile");
    towersExisting->setPlaceholderText("Exact virtual AP profile name");
    network->addWidget(towersExisting,2,0,1,2);

    towersGroupRow=new QWidget;
    auto* groupRow=new QHBoxLayout(towersGroupRow);
    groupRow->setContentsMargins(0,0,0,0);
    groupRow->setSpacing(12);
    towersGroup=new QLineEdit(towersGroupRow);
    towersGroup->setObjectName("customAcsGroup");
    towersGroup->setClearButtonEnabled(true);
    towersGroup->setToolTip("Enter a customer name or the full ACS_ group name. Use letters, numbers, hyphens and underscores.");
    auto* label=new QLabel("Custom ACS group",towersGroupRow);
    label->setObjectName("fieldCaption");
    label->setBuddy(towersGroup);
    groupRow->addWidget(label);
    groupRow->addWidget(towersGroup,1);
    connect(towersAction,&QComboBox::currentIndexChanged,this,[this](int action){
        if (action==GroupOnly && tree_towers) {
            QSignalBlocker guard(tree_towers);
            for (int i=0;i<tree_towers->topLevelItemCount();++i) {
                auto *category=tree_towers->topLevelItem(i);
                for (int j=0;j<category->childCount();++j)
                    category->child(j)->setCheckState(0,Qt::Unchecked);
            }
        }
        updateLivePreview();
    });
    connect(towersGroup,&QLineEdit::textChanged,this,&ACS_Wynn_Builder::updateLivePreview);
    connect(towersExisting,&QLineEdit::textChanged,this,&ACS_Wynn_Builder::updateLivePreview);
#endif
    {
    #ifdef ACS_QA_BUILD
    QSettings settings("ACS",qaSettingsName);
#else
    QSettings settings("ACS", "ACS Tool");
#endif
        mRemoteExecutablePath = settings.value("mremote/exe_path").toString();
    }
    loadApGroupsFromJson();
    auto* towersTab = new QWidget(ui->siteTabs);
    ui->siteTabs->addTab(towersTab, siteDisplayName(WynnTowers));
    tree_towers = new QTreeWidget(towersTab);
    tree_towers->hide();
    if (apData.towers.ip.isEmpty()) {
        ui->siteTabs->setTabEnabled(WynnTowers, false);
        ui->siteTabs->setTabToolTip(WynnTowers, "Check the wynn_towers settings in ap_groups.json.");
    }
    connect(ui->entry_role, &QLineEdit::textEdited, this, [this](const QString& role) {
        if (ui->siteTabs->currentIndex() == WynnEncore)
            arubaWynnRole = role;
    });

    modeTabs = new QTabBar(this);
    modeTabs->setObjectName("modeSwitcher");
    modeTabs->addTab("Aruba");
    modeTabs->addTab("Cisco");
    modeTabs->setTabToolTip(0, "Aruba controller mode (HPE Aruba WLAN configuration).");
    modeTabs->setTabToolTip(1, "Cisco controller mode (Cisco WLC WLAN configuration).");
    modeTabs->setExpanding(false);
    modeTabs->setDocumentMode(true);
    modeTabs->setDrawBase(false);
    modeTabs->setUsesScrollButtons(false);
    connect(modeTabs, &QTabBar::currentChanged, this, &ACS_Wynn_Builder::on_modeTabs_currentChanged);

    auto *workspace = new MidnightWorkspace(ui->centralWidget);
    auto *toolbar = workspace->header;
    auto *nav = workspace->navigation;
    auto* vendorSwitch = new QFrame(toolbar);
    vendorSwitch->setObjectName("vendorSwitch");
    auto* vendorLayout = new QHBoxLayout(vendorSwitch);
    vendorLayout->setContentsMargins(2, 2, 2, 2);
    vendorLayout->addWidget(modeTabs);
    nav->addWidget(vendorSwitch,0,Qt::AlignHCenter);
    nav->addSpacing(6);
    // Keep the existing site model and its target/session handlers authoritative.
    ui->mainLayout->removeWidget(ui->siteTabs);
    ui->siteTabs->hide();
    auto *sites = new QWidget;
    auto *links = new QVBoxLayout(sites);
    links->setContentsMargins(0,0,0,0);
    links->setSpacing(5);
    auto *siteButtons = new QButtonGroup(sites);
    for (int i=0; i<ui->siteTabs->count(); ++i) {
        auto *button = new QPushButton(siteDisplayName(i).replace("&","&&"));
        button->setObjectName("siteLink");
        button->setCheckable(true);
        button->setEnabled(ui->siteTabs->isTabEnabled(i));
        button->setToolTip(ui->siteTabs->tabToolTip(i));
        links->addWidget(button);
        siteButtons->addButton(button,i);
    }
    connect(siteButtons,&QButtonGroup::idClicked,ui->siteTabs,&QTabWidget::setCurrentIndex);
    nav->addWidget(sites);
    nav->addStretch();
    auto *importOrder=new QAction("Import order",this);
    importOrder->setObjectName("importOrder");
    importOrder->setShortcut(QKeySequence("Ctrl+I"));
    addAction(importOrder);
    auto *statistics=new QPushButton("Statistics",sites);
    statistics->setObjectName("statistics");
    links->addWidget(statistics);
    connect(statistics,&QPushButton::clicked,this,[this]{
        if (controllerDeploying || controllerTrustThread || pendingPersistentDeploy || ui->btn_deploy->text()=="Deploying...") {
            statusBar()->showMessage("Wait for the active deployment to finish.",5000);
            return;
        }
        auto targets=statisticsTargets(apData);
        auto &stations=targets[Stations];
        if (modeTabs->currentIndex()==0 && ui->siteTabs->currentIndex()==Stations) {
            stations.suggestedUser=ui->entry_user->text().trimmed();
            if (!ciscoSessionUser.isEmpty() && (stations.suggestedUser.isEmpty() || stations.suggestedUser==ciscoSessionUser)
                && hasActiveControllerSession(false,stations.ip,ciscoSessionUser))
                stations.activeUser=ciscoSessionUser;
        }
        auto trust=[](QWidget *parent,const Statistics::Target &target,const QString &user,QString *error){
#if defined(ACS_QA_BUILD) || defined(ACS_FORM_CHECKS)
            Q_UNUSED(parent)
            Q_UNUSED(target)
            Q_UNUSED(user)
            *error="Offline checks cannot connect to controllers.";
            return false;
#else
            DeploymentOptions options;
            options.useCiscoShellLogin=target.cisco;
            return ensureTrustedHost(parent,target.ip,user,options,error);
#endif
        };
        // Only the Stations reader lives across refreshes. Use the existing
        // SSH thread to serialize access to a borrowed transport. The modal
        // panel joins its request thread before the reader is released.
        auto *stationsReader=new ControllerSessionManager();
        stationsReader->moveToThread(persistentSessionThread);
        auto read=[stationsReader,deployment=persistentSessionManager](const Statistics::Target &target,
                const QString &user,const QString &pass,Statistics::SignIn signIn) {
            auto *request=QThread::currentThread();
            if (!target.stations) {
                ControllerSessionManager reader;
                return reader.readStatistics(target,user,pass,signIn,request);
            }
            Statistics::Snapshot result;
            if (!QMetaObject::invokeMethod(stationsReader,[&]{
                if (!request->isInterruptionRequested())
                    result=stationsReader->readStatistics(target,user,pass,signIn,request,deployment);
            },Qt::BlockingQueuedConnection))
                result.error="The Stations session is unavailable.";
            return result;
        };
        Statistics::show(this,targets,modeTabs->currentIndex()==1 ? 3 : ui->siteTabs->currentIndex(),
                         trust,read,[stationsReader]{
            QMetaObject::invokeMethod(stationsReader,&ControllerSessionManager::disconnectPersistent,Qt::QueuedConnection);
        });
        stationsReader->deleteLater();
    });
#ifdef ACS_AIRWAVE
    auto *reports = new QPushButton("AirWave Reports",sites);
    reports->setObjectName("airWaveReports");
    // This is an action, not a fourth deployment target.
    links->addWidget(reports);
    connect(reports,&QPushButton::clicked,this,[this] {
        if (modeTabs->currentIndex()!=0) return;
        if (controllerTrustThread || pendingPersistentDeploy || ui->btn_deploy->text()=="Deploying...") {
            statusBar()->showMessage("Wait for the active deployment to finish.",5000);
            return;
        }
        AirWave::chooseController(this);
    });
#endif
#ifdef ACS_ROOM_TESTING
    auto *roomButton=new QPushButton("Room WiFi",toolbar);
    roomButton->setObjectName("roomWifiButton");
    roomButton->setToolTip("Look up rooms, review WLANs and move or restore checked access points.");
    workspace->setHeaderAction(roomButton,Qt::AlignLeft);
    auto roomVisibility=[this,roomButton] {
        roomButton->setVisible(modeTabs->currentIndex()==0 && ui->siteTabs->currentIndex()==WynnTowers);
    };
    connect(modeTabs,&QTabBar::currentChanged,this,roomVisibility);
    connect(ui->siteTabs,&QTabWidget::currentChanged,this,roomVisibility);
    roomVisibility();
    connect(roomButton,&QPushButton::clicked,this,[this]{
        if (controllerTrustThread || pendingPersistentDeploy || ui->btn_deploy->text()=="Deploying...") {
            statusBar()->showMessage("Wait for the active deployment to finish.",5000);
            return;
        }
        showRoomSuite(this,apData.towers.ip,apData.towers.path);
        updateLivePreview();
    });
#endif
    const auto openOrder=[this](const QImage &screenshot){
        const bool cisco=modeTabs->currentIndex()==1;
        const int site=ui->siteTabs->currentIndex();
        const bool towers=!cisco && site==WynnTowers;
#ifdef ACS_ROOM_WORKFLOW
        if (towers) return;
#else
        if (towers && towersAction->currentIndex()!=NewWlan) return;
#endif
        auto *tree=cisco?tree_cisco_wynn:activeArubaTree();
        if (!tree) return;
        OrderImport::VenueCatalog catalog;
        QMap<QString,QCheckBox*> areas;
        const QMap<QString,QStringList> stationAreas{
            {"Red Rock",apData.redRock},{"GVR",apData.gvr},{"Durango",apData.durango}};
        const QMap<QString,QStringList> wynnAreas{
            {"Legacy",apData.wynnLegacy},{"Encore",apData.encoreMain},{"Expansion",apData.wynnExpansion}};
        const bool wynnMode=cisco || site==WynnEncore;
        catalog.otherAreas=wynnMode?stationAreas:wynnAreas;
        catalog.otherTab=wynnMode?"Aruba > Stations Casinos":"Aruba > Wynn & Encore or Cisco";
        if (!cisco && site==Stations) {
            areas={{"Red Rock",ui->chk_s_redrock},{"GVR",ui->chk_s_gvr},{"Durango",ui->chk_s_durango}};
            catalog.buyouts=stationAreas;
        } else if (!towers) {
            areas={{"Legacy",cisco?chk_cisco_legacy:ui->chk_wynn_legacy},
                   {"Encore",cisco?chk_cisco_encore:ui->chk_encore_conv},
                   {"Expansion",cisco?chk_cisco_expansion:ui->chk_wynn_exp}};
            catalog.buyouts=wynnAreas;
        }
        catalog.selectedCount=(cisco?getCiscoWynnApGroups():getSelectedGroups()).size();
        QList<QTreeWidgetItem*> items;
        for (int i=0;i<tree->topLevelItemCount();++i) {
            auto *parent=tree->topLevelItem(i);
            for (int j=0;j<parent->childCount();++j) {
                auto *item=parent->child(j);
                // A venue match must never choose a shared Towers group.
                if (!towers) catalog.rooms.insert(item->data(0,Qt::UserRole).toString(),item->text(0));
                items<<item;
            }
        }
        OrderImport::Order order;
        if (!OrderImport::review(this,cisco?QString("Cisco"):siteDisplayName(site),cisco,order,catalog,screenshot)) return;
        if (cisco!=(modeTabs->currentIndex()==1) || site!=ui->siteTabs->currentIndex()) return;
        // Replace both kinds of selection together. An old buyout must never
        // silently expand a new single-room order.
        if (!order.coverage.keepCurrent) {
            QSignalBlocker block(tree);
#ifndef ACS_ROOM_WORKFLOW
            if (towers) towersGroup->clear();
#endif
            for (auto *item:items)
                item->setCheckState(0,order.coverage.groups.contains(item->data(0,Qt::UserRole).toString())
                    ? Qt::Checked:Qt::Unchecked);
            for (auto it=areas.cbegin();it!=areas.cend();++it) {
                QSignalBlocker quiet(it.value());
                it.value()->setChecked(order.coverage.buyouts.contains(it.key()));
            }
        }
        if (cisco) {
            chkCiscoSplashPage->setChecked(false);
            chkCiscoNoPassword->setChecked(false);
            ciscoCompanyName->setText(order.company);
            ciscoRemovalDate->setText(order.removal);
            ciscoMaxClients->setText(order.devices);
            ciscoSsid->setText(order.ssid);
            ciscoPassword->setText(order.password);
        } else {
            chkArubaSplashPage->setChecked(false);
            chkArubaNoPassword->setChecked(false);
            ui->combo_auth->setCurrentText("WPA2-PSK");
            ui->entry_essid->setText(order.ssid);
            ui->entry_psk->setText(order.password);
        }
#ifndef ACS_ROOM_WORKFLOW
        if (towers) syncTowersForm();
#endif
        revalidateInlineFields();
        updateLivePreview();
        statusBar()->showMessage(!order.coverage.matched() && !order.coverage.keepCurrent
            ? "Order applied. Select AP groups manually and verify the VLAN."
            : "Order applied. Verify the selected controller, VLAN and AP groups before generating.",8000);
    };
    connect(importOrder,&QAction::triggered,this,[openOrder]{openOrder({});});
    qApp->installEventFilter(new ScreenshotPasteFilter(this,importOrder,openOrder));
    auto* version = new QLabel("v" + installedVersionLabel(), toolbar);
    version->setObjectName("secondary");
    version->setAlignment(Qt::AlignCenter);
    version->setWordWrap(true);
    auto *wifiAnalyzer = new QPushButton("WiFi analyzer", toolbar);
    wifiAnalyzer->setObjectName("wifiAnalyzer");
    wifiAnalyzer->setToolTip("Inspect nearby radios, signal history and channel overlap");
    wifiAnalyzer->setMinimumHeight(32);
    wifiAnalyzer->setStyleSheet(
        "QPushButton#wifiAnalyzer {"
        " background-color: #113556;"
        " border: 1px solid #3979A8;"
        " color: #c2edff;"
        " border-radius: 7px;"
        " font-weight: 600;"
        "}"
        "QPushButton#wifiAnalyzer:hover {"
        " background-color: #194b72;"
        "}");
    nav->addWidget(wifiAnalyzer);
    connect(wifiAnalyzer, &QPushButton::clicked, this, [this]{ Wifi::showLab(this); });
    btnUpdateApp = new QPushButton("Update app", toolbar);
    btnUpdateApp->setObjectName("btn_update_app");
    btnUpdateApp->setToolTip("Choose a release to install in this folder.");
#ifdef ACS_QA_BUILD
    version->setText(version->text()+"    QA / read only");
    btnUpdateApp->hide();
    ui->btn_deploy->setToolTip("Controller changes are disabled in this QA build.");
#else
    nav->addWidget(btnUpdateApp);
#endif
    nav->addWidget(version);
    connect(btnUpdateApp, &QPushButton::clicked, this, &ACS_Wynn_Builder::on_btn_update_app_clicked);

    apGroupSelectorFrame = new QFrame(this);
    apGroupSelectorFrame->setObjectName("apGroupSelectorFrame");
    QHBoxLayout* apGroupSelectorLayout = new QHBoxLayout(apGroupSelectorFrame);
    apGroupSelectorLayout->setContentsMargins(0, 9, 0, 0);
    apGroupSelectorLayout->setSpacing(10);
    auto* groupTitle = new QLabel("AP groups", apGroupSelectorFrame);
    groupTitle->setObjectName("panelTitle");
    apGroupSelectorLayout->addWidget(groupTitle);
    apGroupSummaryLabel = new QLabel(apGroupSelectorFrame);
    apGroupSummaryLabel->setObjectName("secondary");
    apGroupSelectorLayout->addWidget(apGroupSummaryLabel, 1);
    btnSelectApGroups = new QPushButton("Select groups", apGroupSelectorFrame);
    apGroupSelectorLayout->addWidget(btnSelectApGroups);
    connect(btnSelectApGroups, &QPushButton::clicked, this, &ACS_Wynn_Builder::on_btn_select_ap_groups_clicked);

    buyoutOptionsFrame = new QFrame(this);
    buyoutOptionsFrame->setObjectName("buyoutOptionsFrame");
    QVBoxLayout* buyoutOptionsFrameLayout = new QVBoxLayout(buyoutOptionsFrame);
    buyoutOptionsFrameLayout->setContentsMargins(0, 0, 0, 0);
    buyoutOptionsFrameLayout->setSpacing(0);

    auto createBuyoutRow = [&](QWidget*& rowWidget) {
        rowWidget = new QWidget(buyoutOptionsFrame);
        QHBoxLayout* rowLayout = new QHBoxLayout(rowWidget);
        rowLayout->setContentsMargins(0, 0, 0, 0);
        rowLayout->setSpacing(10);
        buyoutOptionsFrameLayout->addWidget(rowWidget);
        return rowLayout;
        };

    QHBoxLayout* wynnBuyoutRowLayout = createBuyoutRow(wynnBuyoutOptionsRow);
    detachWidgetFromLayout(ui->mainLayout, ui->chk_wynn_legacy, detachWidgetFromLayout);
    detachWidgetFromLayout(ui->mainLayout, ui->chk_encore_conv, detachWidgetFromLayout);
    detachWidgetFromLayout(ui->mainLayout, ui->chk_wynn_exp, detachWidgetFromLayout);
    wynnBuyoutRowLayout->addWidget(ui->chk_wynn_legacy);
    wynnBuyoutRowLayout->addWidget(ui->chk_encore_conv);
    wynnBuyoutRowLayout->addWidget(ui->chk_wynn_exp);
    wynnBuyoutRowLayout->addStretch(1);

    QHBoxLayout* stationsBuyoutRowLayout = createBuyoutRow(stationsBuyoutOptionsRow);
    detachWidgetFromLayout(ui->mainLayout, ui->chk_s_redrock, detachWidgetFromLayout);
    detachWidgetFromLayout(ui->mainLayout, ui->chk_s_gvr, detachWidgetFromLayout);
    detachWidgetFromLayout(ui->mainLayout, ui->chk_s_durango, detachWidgetFromLayout);
    stationsBuyoutRowLayout->addWidget(ui->chk_s_redrock);
    stationsBuyoutRowLayout->addWidget(ui->chk_s_gvr);
    stationsBuyoutRowLayout->addWidget(ui->chk_s_durango);
    stationsBuyoutRowLayout->addStretch(1);

    createBuyoutRow(ciscoBuyoutOptionsRow);
    buyoutOptionsFrameLayout->addStretch(0);

    ciscoFrame = new QFrame(this);
    ciscoFrame->setObjectName("ciscoFrame");
    QVBoxLayout* ciscoLayout = new QVBoxLayout(ciscoFrame);
    ciscoLayout->setContentsMargins(0, 0, 0, 0);
    ciscoLayout->setSpacing(4);

    QLabel* ciscoDetailsHeader = new QLabel("Wireless network", ciscoFrame);
    ciscoDetailsHeader->setObjectName("panelTitle");
    auto* ciscoNetworkRow = new QHBoxLayout;
    ciscoNetworkRow->setSpacing(12);
    ciscoNetworkRow->addWidget(ciscoDetailsHeader);
    ciscoNetworkRow->addWidget(sectionRule(), 1);
    ciscoLayout->addLayout(ciscoNetworkRow);

    ciscoDetailsFrame = new QFrame(ciscoFrame);
    QGridLayout* ciscoDetailsLayout = new QGridLayout(ciscoDetailsFrame);
    ciscoDetailsLayout->setContentsMargins(0, 0, 0, 0);
    ciscoDetailsLayout->setHorizontalSpacing(12);
    ciscoDetailsLayout->setVerticalSpacing(4);

    auto addCiscoField = [&](int row, int column, const QString& labelText, QLineEdit*& field, const QString& placeholder) {
        QLabel* label = new QLabel(labelText, ciscoDetailsFrame);
        label->setObjectName("fieldCaption");
        field = new QLineEdit(ciscoDetailsFrame);
        field->setPlaceholderText(placeholder);
        label->setBuddy(field);
        ciscoDetailsLayout->addWidget(label, row * 2, column);
        ciscoDetailsLayout->addWidget(field, row * 2 + 1, column);
    };

    addCiscoField(0, 0, "Company", ciscoCompanyName, {});
    addCiscoField(0, 1, "Removal date", ciscoRemovalDate, "MM/DD/YYYY");

    // Removal date stays a free-text QLineEdit so the exact string handed to
    // buildCiscoWlanConfig() is unchanged. The calendar button beside it only
    // writes text back in the placeholder's MM/DD/YYYY format.
    {
        ciscoDetailsLayout->removeWidget(ciscoRemovalDate);
        QWidget* removalDateRow = new QWidget(ciscoDetailsFrame);
        QHBoxLayout* removalDateLayout = new QHBoxLayout(removalDateRow);
        removalDateLayout->setContentsMargins(0, 0, 0, 0);
        removalDateLayout->setSpacing(4);
        ciscoRemovalDate->setParent(removalDateRow);
        removalDateLayout->addWidget(ciscoRemovalDate, 1);

        ciscoRemovalDateButton = new QToolButton(removalDateRow);
        ciscoRemovalDateButton->setObjectName("removalDateButton");
        ciscoRemovalDateButton->setIcon(QIcon(":/calendar.svg"));
        ciscoRemovalDateButton->setAccessibleName("Pick removal date");
        ciscoRemovalDateButton->setToolTip("Pick the removal date from a calendar.");
        ciscoRemovalDateButton->setCursor(Qt::PointingHandCursor);
        ciscoRemovalDateButton->setFocusPolicy(Qt::StrongFocus);
        ciscoRemovalDateButton->setAutoRaise(true);
        removalDateLayout->addWidget(ciscoRemovalDateButton, 0);
        connect(ciscoRemovalDateButton, &QToolButton::clicked, this, &ACS_Wynn_Builder::showRemovalDatePicker);

        ciscoDetailsLayout->addWidget(removalDateRow, 1, 1);
    }

    addCiscoField(1, 0, "SSID", ciscoSsid, {});
    addCiscoField(1, 1, "WLAN ID", ciscoWlanId, "1-512");
    addCiscoField(2, 0, "Passphrase", ciscoPassword, "At least 8 characters");
    ciscoPassword->setObjectName("ciscoPassword");
    addCiscoField(2, 1, "Max clients", ciscoMaxClients, "10");
    chkCiscoSplashPage = new QCheckBox("Splash page (open WLAN)", ciscoDetailsFrame);
    ciscoDetailsLayout->removeWidget(ciscoPassword);
    auto* ciscoPassRow = wlanPasswordRow(ciscoPassword, chkCiscoNoPassword, chkCiscoSplashPage);
    ciscoDetailsLayout->addLayout(ciscoPassRow, 5, 0);
    ciscoPassRow->removeWidget(chkCiscoNoPassword);
    ciscoDetailsLayout->addWidget(chkCiscoNoPassword, 6, 1);
    ciscoDetailsLayout->addWidget(chkCiscoSplashPage, 7, 1);

    QLabel* ciscoVlanLabel = new QLabel("VLAN or interface", ciscoDetailsFrame);
    ciscoVlanLabel->setObjectName("fieldCaption");
    ciscoVlan = new QComboBox(ciscoDetailsFrame);
    ciscoVlan->setEditable(true);
    ciscoVlan->setInsertPolicy(QComboBox::NoInsert);
    ciscoVlan->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    ciscoVlan->setMinimumContentsLength(10);
    ciscoVlanLabel->setBuddy(ciscoVlan);
    ciscoDetailsLayout->addWidget(ciscoVlanLabel, 6, 0);
    ciscoDetailsLayout->addWidget(ciscoVlan, 7, 0);

    btnCheckWlanIds = new QPushButton("Check WLAN IDs", ciscoFrame);
    ciscoNetworkRow->addWidget(btnCheckWlanIds);
    connect(btnCheckWlanIds, &QPushButton::clicked, this, &ACS_Wynn_Builder::on_btn_check_wlan_ids_clicked);

    chk_cisco_legacy = new QCheckBox("Legacy buyout", ciscoDetailsFrame);
    chk_cisco_encore = new QCheckBox("Encore buyout", ciscoDetailsFrame);
    chk_cisco_expansion = new QCheckBox("Expansion buyout", ciscoDetailsFrame);
    if (QHBoxLayout* rowLayout = qobject_cast<QHBoxLayout*>(ciscoBuyoutOptionsRow ? ciscoBuyoutOptionsRow->layout() : nullptr)) {
        rowLayout->addWidget(chk_cisco_legacy);
        rowLayout->addWidget(chk_cisco_encore);
        rowLayout->addWidget(chk_cisco_expansion);
        rowLayout->addStretch(1);
    }

    search_cisco_wynn = new QLineEdit(this);
    search_cisco_wynn->setPlaceholderText("Search Cisco AP Groups...");

    tree_cisco_wynn = new QTreeWidget(this);
    tree_cisco_wynn->setHeaderHidden(true);
    tree_cisco_wynn->setMinimumHeight(92);
    ciscoDetailsLayout->setColumnStretch(0, 1);
    ciscoDetailsLayout->setColumnStretch(1, 1);
    ciscoLayout->addWidget(ciscoDetailsFrame);

    ciscoLoginFrame = new QFrame(this);
    ciscoLoginFrame->setObjectName("ciscoLoginFrame");
    QVBoxLayout* ciscoLoginLayout = new QVBoxLayout(ciscoLoginFrame);
    ciscoLoginLayout->setContentsMargins(0, 0, 0, 0);
    ciscoLoginLayout->setSpacing(5);

    auto* connectionHeading = new QHBoxLayout;
    auto* ciscoConnectHeader = new QLabel("Controller", ciscoLoginFrame);
    ciscoConnectHeader->setObjectName("panelTitle");
    connectionHeading->addWidget(ciscoConnectHeader);
    ciscoConnectionStatusLabel = new QLabel(ciscoLoginFrame);
    ciscoConnectionStatusLabel->setWordWrap(true);
    ciscoConnectionStatusLabel->setObjectName("ciscoConnectionStatusLabel");
    connectionHeading->addSpacing(6);
    connectionHeading->addWidget(ciscoConnectionStatusLabel, 1);
    ciscoLoginLayout->addLayout(connectionHeading);

    auto* connection = new QGridLayout;
    connection->setHorizontalSpacing(8);
    connection->setVerticalSpacing(5);
    auto addLogin = [&](int column, const QString& title, QLineEdit*& field) {
        auto* label = new QLabel(title, ciscoLoginFrame);
        label->setObjectName("fieldCaption");
        field = new QLineEdit(ciscoLoginFrame);
        label->setBuddy(field);
        connection->addWidget(label, 0, column);
        connection->addWidget(field, 1, column);
        connection->setColumnStretch(column, 1);
    };
    addLogin(0, "Controller IP", ciscoControllerIpField);
    ciscoControllerIpField->setMinimumWidth(128);
    addLogin(1, "Username", ciscoControllerUserField);
    addLogin(2, "Password", ciscoControllerPassField);
    configurePasswordField(ciscoControllerPassField, PasswordKind::Controller);
    connection->addWidget(ui->btn_test_ssh, 1, 3);
    ciscoLoginLayout->addLayout(connection);

    ciscoWlanId->setValidator(new QIntValidator(1, 512, this));
    ciscoMaxClients->setValidator(new QIntValidator(1, 5000, this));
    if (ciscoVlan->lineEdit()) {
        ciscoVlan->lineEdit()->setValidator(new QIntValidator(1, 4094, this));
    }
    QStringList interfaceOptions = apData.ciscoInterfaces;
    for (const QString& fallbackInterface : defaultCiscoInterfaceList()) {
        if (!interfaceOptions.contains(fallbackInterface))
            interfaceOptions << fallbackInterface;
    }
    interfaceOptions.sort();
    for (const QString& interfaceOption : interfaceOptions)
        ciscoVlan->addItem(formatCiscoInterfaceLabel(interfaceOption), interfaceOption);

    ui->mainLayout->removeItem(ui->buttonLayout);
    delete ui->buttonLayout;
    ui->buttonLayout = nullptr;
    ciscoFrame->hide();
    ciscoLoginFrame->hide();

    auto mirrorLineEditText = [](QLineEdit* source, QLineEdit* target) {
        if (!source || !target)
            return;

        QObject::connect(source, &QLineEdit::textChanged, target, [source, target](const QString& text) {
            if (target->text() == text)
                return;
            QSignalBlocker blocker(target);
            target->setText(text);
            });
        };

    mirrorLineEditText(ciscoControllerIpField, ui->entry_ip);
    mirrorLineEditText(ui->entry_ip, ciscoControllerIpField);
    mirrorLineEditText(ciscoControllerUserField, ui->entry_user);
    mirrorLineEditText(ui->entry_user, ciscoControllerUserField);
    mirrorLineEditText(ciscoControllerPassField, ui->entry_ssh_pass);
    mirrorLineEditText(ui->entry_ssh_pass, ciscoControllerPassField);

    // Retyping the Cisco controller IP re-runs the session-vs-target comparison,
    // so DEPLOY greys out the moment the form stops pointing at the open session.
    if (ui->entry_ip) {
        connect(ui->entry_ip, &QLineEdit::textChanged, this,
            [this](const QString&) { updateCiscoConnectionUi(); });
    }

    // Swap the placeholder QListWidgets from the .ui file for live QTreeWidgets.
    if (ui->list_wynn_aps->parentWidget() &&
        ui->list_wynn_aps->parentWidget()->layout())
    {
        QLayout* wynnLayout = ui->list_wynn_aps->parentWidget()->layout();
        search_wynn = new QLineEdit(this);
        search_wynn->setPlaceholderText("Search AP groups");
        tree_wynn = new QTreeWidget(this);
        tree_wynn->setHeaderHidden(true);
        wynnLayout->removeWidget(ui->list_wynn_aps);
        ui->list_wynn_aps->hide();
        wynnLayout->addWidget(search_wynn);
        wynnLayout->addWidget(tree_wynn);
        search_wynn->hide();
        tree_wynn->hide();
    }

    if (ui->list_stations_aps->parentWidget() &&
        ui->list_stations_aps->parentWidget()->layout())
    {
        QLayout* stationsLayout = ui->list_stations_aps->parentWidget()->layout();
        search_stations = new QLineEdit(this);
        search_stations->setPlaceholderText("Search AP groups");
        tree_stations = new QTreeWidget(this);
        tree_stations->setHeaderHidden(true);
        stationsLayout->removeWidget(ui->list_stations_aps);
        ui->list_stations_aps->hide();
        stationsLayout->addWidget(search_stations);
        stationsLayout->addWidget(tree_stations);
        search_stations->hide();
        tree_stations->hide();
    }

    highlighter = new ArubaHighlighter(ui->text_output->document());
    statusBar()->setSizeGripEnabled(false);

    populateArubaTree(tree_wynn, WynnEncore, apData);
    populateArubaTree(tree_stations, Stations, apData);
    populateArubaTree(tree_towers, WynnTowers, apData);
    addTreeCategory(tree_cisco_wynn, "Wynn legacy", apData.wynnLegacy);
    addTreeCategory(tree_cisco_wynn, "Encore", apData.encoreMain);
    addTreeCategory(tree_cisco_wynn, "Expansion", apData.wynnExpansion);
    addTreeCategory(tree_cisco_wynn, "Miscellaneous", getCiscoWynnMiscGroups());

    connect(ui->entry_essid, &QLineEdit::textChanged, this, &ACS_Wynn_Builder::updateLivePreview);
    connect(ui->entry_role, &QLineEdit::textEdited, this, &ACS_Wynn_Builder::updateLivePreview);
    connect(ui->entry_vlan, &QLineEdit::textChanged, this, &ACS_Wynn_Builder::updateLivePreview);
    connect(ui->entry_psk, &QLineEdit::textChanged, this, &ACS_Wynn_Builder::updateLivePreview);
    connect(ui->combo_auth, &QComboBox::currentTextChanged, this, &ACS_Wynn_Builder::updateLivePreview);
    if (chkHideSsid)
        connect(chkHideSsid, &QCheckBox::toggled, this, &ACS_Wynn_Builder::updateLivePreview);
    connect(chkArubaSplashPage, &QCheckBox::toggled, this, &ACS_Wynn_Builder::updateLivePreview);
    connect(chkArubaNoPassword, &QCheckBox::toggled, this, &ACS_Wynn_Builder::updateLivePreview);

    connect(ui->chk_wynn_legacy, &QCheckBox::toggled, this, &ACS_Wynn_Builder::updateLivePreview);
    connect(ui->chk_encore_conv, &QCheckBox::toggled, this, &ACS_Wynn_Builder::updateLivePreview);
    connect(ui->chk_wynn_exp, &QCheckBox::toggled, this, &ACS_Wynn_Builder::updateLivePreview);
    connect(ui->chk_s_redrock, &QCheckBox::toggled, this, &ACS_Wynn_Builder::updateLivePreview);
    connect(ui->chk_s_gvr, &QCheckBox::toggled, this, &ACS_Wynn_Builder::updateLivePreview);
    connect(ui->chk_s_durango, &QCheckBox::toggled, this, &ACS_Wynn_Builder::updateLivePreview);

    connect(ciscoCompanyName, &QLineEdit::textChanged, this, &ACS_Wynn_Builder::updateLivePreview);
    connect(ciscoRemovalDate, &QLineEdit::textChanged, this, &ACS_Wynn_Builder::updateLivePreview);
    connect(ciscoSsid, &QLineEdit::textChanged, this, &ACS_Wynn_Builder::updateLivePreview);
    connect(ciscoPassword, &QLineEdit::textChanged, this, &ACS_Wynn_Builder::updateLivePreview);
    connect(ciscoWlanId, &QLineEdit::textChanged, this, &ACS_Wynn_Builder::updateLivePreview);
    connect(ciscoMaxClients, &QLineEdit::textChanged, this, &ACS_Wynn_Builder::updateLivePreview);
    connect(ciscoVlan, &QComboBox::currentTextChanged, this, &ACS_Wynn_Builder::updateLivePreview);
    connect(chk_cisco_legacy, &QCheckBox::toggled, this, &ACS_Wynn_Builder::updateLivePreview);
    connect(chk_cisco_encore, &QCheckBox::toggled, this, &ACS_Wynn_Builder::updateLivePreview);
    connect(chk_cisco_expansion, &QCheckBox::toggled, this, &ACS_Wynn_Builder::updateLivePreview);
    connect(chkCiscoSplashPage, &QCheckBox::toggled, this, &ACS_Wynn_Builder::updateLivePreview);
    connect(chkCiscoNoPassword, &QCheckBox::toggled, this, &ACS_Wynn_Builder::updateLivePreview);

    connect(tree_wynn, &QTreeWidget::itemChanged, this, [this]() { updateLivePreview(); });
    connect(tree_towers, &QTreeWidget::itemChanged, this, [this]() { updateLivePreview(); });
    connect(tree_stations, &QTreeWidget::itemChanged, this, [this]() { updateLivePreview(); });
    connect(tree_cisco_wynn, &QTreeWidget::itemChanged, this, [this]() { updateLivePreview(); });

    connect(search_wynn, &QLineEdit::textChanged, this, &ACS_Wynn_Builder::onSearchWynn);
    connect(search_stations, &QLineEdit::textChanged, this, &ACS_Wynn_Builder::onSearchStations);
    connect(search_cisco_wynn, &QLineEdit::textChanged, this, &ACS_Wynn_Builder::onSearchCiscoWynn);
    search_cisco_wynn->hide();
    tree_cisco_wynn->hide();

    persistentSessionThread = new QThread(this);
    persistentSessionManager = new ControllerSessionManager();
    persistentSessionManager->moveToThread(persistentSessionThread);
    connect(persistentSessionThread, &QThread::finished, persistentSessionManager, &QObject::deleteLater);
    connect(persistentSessionManager, &ControllerSessionManager::logMessage, this, &ACS_Wynn_Builder::handleSshLog);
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
        [this](bool connected, bool isCiscoMode, const QString& ip, const QString& user) {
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
            if (sshSessionStatus) {
                sshSessionStatus->setText(connected
                    ? ((isCiscoMode ? "Cisco" : "Aruba") + QString(" controller session is connected."))
                    : "No active controller session.");
            }
            updateCiscoConnectionUi();
            emit ciscoSessionStateChanged();
        });
    connect(persistentSessionManager, &ControllerSessionManager::connectFinished, this,
        [this](bool success, const QString& message) {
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
                    (wasWaitingToDeploy ? " No deployment commands were sent." : ""), "Deployment console");
            }
            else if (pendingPersistentDeploy && ciscoSessionIsCiscoMode == pendingPersistentDeployIsCiscoMode) {
                const QString script = pendingPersistentDeployScript;
                pendingPersistentDeploy = false;
                pendingPersistentDeployIsCiscoMode = false;
                pendingPersistentDeployScript.clear();
                QMetaObject::invokeMethod(persistentSessionManager, "deployPersistent", Qt::QueuedConnection,
                    Q_ARG(QString, script));
            } else if (pendingPersistentDeploy) {
                controllerDeploying = false;
                ui->btn_deploy->setText("Deploy");
                pendingPersistentDeploy = false;
                pendingPersistentDeployIsCiscoMode = false;
                pendingPersistentDeployScript.clear();
                appendOutputText(">>> ERROR: Session mode changed before deployment could start.", "Deployment console");
            }

            if (success && pendingAutoCiscoWlanIdSelection && ciscoSessionIsCiscoMode) {
                if (btnCheckWlanIds)
                    btnCheckWlanIds->setEnabled(false);
                QMetaObject::invokeMethod(persistentSessionManager, "checkWlanIdsPersistent", Qt::QueuedConnection);
            }

            updateCiscoConnectionUi();
            this->statusBar()->showMessage(message, 5000);
        });
    connect(persistentSessionManager, &ControllerSessionManager::deployFinished, this,
        [this](bool success, const QString& message) {
            controllerDeploying = false;
            ui->btn_deploy->setEnabled(true);
            ui->btn_deploy->setText("Deploy");
            if (deployProgressBar)
                deployProgressBar->hide();
            if (!success)
                appendOutputText(">>> ERROR: " + message, "Deployment console");

            // Gated on the live session rather than on `success`: a deploy where
            // some commands were rejected is exactly when you most want to see
            // what actually landed on the controller. If the session had died,
            // connectionStateChanged would already have cleared these flags.
            if (ciscoSessionConnected && ciscoSessionIsCiscoMode) {
                pendingPostDeployCiscoWlanRefresh = true;
                if (btnCheckWlanIds)
                    btnCheckWlanIds->setEnabled(false);
                appendOutputText(">>> Refreshing Cisco WLAN ID summary after deployment...", "Output");
                QMetaObject::invokeMethod(persistentSessionManager, "checkWlanIdsPersistent", Qt::QueuedConnection);
            }
            this->statusBar()->showMessage(message, 5000);
        });
    connect(persistentSessionManager, &ControllerSessionManager::wlanIdCheckFinished, this,
        [this](bool success, const QString& message, const QString& output) {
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
                        this,
                        "WLAN ID Selected",
                        QString("WLAN ID %1 has been selected and filled into the form.").arg(suggestedId));
                    this->statusBar()->showMessage(
                        QString("Cisco connected. Lowest available WLAN ID above 59 is %1.").arg(suggestedId),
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


    // Keep both action rows in reach when a short window needs to scroll.
    auto* workspaceSplitter = new QSplitter(Qt::Horizontal, this);
    workspaceSplitter->setObjectName("workspaceSplitter");
    workspaceSplitter->setChildrenCollapsible(false);
    workspaceSplitter->setHandleWidth(1);

    auto* configurationPane = new QWidget(workspaceSplitter);
    auto* paneLayout = new QVBoxLayout(configurationPane);
    paneLayout->setContentsMargins(0, 0, 0, 0);
    paneLayout->setSpacing(0);
    auto* scroll = new QScrollArea(configurationPane);
    scroll->setObjectName("workspaceScrollArea");
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto* form = workspaceForm = new QWidget;
    auto* formLayout = new QVBoxLayout(form);
    formLayout->setContentsMargins(14, 11, 14, 4);
    formLayout->setSpacing(8);
    for (QWidget* section : QList<QWidget*>{ui->card4, ciscoLoginFrame,
             ui->card1, ciscoFrame, apGroupSelectorFrame, buyoutOptionsFrame}) {
        formLayout->addWidget(section);
    }
#ifndef ACS_ROOM_WORKFLOW
    formLayout->addWidget(towersGroupRow);
#endif
    formLayout->addStretch();
    scroll->setWidget(form);
    form->setAutoFillBackground(false);
    scroll->viewport()->setAutoFillBackground(false);
    paneLayout->addWidget(scroll, 1);
    paneLayout->addWidget(actionPanelFrame);
    workspaceSplitter->addWidget(outputPanel);
    ui->mainLayout->addWidget(workspace,1);
    workspace->content->addWidget(workspaceSplitter, 1);
    auto syncHeading = [this,workspace,siteButtons] {
        const bool aruba = modeTabs->currentIndex()==0;
        const int site = ui->siteTabs->currentIndex();
        for (auto *button:siteButtons->buttons()) button->setVisible(aruba);
        if (auto *button=siteButtons->button(site)) button->setChecked(true);
        workspace->title->setText(aruba ? siteDisplayName(site) : QStringLiteral("Cisco"));
    };
    connect(modeTabs,&QTabBar::currentChanged,this,syncHeading);
#ifdef ACS_AIRWAVE
    connect(modeTabs,&QTabBar::currentChanged,reports,[reports](int index){ reports->setVisible(index==0); });
#endif
    connect(ui->siteTabs,&QTabWidget::currentChanged,this,syncHeading);
    syncHeading();
#ifdef ACS_ROOM_WORKFLOW
    auto *rooms=new RoomPanel(apData.towers.ip,apData.towers.path,this);
    workspace->content->addWidget(rooms,1);
    const auto showWorkspace=[this,rooms,workspaceSplitter,importOrder] {
        const bool aruba=modeTabs->currentIndex()==0;
        const bool towers=aruba && ui->siteTabs->currentIndex()==WynnTowers;
        statusBar()->clearMessage();
        importOrder->setEnabled(!towers);
        rooms->setVisible(towers);
        workspaceSplitter->setVisible(!towers);
    };
#else
    const auto showWorkspace=[this,importOrder] {
        const bool aruba=modeTabs->currentIndex()==0;
        statusBar()->clearMessage();
        importOrder->setEnabled(!aruba || ui->siteTabs->currentIndex()!=WynnTowers
                                || towersAction->currentIndex()==NewWlan);
        syncTowersForm();
    };
#endif
#ifndef ACS_ROOM_WORKFLOW
    connect(towersAction,&QComboBox::currentIndexChanged,this,showWorkspace);
#endif
    connect(modeTabs,&QTabBar::currentChanged,this,showWorkspace);
    connect(ui->siteTabs,&QTabWidget::currentChanged,this,showWorkspace);
    showWorkspace();

    configurationPane->setMinimumWidth(437);
    outputPanel->setMinimumWidth(242);
    workspaceSplitter->setSizes({604, 426});

    const QList<QWidget*> tabOrder{modeTabs, siteButtons->button(WynnEncore),siteButtons->button(Stations),
        siteButtons->button(WynnTowers),statistics,
#ifdef ACS_AIRWAVE
        reports,
#endif
        btnUpdateApp,
        ui->entry_ip, ui->entry_user, ui->entry_ssh_pass, ciscoControllerIpField,
        ciscoControllerUserField, ciscoControllerPassField, ui->btn_test_ssh, btnCheckWlanIds,
        ui->entry_essid, ui->entry_vlan, ui->combo_auth, ui->entry_psk, ui->entry_path,
        ui->entry_role, stationsRole, towersRole, chkHideSsid, chkArubaNoPassword, chkArubaSplashPage,
        ciscoCompanyName, ciscoRemovalDate, ciscoRemovalDateButton, ciscoSsid,
        ciscoWlanId, ciscoPassword, ciscoMaxClients, ciscoVlan, chkCiscoNoPassword,
        chkCiscoSplashPage, btnSelectApGroups, ui->chk_wynn_legacy, ui->chk_encore_conv,
        ui->chk_wynn_exp, ui->chk_s_redrock, ui->chk_s_gvr, ui->chk_s_durango,
        chk_cisco_legacy, chk_cisco_encore, chk_cisco_expansion, ui->btn_reset,
        ui->btn_remove, ui->btn_generate, ui->btn_generate_cisco, ui->btn_copy,
        ui->text_output, ui->btn_deploy};
    for (int i = 1; i < tabOrder.size(); ++i)
        QWidget::setTabOrder(tabOrder[i - 1], tabOrder[i]);
#ifndef ACS_ROOM_WORKFLOW
    setTabOrder(ui->entry_ssh_pass,towersAction);
    setTabOrder(towersAction,towersExisting);
    setTabOrder(towersExisting,ui->entry_essid);
    setTabOrder(btnSelectApGroups,towersGroup);
#endif

    // Installed before the initial reset so the reset can clear any
    // validation state it touches, and so the shortcut tooltips are in place
    // before the window is first shown.
    setupInlineValidation();
    setupKeyboardShortcuts();

    on_btn_reset_clicked();
    syncModeUi();
    on_siteTabs_currentChanged(ui->siteTabs->currentIndex());

    if (ui->card4) {
        ui->card4->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
        ui->card4->setMaximumHeight(ui->card4->sizeHint().height() + 12);
        if (ui->card4->layout())
            ui->card4->layout()->setSizeConstraint(QLayout::SetMinimumSize);
    }
    if (ciscoFrame)
        ciscoFrame->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
    if (ciscoLoginFrame)
        ciscoLoginFrame->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
    updateApGroupSelectionSummary();

    // Restore the non-sensitive parts of the previous session (tabs, usernames,
    // window geometry). Done last so nothing above overwrites it.
    restoreSessionSettings();
    statusBar()->clearMessage();
    new TechChomp(workspace,version,[this] {
        return controllerDeploying || pendingPersistentDeploy || controllerTrustThread;
    },{ui->entry_user,ui->entry_ssh_pass,ui->entry_psk,ciscoControllerUserField,
       ciscoControllerPassField,ciscoPassword,ui->btn_test_ssh,ui->btn_deploy,btnUpdateApp});

    // Launch-time check. It installs a newer stable release on its own, so every
    // installed copy converges without anyone pressing UPDATE APP. Delayed so the
    // window is on screen and the status line is readable when it fires.
#if !defined(ACS_QA_BUILD) && !defined(ACS_FORM_CHECKS) && (!defined(ACS_ROOM_TESTING) || defined(ACS_STABLE_RELEASE))
    QTimer::singleShot(1200, this, [this]() { checkForUpdates(false, false, true); });
#endif
}

ACS_Wynn_Builder::~ACS_Wynn_Builder() {
    if (controllerTrustThread) {
        controllerTrustThread->quit();
        controllerTrustThread->wait();
    }
    if (persistentSessionManager)
        QMetaObject::invokeMethod(persistentSessionManager, "disconnectPersistent", Qt::BlockingQueuedConnection);
    if (persistentSessionThread) {
        persistentSessionThread->quit();
        persistentSessionThread->wait();
    }
    delete ui;
}

bool ACS_Wynn_Builder::hasActiveCiscoSession() const {
    return ciscoSessionConnected && ciscoSessionIsCiscoMode;
}

bool ACS_Wynn_Builder::hasControllerSessionInMode(bool isCiscoMode) const {
    return ciscoSessionConnected && ciscoSessionIsCiscoMode == isCiscoMode;
}

// FIX (Correctness): matching on the mode alone let a live Aruba session survive
// a site-tab switch, so a Wynn & Encore script was pushed down the socket that
// was still logged in to the Stations controller. A session is only reusable
// when it is already logged in to the controller this deploy resolved to.
bool ACS_Wynn_Builder::hasActiveControllerSession(bool isCiscoMode,
    const QString& expectedIp,
    const QString& expectedUser) const {
    if (!hasControllerSessionInMode(isCiscoMode))
        return false;

    const QString wantedIp = normalizedControllerIdentity(expectedIp);
    if (wantedIp.isEmpty() || normalizedControllerIdentity(ciscoSessionIp) != wantedIp)
        return false;

    // An empty username means "whatever this session already authenticated as";
    // a supplied one has to match or the script would run under the wrong account.
    const QString wantedUser = normalizedControllerIdentity(expectedUser);
    if (!wantedUser.isEmpty() && normalizedControllerIdentity(ciscoSessionUser) != wantedUser)
        return false;

    return true;
}

QString ACS_Wynn_Builder::activeCiscoSessionIp() const {
    return ciscoSessionIp;
}

QString ACS_Wynn_Builder::activeCiscoSessionUser() const {
    return ciscoSessionUser;
}

QString ACS_Wynn_Builder::defaultCiscoControllerIp() const {
    return apData.ciscoControllerIp;
}

void ACS_Wynn_Builder::setCiscoSessionCredentials(const QString& ip, const QString& user, const QString& pass) {
    if (ciscoControllerIpField)
        ciscoControllerIpField->setText(ip);
    if (ciscoControllerUserField)
        ciscoControllerUserField->setText(user);
    if (ciscoControllerPassField)
        ciscoControllerPassField->setText(pass);

    if (ui->entry_ip)
        ui->entry_ip->setText(ip);
    if (ui->entry_user)
        ui->entry_user->setText(user);
    if (ui->entry_ssh_pass)
        ui->entry_ssh_pass->setText(pass);
}

ControllerSessionManager* ACS_Wynn_Builder::controllerSessionManager() const {
    return persistentSessionManager;
}

QString ACS_Wynn_Builder::resolveMRemotePath() {
    if (!mRemoteExecutablePath.isEmpty() && QFileInfo::exists(mRemoteExecutablePath))
        return mRemoteExecutablePath;

    const QString selectedPath = QFileDialog::getOpenFileName(
        this,
        "Locate mRemoteNG",
        QDir::homePath(),
        "Executable Files (*.exe)"
    );

    if (selectedPath.isEmpty())
        return QString();

    mRemoteExecutablePath = selectedPath;
#ifdef ACS_QA_BUILD
    QSettings settings("ACS",qaSettingsName);
#else
    QSettings settings("ACS", "ACS Tool");
#endif
    settings.setValue("mremote/exe_path", mRemoteExecutablePath);
    return mRemoteExecutablePath;
}

void ACS_Wynn_Builder::ensureSshSessionDialog(const QString& title, const QString& statusText, bool clearLog) {
    Q_UNUSED(title);
    Q_UNUSED(statusText);
    Q_UNUSED(clearLog);
}

void ACS_Wynn_Builder::ensureOutputDialog(const QString& title, bool clearOutput) {
    Q_UNUSED(title);
    Q_UNUSED(clearOutput);

    // The builder now uses the embedded output panel exclusively.
    // If an older session created the detached dialog, make sure it stays hidden.
    if (outputDialog) {
        outputDialog->hide();
        outputDialog->deleteLater();
        outputDialog = nullptr;
        outputDialogText = nullptr;
    }
}

void ACS_Wynn_Builder::setOutputText(const QString& text, OutputKind kind) {
    const bool preview = kind == OutputKind::Preview;
    const bool script = kind == OutputKind::Generated || kind == OutputKind::Removal;
    QString title;
    switch (kind) {
    case OutputKind::Preview: title = "Live preview"; break;
    case OutputKind::Generated: title = "Generated script"; break;
    case OutputKind::Removal: title = "Removal script"; break;
    case OutputKind::Deployment: title = "Deployment console"; break;
    case OutputKind::WlanIds: title = "WLAN IDs"; break;
    }
    const bool error = text.startsWith("! ERROR:");
    outputTitleLabel->setText(error ? "Check configuration" : title);
    auto* editor = ui->text_output;
    if (editor->property("preview").toBool() != preview) {
        editor->setProperty("preview", preview);
        editor->style()->unpolish(editor);
        editor->style()->polish(editor);
        editor->setTabStopDistance(preview ? 102 : 28);
    }
    editor->setLineWrapMode(preview || error ? QPlainTextEdit::WidgetWidth : QPlainTextEdit::NoWrap);
    editor->document()->setProperty("script", script && !error);
    editor->document()->setProperty("preview", preview);
    editor->document()->setProperty("removal", kind==OutputKind::Removal);
    editor->document()->setProperty("generatedHash", script && !error
        ? QCryptographicHash::hash(text.toUtf8(),QCryptographicHash::Sha256) : QByteArray());
    editor->setPlainText(text);
    if (kind == OutputKind::Generated && !error)
        statusBar()->showMessage("Script generated.", 3000);
}

void ACS_Wynn_Builder::appendOutputText(const QString& text, const QString& title) {
    if (!title.trimmed().isEmpty())
        outputTitleLabel->setText(title);
    ui->text_output->appendPlainText(text);
}

void ACS_Wynn_Builder::updateCiscoConnectionUi() {
    const bool isCiscoMode = modeTabs && modeTabs->currentIndex() == 1;
    const bool hasCiscoSession = isCiscoMode && ciscoSessionConnected && ciscoSessionIsCiscoMode;
    // A connected session that is logged in to a different controller than the
    // form targets must not enable DEPLOY or the WLAN-ID probe: both would run
    // against the wrong box while the status line claimed everything was fine.
    const QString ciscoTargetIp = ui->entry_ip ? ui->entry_ip->text().trimmed() : QString();
    const bool ciscoSessionMatchesTarget = hasCiscoSession
        && !ciscoTargetIp.isEmpty()
        && normalizedControllerIdentity(ciscoSessionIp) == normalizedControllerIdentity(ciscoTargetIp);

    if (ui->btn_test_ssh) {
        ui->btn_test_ssh->setVisible(isCiscoMode);
        ui->btn_test_ssh->setProperty("destructive", hasCiscoSession);
        ui->btn_test_ssh->setText(hasCiscoSession ? "Disconnect" : "Connect");
    }
    if (btnCheckWlanIds) {
        btnCheckWlanIds->setVisible(isCiscoMode);
        btnCheckWlanIds->setEnabled(ciscoSessionMatchesTarget);
    }
    if (btnSelectApGroups) {
        btnSelectApGroups->setVisible(true);
        btnSelectApGroups->setEnabled(true);
    }
    if (ui->btn_generate_cisco) {
        ui->btn_generate_cisco->setEnabled(true);
    }
    if (ui->btn_deploy) {
        ui->btn_deploy->setEnabled(!controllerDeploying && (!isCiscoMode || ciscoSessionMatchesTarget));
    }
    if (ciscoDetailsFrame) {
        ciscoDetailsFrame->setEnabled(true);
    }
    if (ciscoConnectionStatusLabel) {
        ciscoConnectionStatusLabel->setVisible(isCiscoMode && hasCiscoSession);
        if (hasCiscoSession && !ciscoSessionMatchesTarget) {
            ciscoConnectionStatusLabel->setText(
                "Connected to " + ciscoSessionIp +
                ", but this form targets " + (ciscoTargetIp.isEmpty() ? QString("<no IP>") : ciscoTargetIp) +
                ". Click DISCONNECT, then CONNECT to the target before deploying.");
        } else if (hasCiscoSession) {
            ciscoConnectionStatusLabel->setText(
                "Connected to " + ciscoSessionIp +
                " as " + (ciscoSessionUser.isEmpty() ? QString("<unknown user>") : ciscoSessionUser));
        }
    }
}

// ====================================================
// SEARCH
// ====================================================

void ACS_Wynn_Builder::onSearchWynn(const QString& text) { executeSearch(tree_wynn, text); }
void ACS_Wynn_Builder::onSearchStations(const QString& text) { executeSearch(tree_stations, text); }
void ACS_Wynn_Builder::onSearchCiscoWynn(const QString& text) { executeSearch(tree_cisco_wynn, text); }

void ACS_Wynn_Builder::executeSearch(QTreeWidget* tree, const QString& text) {
    for (int i = 0; i < tree->topLevelItemCount(); ++i) {
        QTreeWidgetItem* parent = tree->topLevelItem(i);
        bool parentMatches = parent->text(0).contains(text, Qt::CaseInsensitive);
        bool hasVisibleChild = false;

        for (int j = 0; j < parent->childCount(); ++j) {
            QTreeWidgetItem* child = parent->child(j);
            bool childMatches = child->text(0).contains(text, Qt::CaseInsensitive);
            child->setHidden(!(parentMatches || childMatches));
            if (!child->isHidden()) hasVisibleChild = true;
        }
        parent->setHidden(!hasVisibleChild && !parentMatches);
        if (!text.isEmpty()) parent->setExpanded(true);
    }
}

// ====================================================
// SELECTION HELPERS
// ====================================================

QTreeWidget* ACS_Wynn_Builder::activeArubaTree() const {
    switch (ui->siteTabs->currentIndex()) {
    case WynnEncore: return tree_wynn;
    case Stations: return tree_stations;
    case WynnTowers: return tree_towers;
    default: return nullptr;
    }
}

QStringList ACS_Wynn_Builder::getSelectedGroups() {
    int idx = ui->siteTabs->currentIndex();
    QTreeWidget* activeTree = activeArubaTree();
    QStringList selectedGroups;

    // The trees are built partway through the constructor, so any summary refresh
    // that lands before that point reads an empty selection instead of crashing.
    if (activeTree) {
        for (int i = 0; i < activeTree->topLevelItemCount(); ++i) {
            QTreeWidgetItem* parent = activeTree->topLevelItem(i);
            for (int j = 0; j < parent->childCount(); ++j) {
                if (parent->child(j)->checkState(0) == Qt::Checked)
                    selectedGroups << parent->child(j)->data(0, Qt::UserRole).toString();
            }
        }
    }

    if (idx == WynnEncore) {
        if (ui->chk_wynn_legacy->isChecked()) selectedGroups << apData.wynnLegacy;
        if (ui->chk_encore_conv->isChecked()) selectedGroups << apData.encoreMain;
        if (ui->chk_wynn_exp->isChecked())    selectedGroups << apData.wynnExpansion;
    }
    else if (idx == Stations) {
        if (ui->chk_s_redrock->isChecked())   selectedGroups << apData.redRock;
        if (ui->chk_s_gvr->isChecked())       selectedGroups << apData.gvr;
        if (ui->chk_s_durango->isChecked())   selectedGroups << apData.durango;
    }

#ifndef ACS_ROOM_WORKFLOW
    if (idx==WynnTowers && towersGroup) {
        if (towersAction->currentIndex()==GroupOnly) selectedGroups.clear();
        const auto name=towersGroupName();
        if (!name.isEmpty() && selectedGroups.isEmpty()) selectedGroups<<name;
    }
#endif
    selectedGroups.removeDuplicates();
    selectedGroups.sort();
    return selectedGroups;
}

static QString previewField(const QString& label, const QString& value) {
    return label + "\t" + (value.trimmed().isEmpty() ? QStringLiteral("—") : value.trimmed());
}

static QString previewGroups(const QStringList& groups) {
    if (groups.isEmpty()) return "AP groups (0)";
    return QString("AP groups (%1)\n\n").arg(groups.size()) + groups.join("\n");
}

#ifndef ACS_ROOM_WORKFLOW
QString ACS_Wynn_Builder::towersGroupName() const {
    auto name=towersGroup->text().trimmed();
    if (name.isEmpty()) return {};
    if (name.startsWith("ACS_",Qt::CaseInsensitive)) name.remove(0,4);
    return "ACS_"+name;
}

void ACS_Wynn_Builder::syncTowersForm() {
    if (!modeTabs || !apGroupSelectorFrame || !btnSelectApGroups) return;
    const bool aruba=modeTabs->currentIndex()==0;
    const bool towers=aruba && ui->siteTabs->currentIndex()==WynnTowers;
    const bool link=towers && towersAction->currentIndex()==LinkWlan;
    const bool groupOnly=towers && towersAction->currentIndex()==GroupOnly;
    const bool create=!link && !groupOnly;
    towersAction->setVisible(towers);
    towersGroupRow->setVisible(towers);
    towersExisting->setVisible(link);
    towersRole->setVisible(towers && create);
    ui->label_ssid->setText(link?"Virtual AP profile":"SSID");
    ui->label_ssid->setBuddy(link?towersExisting:ui->entry_essid);
    ui->label_ssid->setVisible(!groupOnly);
    for (auto *widget:QList<QWidget*>{ui->entry_essid,ui->label_vlan,ui->entry_vlan,
          ui->label_auth,ui->combo_auth,ui->label_psk,ui->entry_psk,ui->label_role,
          chkHideSsid,chkArubaNoPassword,chkArubaSplashPage}) widget->setVisible(create);
    ui->entry_role->setVisible(aruba && ui->siteTabs->currentIndex()==WynnEncore);
    stationsRole->setVisible(aruba && ui->siteTabs->currentIndex()==Stations);
    ui->btn_remove->setVisible(aruba && !groupOnly);
    ui->btn_remove->setToolTip(towers?"Detach an ACS WLAN only. No groups or profiles will be deleted.":"Generate a removal script.");
    apGroupSelectorFrame->setVisible(!groupOnly);
    if (!towers) {
        btnSelectApGroups->setEnabled(true);
        btnSelectApGroups->setToolTip("Select AP groups (Ctrl+F)");
        return;
    }
    // Keep custom group creation separate from changes to shared groups.
    const auto selected=getSelectedGroups();
    const bool shared=!selected.isEmpty() && existingTowersDestination(selected.first());
    const bool custom=!towersGroupName().isEmpty();
    towersGroup->setEnabled(!shared);
    towersGroup->setPlaceholderText(shared?"Clear selected groups to use a custom group":
        groupOnly?"Example: ACS_OpenAI":"Example: ACS_OpenAI (optional)");
    btnSelectApGroups->setEnabled(!custom);
    btnSelectApGroups->setToolTip(custom?"Clear the custom group to select existing groups.":"Choose ACS_Office, Fairway Villa or DigiValet groups (Ctrl+F)");
}

bool ACS_Wynn_Builder::confirmTowersDeployment(bool detach) {
    const auto groups=getSelectedGroups();
    const int action=towersAction->currentIndex();
    const QString profile=action==LinkWlan?towersExisting->text().trimmed():ui->entry_essid->text().trimmed();
    QStringList details;
    details << siteDisplayName(WynnTowers)+"   "+apData.towers.ip << apData.towers.path << "";
    if (detach) details << "Detach "+profile+" from the selected groups. The profile will remain."
                        << "The controller must have all five matching WLAN and AAA profiles.";
    else if (action==GroupOnly) details << "Create a blank ACS group. No APs will move.";
    else if (action==LinkWlan) details << "Link the existing profile "+profile+".";
    else details << "Create WLAN "+profile+"."
                 << "All new WLAN and AAA profiles will use this exact SSID.";
    if (groups.isEmpty()) details << "No group will broadcast this WLAN.";
    else if (groups.size()<=5) details << "" << groups.join("\n");
    else details << "" << QString("%1 groups selected. Open Details to review all groups.").arg(groups.size());
    if (groups.contains(kOfficeGroup)) details << "This affects every AP in ACS_Office.";
    if (groups.contains("Fairway-Villa-Wireless")) details << "This affects every AP in Fairway Villa.";
    QMessageBox dialog(QMessageBox::Warning,"Review Wynn Towers",QString(),QMessageBox::Cancel,this);
    dialog.setTextFormat(Qt::PlainText);
    dialog.setText(details.join("\n"));
    if (groups.size()>5) dialog.setDetailedText(groups.join("\n"));
    auto *apply=dialog.addButton(detach?"Detach WLAN":"Deploy",QMessageBox::AcceptRole);
    apply->setProperty("destructive", detach);
    if (detach) {
        auto *ownership=new QCheckBox("I confirm ACS owns this WLAN.",&dialog);
        dialog.setCheckBox(ownership);
        apply->setEnabled(false);
        connect(ownership,&QCheckBox::toggled,apply,&QPushButton::setEnabled);
    }
    dialog.setDefaultButton(QMessageBox::Cancel);
    dialog.exec();
    return dialog.clickedButton()==apply && (!detach || dialog.checkBox()->isChecked());
}

QString ACS_Wynn_Builder::towersScript(bool detach) {
    const auto &target=apData.towers;
    const int action=towersAction->currentIndex();
    const QString ssid=ui->entry_essid->text().trimmed();
    const QString custom=towersGroupName();
    const QStringList groups=getSelectedGroups();
    const QString profile=action==LinkWlan?towersExisting->text().trimmed():ssid;
    if (target.ip.isEmpty() || target.path!=towersConfigNode)
        return "! ERROR: Verify the Towers controller and configuration node.";
    if (custom.compare(kOfficeGroup,Qt::CaseInsensitive)==0)
        return action==GroupOnly ? "! ERROR: ACS_Office is reserved. Choose a different group name."
            : "! ERROR: Clear the custom name and choose ACS_Office in Select groups.";
    if (!custom.isEmpty() && (!customDestination(custom) || groups!=QStringList{custom}))
        return "! ERROR: Enter a single ACS group with 1-27 letters, digits, hyphens or underscores after ACS_. Start with a letter or digit.";
    for (const auto &g:groups)
        if (!allowedTowersGroup(g,apData))
            return "! ERROR: Unsupported AP group. Choose a listed group or a custom ACS group.";
    if (action==GroupOnly && (detach || custom.isEmpty()))
        return "! ERROR: Enter the name of the ACS group to create.";
    if (action!=GroupOnly && (profile.isEmpty() || !safeCliValue(profile)))
        return "! ERROR: Enter a valid SSID or virtual AP profile name.";
    if (action==NewWlan && !detach) {
        return buildArubaConfig(ssid,ui->entry_vlan->text(),ui->combo_auth->currentText(),
            ui->entry_psk->text(),towersRole->currentText(),chkHideSsid->isChecked(),
            chkArubaSplashPage->isChecked(),WynnTowers,groups,apData,profile);
    }
    if (groups.isEmpty()) return "! ERROR: Select existing groups or enter a custom ACS group.";
    if (detach && (profile.toUtf8().size()>32 || profile.compare("default",Qt::CaseInsensitive)==0))
        return "! ERROR: Enter the exact ACS-managed profile name (1-32 bytes). The default profile is protected.";
    QStringList lines;
    lines<<"! TARGET SITE: "+siteDisplayName(WynnTowers)<<"! TARGET CONTROLLER: "+target.ip
         <<"! CONFIG NODE: "+target.path;
    if (action==GroupOnly) lines<<"! Blank ACS group. No AP assignments or WLAN changes.";
    else if (detach)
        lines<<"! Detach only. Confirm ACS owns this WLAN and verify all five profile names before applying."
             <<"! Use the exact virtual AP name, including any prefix on older profiles.";
    else lines<<"! Reference an existing virtual AP profile without redefining it.";
    lines<<nodeCommandForSite(WynnTowers,target.path)<<"configure terminal";
    for (const auto &g:groups) {
        lines<<"ap-group \""+g+"\"";
        if (action!=GroupOnly)
            lines<<QString(detach?"  no virtual-ap \"":"  virtual-ap \"")+profile+"\"";
        lines<<"!";
    }
    lines<<"end"<<"write memory";
    return lines.join("\n");
}
#endif

QString ACS_Wynn_Builder::selectedArubaRole() const {
    switch (ui->siteTabs->currentIndex()) {
    case Stations: return stationsRole->currentText();
    case WynnTowers: return towersRole->currentText();
    default: return ui->entry_role->text().trimmed();
    }
}

QString ACS_Wynn_Builder::buildPreviewList() {
    const int site = ui->siteTabs->currentIndex();
    const auto target = apData.target(site);
    const QString role = selectedArubaRole();
    const auto security = chkArubaSplashPage->isChecked() ? QString("Open with splash page")
        : chkArubaNoPassword->isChecked() ? QString("Open") : ui->combo_auth->currentText();
    QStringList rows;
#ifndef ACS_ROOM_WORKFLOW
    if (site==WynnTowers && towersAction) {
        const auto action=towersAction->currentIndex();
        const auto groups=getSelectedGroups();
        rows << previewField("Site",siteDisplayName(site)) << previewField("Controller",target.ip)
             << previewField("Action",towersAction->currentText());
        if (action==NewWlan)
            rows << previewField("SSID",ui->entry_essid->text().trimmed())
                 << previewField("Visibility",chkHideSsid->isChecked()?"Hidden":"Broadcast")
                 << previewField("Security",security) << previewField("VLAN",ui->entry_vlan->text())
                 << previewField("User role",role);
        else if (action==LinkWlan)
            rows << previewField("Profile",towersExisting->text().trimmed());
        rows << previewGroups(groups);
        if (action==NewWlan && groups.isEmpty()) rows<<"WLAN only. No AP group will broadcast it.";
        if (groups.contains(kOfficeGroup)) rows<<"This affects every AP in ACS_Office.";
        if (groups.contains("Fairway-Villa-Wireless")) rows<<"Fairway applies to every AP in that group.";
        else if (!groups.isEmpty() && customDestination(groups.first()))
            rows<<"No APs will move. Existing hotel WLANs are not copied.";
        return rows.join("\n\n");
    }
#endif
    rows << previewField("Site", siteDisplayName(site))
         << previewField("Controller", target.ip)
         << previewField("SSID", ui->entry_essid->text())
         << previewField("Visibility", chkHideSsid->isChecked() ? "Hidden" : "Broadcast")
         << previewField("Security", security)
         << previewField("VLAN", ui->entry_vlan->text())
         << previewField("User role", role.isEmpty() ? target.role : role)
         << previewGroups(getSelectedGroups());
    return rows.join("\n\n");
}

QStringList ACS_Wynn_Builder::getCiscoWynnApGroups() const {
    QStringList groups;

    auto appendUnique = [&groups](const QStringList& source) {
        for (const QString& group : source) {
            if (!group.isEmpty() && group != "default" && !groups.contains(group))
                groups << group;
        }
    };

    if (chk_cisco_legacy && chk_cisco_legacy->isChecked()) appendUnique(apData.wynnLegacy);
    if (chk_cisco_expansion && chk_cisco_expansion->isChecked()) appendUnique(apData.wynnExpansion);
    if (chk_cisco_encore && chk_cisco_encore->isChecked()) appendUnique(apData.encoreMain);

    if (tree_cisco_wynn) {
        for (int i = 0; i < tree_cisco_wynn->topLevelItemCount(); ++i) {
            QTreeWidgetItem* parent = tree_cisco_wynn->topLevelItem(i);
            for (int j = 0; j < parent->childCount(); ++j) {
                QTreeWidgetItem* child = parent->child(j);
                if (child->checkState(0) == Qt::Checked)
                    appendUnique({ child->data(0, Qt::UserRole).toString() });
            }
        }
    }

    return groups;
}

QStringList ACS_Wynn_Builder::getCiscoWynnMiscGroups() const {
    return ciscoWizardMiscGroups();
}

QString ACS_Wynn_Builder::buildCiscoPreview() const {
    QStringList rows;
    rows << previewField("Company", ciscoCompanyName->text())
         << previewField("Removal date", ciscoRemovalDate->text())
         << previewField("SSID", ciscoSsid->text())
         << previewField("WLAN ID", ciscoWlanId->text())
         << previewField("Max clients", ciscoMaxClients->text())
         << previewField("VLAN", ciscoVlan->currentText())
         << previewField("Security", chkCiscoSplashPage->isChecked() ? "Open with splash page"
              : chkCiscoNoPassword->isChecked() ? "Open" : "WPA2-PSK")
         << previewGroups(getCiscoWynnApGroups());
    return rows.join("\n\n");
}

// FIX (C++ Code): Delegates to the shared buildArubaConfig() free function.
QString ACS_Wynn_Builder::buildConfigScript() {
#ifndef ACS_ROOM_WORKFLOW
    if (ui->siteTabs->currentIndex()==WynnTowers) return towersScript(false);
#endif
    QString ssid = ui->entry_essid->text().trimmed();
    if (ssid.isEmpty()) return "! ERROR: Please enter a Broadcast SSID.";

    const bool splashPage = chkArubaSplashPage && chkArubaSplashPage->isChecked();
    QString auth = splashPage ? "Open" : ui->combo_auth->currentText();
    QString psk = ui->entry_psk->text();

    return buildArubaConfig(ssid,
        ui->entry_vlan->text(),
        auth, psk,
        selectedArubaRole(),
        chkHideSsid && chkHideSsid->isChecked(),
        splashPage,
        ui->siteTabs->currentIndex(),
        getSelectedGroups(),
        apData);
}

QString ACS_Wynn_Builder::buildCiscoConfigScript() {
    return buildCiscoWlanConfig(
        ciscoSsid->text().trimmed(),
        ciscoVlan->currentText().trimmed(),
        ciscoPassword->text(),
        ciscoWlanId->text().trimmed(),
        ciscoCompanyName->text().trimmed(),
        ciscoRemovalDate->text().trimmed(),
        ciscoMaxClients->text().trimmed(),
        ciscoSecurity(chkCiscoNoPassword->isChecked(), chkCiscoSplashPage->isChecked()),
        getCiscoWynnApGroups()
    );
}

// ====================================================
// BUTTON SLOTS
// ====================================================

void ACS_Wynn_Builder::updateLivePreview() {
    const bool cisco = modeTabs && modeTabs->currentIndex() == 1;
    setOutputText(cisco ? buildCiscoPreview() : buildPreviewList(), OutputKind::Preview);
    updateApGroupSelectionSummary();
}

void ACS_Wynn_Builder::on_btn_generate_clicked() {
    setOutputText(buildConfigScript(), OutputKind::Generated);
}

void ACS_Wynn_Builder::on_btn_generate_cisco_clicked() {
    setOutputText(buildCiscoConfigScript(), OutputKind::Generated);
}

void ACS_Wynn_Builder::on_modeTabs_currentChanged(int) {
    syncModeUi();
    updateLivePreview();
}

void ACS_Wynn_Builder::on_btn_update_app_clicked() {
    checkForUpdates(true, false);
}

void ACS_Wynn_Builder::on_btn_select_ap_groups_clicked() {
    const bool isCiscoMode = modeTabs && modeTabs->currentIndex() == 1;
#ifndef ACS_ROOM_WORKFLOW
    if (!isCiscoMode && ui->siteTabs->currentIndex()==WynnTowers) {
        if (!towersGroupName().isEmpty() || towersAction->currentIndex()==GroupOnly) return;
        showApGroupSelectorDialog("Select existing Wynn Towers AP groups",tree_towers);
        return;
    }
#endif
    if (isCiscoMode) {
        showApGroupSelectorDialog("Select Cisco AP groups", tree_cisco_wynn);
        return;
    }

    showApGroupSelectorDialog(
        QString("Select %1 AP groups").arg(siteDisplayName(ui->siteTabs->currentIndex())),
        activeArubaTree());
}

void ACS_Wynn_Builder::on_btn_remove_clicked() {
#ifndef ACS_ROOM_WORKFLOW
    if (ui->siteTabs->currentIndex()==WynnTowers) {
        setOutputText(towersScript(true),OutputKind::Removal);
        return;
    }
#endif
    QString ssid = ui->entry_essid->text().trimmed();
    if (ssid.isEmpty()) {
        QMessageBox::warning(this, "Error", "Please specify the SSID you want to remove.");
        return;
    }

    int     idx = ui->siteTabs->currentIndex();
    const QString path = currentArubaConfigPath();
    const QStringList groups = getSelectedGroups();
    if (!safeCliValue(ssid) || !safeCliValue(path) || !validGroupList(groups) || groups.isEmpty()) {
        setOutputText("! ERROR: Check SSID and select the AP groups before removal.",OutputKind::Removal);
        return;
    }
    if (idx == WynnTowers) {
        setOutputText("! ERROR: Use Room WiFi to review Towers removals.",OutputKind::Removal);
        return;
    }

    QStringList config;
    config << "! === REMOVAL SCRIPT FOR: " + ssid + " ===";
    // Same site stamp as the build script: a removal aimed at the wrong property
    // is every bit as damaging as a create aimed at the wrong property.
    config << "! TARGET SITE: " + siteDisplayName(idx);
    config << "! TARGET CONTROLLER: " + currentArubaControllerIp();
    config << "! CONFIG NODE: " + path;
    config << nodeCommandForSite(idx, path);
    config << "configure terminal";

    for (const QString& g : groups) {
        config << "ap-group \"" + g + "\"" << "  no virtual-ap \"" + ssid + "\"" << "!";
    }
    config << "no wlan virtual-ap \"" + ssid + "\"";
    config << "no wlan ssid-profile \"" + ssid + "\"";
    config << "no wlan ht-ssid-profile \"" + ssid + "\"";
    config << "no aaa profile \"" + ssid + "\"";
    config << "no aaa authentication dot1x \"" + ssid + "\"";
    config << "end";
    // Dropped for the same reason as the build script: the controllers reject
    // "configuration commit" outright, so it never applied anything.
    config << "write memory";

    setOutputText(config.join("\n"), OutputKind::Removal);
    statusBar()->showMessage("Removal script generated.", 3000);
}

void ACS_Wynn_Builder::handleSshLog(QString message) {
    appendOutputText(message, "Deployment console");
}

void ACS_Wynn_Builder::on_btn_deploy_clicked() {
    if (controllerDeploying || controllerTrustThread || !ui->btn_test_ssh->isEnabled()) return;
#ifdef ACS_QA_BUILD
    statusBar()->showMessage("Controller writes are disabled in QA.",5000);
    return;
#endif
    const bool isCiscoMode = modeTabs && modeTabs->currentIndex() == 1;
    QString script = ui->text_output->toPlainText();
    if (!ui->btn_deploy->isEnabled() || script.trimmed().isEmpty()
        || script.contains("PREVIEW") || script.startsWith("! ERROR:")) {
        QMessageBox::warning(this, "Wait!",
            "Generate a script and review it before deploying.");
        return;
    }

    QString ip = isCiscoMode ? ui->entry_ip->text().trimmed() : currentArubaControllerIp();
    QString user = ui->entry_user->text().trimmed();
    QString pass = ui->entry_ssh_pass->text();

    if (ip.isEmpty()) {
        QMessageBox::warning(this, "SSH Error",
            isCiscoMode
            ? QString("Please enter the Cisco controller IP address.")
            : QString("No controller IP is configured for the selected site."));
        return;
    }

    if (isCiscoMode && (script.contains("! TARGET SITE:", Qt::CaseInsensitive)
                        || ip.compare(apData.towers.ip, Qt::CaseInsensitive)==0)) {
        QMessageBox::warning(this, "Check Cisco Target", "Use a Cisco script and Cisco controller.");
        return;
    }
    if (!isCiscoMode && !matchesArubaTarget(script, ui->siteTabs->currentIndex(), apData)) {
        QMessageBox::critical(this, "Check Aruba Target",
            QString("The script does not identify the selected target, %1 at %2 (%3).\n\n"
                    "Verify the site and AP groups, then regenerate the script before deploying.")
                .arg(siteDisplayName(ui->siteTabs->currentIndex()), ip, currentArubaConfigPath()));
        return;
    }

#ifndef ACS_ROOM_WORKFLOW
    if (!isCiscoMode && ui->siteTabs->currentIndex()==WynnTowers) {
        const auto *doc = ui->text_output->document();
        const bool detach = doc->property("removal").toBool();
        if (!doc->property("script").toBool() || doc->isModified() || script!=towersScript(detach)) {
            QMessageBox::warning(this,"Review Wynn Towers","Generate a fresh script from the Towers form. Edited scripts cannot be deployed here.");
            return;
        }
        if (!confirmTowersDeployment(detach)) return;
    }
#endif

    // The reuse decision has to happen after the target is resolved, so switching
    // the site tab forces a fresh login instead of reusing the other site's socket.
    const bool hasReusableSession = hasActiveControllerSession(isCiscoMode, ip, user);
    const bool hasMismatchedSession = !hasReusableSession && hasControllerSessionInMode(isCiscoMode);

    if (!hasReusableSession && user.isEmpty()) {
        QMessageBox::warning(this, "SSH Error", "Please enter the controller username.");
        return;
    }

    if (!hasReusableSession && pass.isEmpty()) {
        QMessageBox::warning(this, "SSH Error", "Please enter the controller password.");
        return;
    }

    setOutputText(QString(), OutputKind::Deployment);

    // FIX (UI/UX): Show "Deploying..." while the operation is in progress
    // so the user has clear visual feedback that something is happening.
    ui->btn_deploy->setEnabled(false);
    controllerDeploying = true;
    ui->btn_deploy->setText("Deploying...");
    this->statusBar()->showMessage(
        isCiscoMode
        ? "Deploying to Cisco controller..."
        : "Deploying to Aruba controller...",
        10000
    );

    // The target is announced before any branch below, so the transcript always
    // names the controller that is actually about to be written to - including
    // on the session-reuse path, which previously logged nothing at all.
    if (!isCiscoMode) {
        if (ui->entry_ip && ui->entry_ip->text().trimmed() != ip)
            ui->entry_ip->setText(ip);
        if (ui->entry_path && ui->entry_path->text().trimmed() != currentArubaConfigPath())
            ui->entry_path->setText(currentArubaConfigPath());
        appendOutputText(
            QString(">>> Aruba site target resolved from the active tab: %1 (%2)")
                .arg(siteDisplayName(ui->siteTabs->currentIndex()), ip),
            "Deployment console");
    }

    if (hasReusableSession) {
        appendOutputText(
            QString(isCiscoMode
                ? ">>> Using the active Cisco session from CONNECT to %1. No new login will be attempted."
                : ">>> Using the active Aruba session to %1. No new login will be attempted.").arg(ip),
            "Deployment console");
        QMetaObject::invokeMethod(persistentSessionManager, "deployPersistent", Qt::QueuedConnection,
            Q_ARG(QString, script));
        return;
    }

    if (isCiscoMode) {
        appendOutputText(hasMismatchedSession
            ? QString(">>> ERROR: The active Cisco session is logged in to %1, but this deploy targets %2. "
                      "Click DISCONNECT, then CONNECT to the target before deploying.")
                  .arg(ciscoSessionIp.isEmpty() ? QString("another controller") : ciscoSessionIp, ip)
            : QString(">>> ERROR: No active Cisco session is connected. Click CONNECT first, then deploy."),
            "Deployment console");
        controllerDeploying = false;
        ui->btn_deploy->setText("Deploy");
        updateCiscoConnectionUi();
        this->statusBar()->showMessage(hasMismatchedSession
            ? "The connected Cisco controller does not match the deploy target."
            : "Connect to Cisco before deploying.", 5000);
        return;
    }

    // A live Aruba session pointed somewhere else is not silently reused; the
    // connect below tears it down and logs in to the resolved controller instead.
    if (hasMismatchedSession) {
        appendOutputText(
            QString(">>> The open Aruba session is logged in to %1. Closing it and logging in to %2 for this deploy.")
                .arg(ciscoSessionIp.isEmpty() ? QString("another controller") : ciscoSessionIp, ip),
            "Deployment console");
    }

    DeploymentOptions deployOptions;
    deployOptions.sendInitialEnter = isCiscoMode;
    deployOptions.useCiscoShellLogin = isCiscoMode;

    if (hasFreshTrustedControllerPreflight(ip, user, deployOptions)) {
        ui->text_output->appendPlainText(">>> Reusing recent controller preflight result.");
        pendingPersistentDeploy = true;
        pendingPersistentDeployIsCiscoMode = isCiscoMode;
        pendingPersistentDeployScript = script;
        appendOutputText(isCiscoMode
            ? ">>> Connecting persistent Cisco session for deployment..."
            : ">>> Connecting persistent Aruba session for deployment...",
            "Deployment console");
        this->statusBar()->showMessage(
            isCiscoMode ? "Connecting Cisco session for deployment..." : "Connecting Aruba session for deployment...",
            10000);
        QMetaObject::invokeMethod(persistentSessionManager, "connectPersistent", Qt::QueuedConnection,
            Q_ARG(QString, ip),
            Q_ARG(QString, user),
            Q_ARG(QString, pass),
            Q_ARG(bool, isCiscoMode), Q_ARG(bool, deployOptions.keyboardInteractive));
        return;
    }

    ui->text_output->appendPlainText(">>> Verifying controller reachability and host trust...");
    this->statusBar()->showMessage("Checking controller reachability and host trust...", 10000);

    auto trustResult = std::make_shared<HostTrustProbeResult>();
    controllerTrustThread = QThread::create([trustResult, ip, user, deployOptions]() {
        *trustResult = inspectTrustedHost(ip, user, deployOptions);
    });

    QThread* trustThread = controllerTrustThread;
    connect(trustThread, &QThread::finished, this,
        [this, trustThread, trustResult, ip, user, pass, deployOptions, isCiscoMode, script]() {
            if (controllerTrustThread == trustThread)
                controllerTrustThread = nullptr;
            trustThread->deleteLater();

            auto restoreDeployUi = [this]() {
                controllerDeploying = false;
                ui->btn_deploy->setEnabled(true);
                ui->btn_deploy->setText("Deploy");
                updateCiscoConnectionUi();
                this->statusBar()->showMessage("Deployment cancelled.", 5000);
            };

            if (!trustResult->errorMessage.isEmpty()) {
                clearTrustedControllerPreflightCache();
                appendOutputText(">>> ERROR: " + trustResult->errorMessage, "Deployment console");
                restoreDeployUi();
                return;
            }

            if (trustResult->needsApproval) {
                QMessageBox trustPrompt(this);
                trustPrompt.setIcon(QMessageBox::Warning);
                trustPrompt.setWindowTitle("Trust Controller Host Key");
                trustPrompt.setText(QString("Trust this %1 controller?").arg(isCiscoMode ? "Cisco" : "Aruba"));
                trustPrompt.setInformativeText(
                    QString("Controller: %1\nStatus: %2\nSHA-256 fingerprint: %3")
                        .arg(ip, trustResult->stateLabel, trustResult->fingerprint));
                QPushButton* trustButton = trustPrompt.addButton("Trust", QMessageBox::AcceptRole);
                trustPrompt.addButton(QMessageBox::Cancel);
                trustPrompt.exec();

                if (trustPrompt.clickedButton() != trustButton) {
                    clearTrustedControllerPreflightCache();
                    appendOutputText(">>> ERROR: Host trust was cancelled.", "Deployment console");
                    restoreDeployUi();
                    return;
                }

                QString saveTrustError;
                if (!saveTrustedHost(ip, user, deployOptions, trustResult->fingerprint, &saveTrustError)) {
                    clearTrustedControllerPreflightCache();
                    appendOutputText(">>> ERROR: " + saveTrustError, "Deployment console");
                    restoreDeployUi();
                    return;
                }
            }

            rememberTrustedControllerPreflight(ip, user, deployOptions);
            pendingPersistentDeploy = true;
            pendingPersistentDeployIsCiscoMode = isCiscoMode;
            pendingPersistentDeployScript = script;
            appendOutputText(isCiscoMode
                ? ">>> Connecting persistent Cisco session for deployment..."
                : ">>> Connecting persistent Aruba session for deployment...",
                "Deployment console");
            this->statusBar()->showMessage(
                isCiscoMode ? "Connecting Cisco session for deployment..." : "Connecting Aruba session for deployment...",
                10000);
            QMetaObject::invokeMethod(persistentSessionManager, "connectPersistent", Qt::QueuedConnection,
                Q_ARG(QString, ip),
                Q_ARG(QString, user),
                Q_ARG(QString, pass),
                Q_ARG(bool, isCiscoMode), Q_ARG(bool, deployOptions.keyboardInteractive));
        });
    controllerTrustThread->start();
}

void ACS_Wynn_Builder::on_btn_test_ssh_clicked() {
    if (!modeTabs || modeTabs->currentIndex() != 1 || controllerDeploying || pendingPersistentDeploy
        || controllerTrustThread || !ui->btn_test_ssh->isEnabled())
        return;

    const QString ip = ui->entry_ip->text().trimmed();
    if (hasControllerSessionInMode(true)) {
        pendingAutoCiscoWlanIdSelection = false;
        QMetaObject::invokeMethod(persistentSessionManager, "disconnectPersistent", Qt::QueuedConnection);
        updateCiscoConnectionUi();
        this->statusBar()->showMessage("Cisco controller disconnected.", 5000);
        return;
    }

    const QString user = ui->entry_user->text().trimmed();
    const QString pass = ui->entry_ssh_pass->text();

    if (ip.isEmpty()) {
        QMessageBox::warning(this, "SSH Error", "Please enter the controller IP address.");
        return;
    }

    if (user.isEmpty()) {
        QMessageBox::warning(this, "SSH Error", "Please enter the controller username.");
        return;
    }

    if (pass.isEmpty()) {
        QMessageBox::warning(this, "SSH Error", "Please enter the controller password.");
        return;
    }

    setOutputText(QString(), OutputKind::Deployment);
    ui->text_output->appendPlainText(">>> Starting Cisco controller connection...");

    ui->btn_test_ssh->setEnabled(false);
    ui->btn_test_ssh->setText("Connecting...");
    ui->btn_deploy->setEnabled(false);
    pendingAutoCiscoWlanIdSelection = true;
    statusBar()->showMessage("Connecting to Cisco controller...", 10000);

    DeploymentOptions deployOptions;
    deployOptions.sendInitialEnter = true;
    deployOptions.useCiscoShellLogin = true;
    deployOptions.testOnly = true;

    if (hasFreshTrustedControllerPreflight(ip, user, deployOptions)) {
        ui->text_output->appendPlainText(">>> Reusing recent controller preflight result.");
        QMetaObject::invokeMethod(persistentSessionManager, "connectPersistent", Qt::QueuedConnection,
            Q_ARG(QString, ip),
            Q_ARG(QString, user),
            Q_ARG(QString, pass),
            Q_ARG(bool, true), Q_ARG(bool, false));
        return;
    }

    ui->text_output->appendPlainText(">>> Verifying controller reachability and host trust...");
    this->statusBar()->showMessage("Checking controller reachability and host trust...", 10000);

    auto trustResult = std::make_shared<HostTrustProbeResult>();
    controllerTrustThread = QThread::create([trustResult, ip, user, deployOptions]() {
        *trustResult = inspectTrustedHost(ip, user, deployOptions);
    });

    QThread* trustThread = controllerTrustThread;
    connect(trustThread, &QThread::finished, this,
        [this, trustThread, trustResult, ip, user, pass, deployOptions]() {
            if (controllerTrustThread == trustThread)
                controllerTrustThread = nullptr;
            trustThread->deleteLater();

            auto restoreConnectUi = [this](const QString &error) {
                clearTrustedControllerPreflightCache();
                pendingAutoCiscoWlanIdSelection = false;
                ui->btn_test_ssh->setEnabled(true);
                updateCiscoConnectionUi();
                statusBar()->showMessage("SSH connection cancelled.", 5000);
                appendOutputText(">>> ERROR: " + error, "Deployment console");
            };

            if (!trustResult->errorMessage.isEmpty()) {
                restoreConnectUi(trustResult->errorMessage);
                return;
            }

            if (trustResult->needsApproval) {
                QMessageBox trustPrompt(this);
                trustPrompt.setIcon(QMessageBox::Warning);
                trustPrompt.setWindowTitle("Trust Controller Host Key");
                trustPrompt.setText("Trust this Cisco controller?");
                trustPrompt.setInformativeText(
                    QString("Controller: %1\nStatus: %2\nSHA-256 fingerprint: %3")
                        .arg(ip, trustResult->stateLabel, trustResult->fingerprint));
                QPushButton* trustButton = trustPrompt.addButton("Trust", QMessageBox::AcceptRole);
                trustPrompt.addButton(QMessageBox::Cancel);
                trustPrompt.exec();

                if (trustPrompt.clickedButton() != trustButton) {
                    restoreConnectUi("Host trust was cancelled.");
                    return;
                }

                QString trustError;
                if (!saveTrustedHost(ip, user, deployOptions, trustResult->fingerprint, &trustError)) {
                    restoreConnectUi(trustError);
                    return;
                }
            }

            rememberTrustedControllerPreflight(ip, user, deployOptions);
            ui->text_output->appendPlainText(">>> Controller preflight passed. Opening persistent session...");
            QMetaObject::invokeMethod(persistentSessionManager, "connectPersistent", Qt::QueuedConnection,
                Q_ARG(QString, ip),
                Q_ARG(QString, user),
                Q_ARG(QString, pass),
                Q_ARG(bool, true), Q_ARG(bool, false));
        });
    controllerTrustThread->start();
}

void ACS_Wynn_Builder::on_btn_check_wlan_ids_clicked() {
    if (!(modeTabs && modeTabs->currentIndex() == 1))
        return;

    if (!hasActiveControllerSession(true,ui->entry_ip->text().trimmed(),ui->entry_user->text().trimmed())) {
        QMessageBox::warning(this, "Cisco Session", "Connect to the Cisco controller first.");
        return;
    }

    setOutputText(QString(), OutputKind::WlanIds);
    if (btnCheckWlanIds)
        btnCheckWlanIds->setEnabled(false);
    this->statusBar()->showMessage("Checking Cisco WLAN IDs...", 10000);
    QMetaObject::invokeMethod(persistentSessionManager, "checkWlanIdsPersistent", Qt::QueuedConnection);
}

void ACS_Wynn_Builder::on_btn_copy_clicked() {
    QGuiApplication::clipboard()->setText(ui->text_output->toPlainText());
    ui->btn_copy->setText("Copied");
    this->statusBar()->showMessage("Copied to clipboard.", 3000);
    QTimer::singleShot(2000, this, [=]() { ui->btn_copy->setText("Copy"); });
}

void ACS_Wynn_Builder::on_btn_open_mremote_clicked() {
    const QString mremotePath = resolveMRemotePath();
    if (mremotePath.isEmpty()) {
        this->statusBar()->showMessage("mRemoteNG path was not selected.", 5000);
        return;
    }

    const QString currentScript = ui->text_output->toPlainText().trimmed();
    if (!ui->text_output->property("preview").toBool() && !currentScript.isEmpty() && !currentScript.contains("PREVIEW")) {
        QGuiApplication::clipboard()->setText(currentScript);
        handleSshLog(">>> Current script copied to clipboard for mRemote paste.");
    }

    if (!QProcess::startDetached(mremotePath, QStringList())) {
        QMessageBox::warning(this, "mRemoteNG", "Unable to open mRemoteNG from:\n" + mremotePath);
        return;
    }

    this->statusBar()->showMessage("mRemoteNG opened.", 5000);
}

void ACS_Wynn_Builder::on_btn_reset_clicked() {
    ui->entry_essid->clear();
    ui->entry_vlan->clear();
    ui->entry_psk->clear();
    arubaWynnRole.clear();
    stationsRole->setCurrentText(apData.stations.role);
    towersRole->setCurrentText(apData.towers.role);
#ifndef ACS_ROOM_WORKFLOW
    towersGroup->clear();
    towersExisting->clear();
    towersAction->setCurrentIndex(NewWlan);
#endif

    ui->combo_auth->clear();
    ui->combo_auth->addItems({ "WPA2-PSK", "Open" });
    ui->combo_auth->setCurrentIndex(0);

    for (auto* tree : { tree_wynn, tree_stations, tree_towers }) {
        for (int i = 0; i < tree->topLevelItemCount(); ++i) {
            auto* parent = tree->topLevelItem(i);
            for (int j = 0; j < parent->childCount(); ++j)
                parent->child(j)->setCheckState(0, Qt::Unchecked);
        }
    }

    search_wynn->clear();
    search_stations->clear();

    ui->chk_wynn_legacy->setChecked(false);
    ui->chk_encore_conv->setChecked(false);
    ui->chk_wynn_exp->setChecked(false);
    ui->chk_s_redrock->setChecked(false);
    ui->chk_s_gvr->setChecked(false);
    ui->chk_s_durango->setChecked(false);
    if (chkHideSsid) chkHideSsid->setChecked(false);
    if (chkArubaSplashPage) chkArubaSplashPage->setChecked(false);

    if (ciscoCompanyName) ciscoCompanyName->clear();
    if (ciscoRemovalDate) ciscoRemovalDate->clear();
    if (ciscoSsid) ciscoSsid->clear();
    if (ciscoPassword) ciscoPassword->clear();
    if (ciscoWlanId) ciscoWlanId->clear();
    if (ciscoMaxClients) ciscoMaxClients->setText("10");
    if (ciscoVlan) ciscoVlan->setCurrentText(QString());
    if (search_cisco_wynn) search_cisco_wynn->clear();
    if (chk_cisco_legacy) chk_cisco_legacy->setChecked(false);
    if (chk_cisco_encore) chk_cisco_encore->setChecked(false);
    if (chk_cisco_expansion) chk_cisco_expansion->setChecked(false);
    chkCiscoSplashPage->setChecked(false);
    chkCiscoNoPassword->setChecked(false);
    if (tree_cisco_wynn) {
        for (int i = 0; i < tree_cisco_wynn->topLevelItemCount(); ++i) {
            QTreeWidgetItem* parent = tree_cisco_wynn->topLevelItem(i);
            for (int j = 0; j < parent->childCount(); ++j)
                parent->child(j)->setCheckState(0, Qt::Unchecked);
        }
    }

    on_siteTabs_currentChanged(ui->siteTabs->currentIndex());
    syncModeUi();
    // Clears any inline "invalid" borders left over from the previous entry so a
    // freshly reset form never starts out marked red.
    clearInlineValidationState();
    updateLivePreview();
    statusBar()->showMessage("Form reset.", 3000);
}

void ACS_Wynn_Builder::on_btn_wizard_clicked() {
    if (controllerDeploying) return;
    QWizard wizard(this);
    wizard.setWindowTitle((modeTabs && modeTabs->currentIndex() == 1)
        ? "Cisco Deployment Wizard"
        : "ACS Deployment Wizard");
    wizard.resize(650, 700);
    wizard.setWizardStyle(QWizard::ModernStyle);
    wizard.setButtonText(QWizard::CommitButton, "Deploy configuration");

    if (modeTabs && modeTabs->currentIndex() == 1) {
        const bool hasActiveCiscoConnection = hasActiveCiscoSession();
        QStringList interfaceOptions = apData.ciscoInterfaces;
        for (const QString& fallbackInterface : defaultCiscoInterfaceList()) {
            if (!interfaceOptions.contains(fallbackInterface))
                interfaceOptions << fallbackInterface;
        }
        interfaceOptions.sort();

        CiscoConnectWizardPage* connectPage = nullptr;
        const QString detailsTitle = hasActiveCiscoConnection
            ? "Step 1: Cisco WLAN Details"
            : "Step 2: Cisco WLAN Details";
        const QString groupsTitle = hasActiveCiscoConnection
            ? "Step 2: Cisco AP Group Selection"
            : "Step 3: Cisco AP Group Selection";
        const QString previewTitle = hasActiveCiscoConnection
            ? "Step 3: Cisco Configuration Preview"
            : "Step 4: Cisco Configuration Preview";
        const QString deployTitle = hasActiveCiscoConnection
            ? "Step 4: Cisco Deployment"
            : "Step 5: Cisco Deployment";

        if (!hasActiveCiscoConnection)
            connectPage = new CiscoConnectWizardPage(this, "Step 1: Cisco Controller Connection");

        CiscoWizardPage1* p1 = new CiscoWizardPage1(interfaceOptions, detailsTitle);
        CiscoWizardPage2* p2 = new CiscoWizardPage2(apData, groupsTitle);
        CiscoWizardPage3* p3 = new CiscoWizardPage3(p2, previewTitle);

        DeploymentOptions deployOptions;
        deployOptions.sendInitialEnter = true;
        deployOptions.useCiscoShellLogin = true;
        WizardPage6* deployPage = new WizardPage6(
            p3->configPreview,
            this,
            deployOptions,
            deployTitle
        );

        if (connectPage)
            wizard.addPage(connectPage);
        wizard.addPage(p1);
        wizard.addPage(p2);
        wizard.addPage(p3);
        wizard.addPage(deployPage);

        wizard.setField("cisco_company", ciscoCompanyName ? ciscoCompanyName->text() : QString());
        wizard.setField("cisco_removal", ciscoRemovalDate ? ciscoRemovalDate->text() : QString());
        wizard.setField("cisco_ssid", ciscoSsid ? ciscoSsid->text() : QString());
        wizard.setField("cisco_psk", ciscoPassword ? ciscoPassword->text() : QString());
        wizard.setField("cisco_no_password", chkCiscoNoPassword->isChecked());
        wizard.setField("cisco_splash_page", chkCiscoSplashPage->isChecked());
        wizard.setField("cisco_wlan_id", ciscoWlanId ? ciscoWlanId->text() : QString());
        wizard.setField("cisco_max_clients", ciscoMaxClients ? ciscoMaxClients->text() : QString());
        wizard.setField("cisco_vlan", ciscoVlan ? ciscoVlan->currentText() : QString());
        wizard.setField("ip", apData.ciscoControllerIp);
        wizard.setField("user", ui->entry_user->text().trimmed());
        wizard.setField("pass", ui->entry_ssh_pass->text());

        if (chk_cisco_legacy) p2->chkLegacy->setChecked(chk_cisco_legacy->isChecked());
        if (chk_cisco_encore) p2->chkEncore->setChecked(chk_cisco_encore->isChecked());
        if (chk_cisco_expansion) p2->chkExpansion->setChecked(chk_cisco_expansion->isChecked());

        if (tree_cisco_wynn) {
            for (int i = 0; i < tree_cisco_wynn->topLevelItemCount(); ++i) {
                QTreeWidgetItem* sourceParent = tree_cisco_wynn->topLevelItem(i);
                for (int j = 0; j < sourceParent->childCount(); ++j) {
                    QTreeWidgetItem* sourceChild = sourceParent->child(j);
                    if (sourceChild->checkState(0) != Qt::Checked)
                        continue;
                    p2->initialCheckedGroups << sourceChild->data(0, Qt::UserRole).toString();
                }
            }
        }

        p2->initializePage();

        if (wizard.exec() == QDialog::Accepted)
            setOutputText(p3->configPreview->toPlainText(), OutputKind::Generated);
        return;
    }

    // FIX (Architecture): Pass apData copies so wizard pages are fully decoupled
    // from the main window — no qobject_cast, no public member access.
    WizardPage4* p4 = new WizardPage4(apData);
    WizardPage5* p5 = new WizardPage5(p4, apData);

    wizard.addPage(new WizardPage1);
    wizard.addPage(new WizardPage2);
    wizard.addPage(new WizardPageSite(false)); // Towers has a dedicated, reviewed workflow.
    wizard.addPage(p4);
    wizard.addPage(new WizardPageTarget(apData));
    wizard.addPage(p5);
    wizard.addPage(new WizardPage6(p5->configPreview, this));

    syncArubaTargetFields();
    wizard.setField("auth", ui->combo_auth->currentText());
    wizard.setField("psk", ui->entry_psk->text());
    wizard.setField("splash_page_aruba", chkArubaSplashPage->isChecked());
    wizard.setField("site", ui->siteTabs->currentIndex());
    wizard.setField("stationsRole", stationsRole->currentText());
    wizard.setField("towersRole", towersRole->currentText());
    wizard.setField("ip", currentArubaControllerIp());
    wizard.setField("user", ui->entry_user->text().trimmed());
    wizard.setField("pass", ui->entry_ssh_pass->text());

    if (wizard.exec() == QDialog::Accepted)
        setOutputText(p5->configPreview->toPlainText(), OutputKind::Generated);
}

// ====================================================
// SITE TAB CHANGED
// ====================================================

void ACS_Wynn_Builder::on_siteTabs_currentChanged(int index) {
    syncArubaTargetFields();
    const auto target = apData.target(index);
    QWidget* roleField = ui->entry_role;
    if (index == Stations) roleField = stationsRole;
    if (index == WynnTowers) roleField = towersRole;
    ui->label_role->setBuddy(roleField);
    ui->entry_role->setVisible(index == WynnEncore);
    stationsRole->setVisible(index == Stations);
    towersRole->setVisible(index == WynnTowers);
    if (index == WynnEncore) {
        ui->entry_role->setText(arubaWynnRole.isEmpty() ? target.role : arubaWynnRole);
        ui->entry_role->setPlaceholderText(target.role);
    }

    // FIX (Correctness): the site tab is the Aruba target selector, so an open
    // Aruba session that points at the site we just left is no longer valid.
    // Dropping it here keeps the session state honest instead of leaving a socket
    // to the previous controller alive behind an IP field that says otherwise.
    dropStaleArubaSession();

    updateBuyoutOptionsUi();
    if (!modeTabs || modeTabs->currentIndex() == 0)
        updateLivePreview();
}

// Closes a live Aruba session whose controller no longer matches the selected
// site. A Cisco session is left alone: it is owned by the CONNECT button and is
// unrelated to the Aruba site tabs.
void ACS_Wynn_Builder::dropStaleArubaSession() {
    if (!persistentSessionManager || !hasControllerSessionInMode(false))
        return;

    const QString target = currentArubaControllerIp();
    if (normalizedControllerIdentity(ciscoSessionIp) == normalizedControllerIdentity(target))
        return;

    // Reported on the status bar rather than the output panel: the panel is about
    // to be repainted with the new site's live preview anyway.
    this->statusBar()->showMessage(
        QString("Site changed. Closed the Aruba session to %1; the next deploy logs in to %2.")
            .arg(ciscoSessionIp.isEmpty() ? QString("the previous controller") : ciscoSessionIp, target),
        6000);
    QMetaObject::invokeMethod(persistentSessionManager, "disconnectPersistent", Qt::QueuedConnection);
}

QString ACS_Wynn_Builder::currentArubaControllerIp() const {
    return apData.target(ui->siteTabs->currentIndex()).ip;
}

QString ACS_Wynn_Builder::currentArubaConfigPath() const {
    return apData.target(ui->siteTabs->currentIndex()).path;
}

void ACS_Wynn_Builder::syncArubaTargetFields() {
    if (!ui || !ui->entry_ip || !ui->entry_path)
        return;

    ui->entry_ip->setText(currentArubaControllerIp());
    ui->entry_path->setText(currentArubaConfigPath());
}

void ACS_Wynn_Builder::syncModeUi() {
    const bool isCiscoMode = modeTabs && modeTabs->currentIndex() == 1;
    const int minimumWindowHeight = isCiscoMode ? 560 : 540;

    ui->card1->setVisible(!isCiscoMode);
    ui->card4->setVisible(!isCiscoMode);

    ui->btn_wizard->setVisible(false);
    ui->btn_generate->setVisible(!isCiscoMode);
    ui->btn_remove->setVisible(!isCiscoMode);
    ui->btn_generate_cisco->setVisible(isCiscoMode);

    ui->btn_copy->setText("Copy");
    ui->btn_deploy->setText("Deploy");
    ui->btn_deploy->setEnabled(true);
    if (ui->btn_open_mremote)
        ui->btn_open_mremote->hide();
    if (ciscoFrame)
        ciscoFrame->setVisible(isCiscoMode);
    if (ciscoLoginFrame)
        ciscoLoginFrame->setVisible(isCiscoMode);

    if (isCiscoMode) {
        // A live session owns the target: re-entering Cisco mode must not snap the
        // field back to the configured default while a socket to a different
        // controller is still open, or the form and the session would disagree.
        ui->entry_ip->setText(hasControllerSessionInMode(true) && !ciscoSessionIp.isEmpty()
            ? ciscoSessionIp
            : apData.ciscoControllerIp);
        ui->entry_ip->setReadOnly(true);
        ui->entry_ip->setToolTip("Cisco controller IP. Edit it in the Cisco connection panel below.");
    }
    else {
        // FIX (Correctness): the Aruba target is owned by the site tab and the
        // deploy path reads it from there, so an editable field here would only
        // let the user type an IP that is then silently discarded - the same
        // reason entry_path is read-only.
        ui->entry_ip->setReadOnly(true);
        ui->entry_ip->setToolTip("Controller IP is selected by the site tab above.");
        syncArubaTargetFields();
        on_siteTabs_currentChanged(ui->siteTabs->currentIndex());
    }

    // Runs after entry_ip holds the mode's target, so the session-vs-target
    // comparison inside it is made against the IP the user is actually looking at.
    updateCiscoConnectionUi();

    setMinimumHeight(minimumWindowHeight);
    updateBuyoutOptionsUi();
    updateApGroupSelectionSummary();
    // Mode switch changes which fields are required (Aruba PSK vs Cisco PSK),
    // so the inline hints are recomputed for the newly visible form.
    revalidateInlineFields();
}

void ACS_Wynn_Builder::updateApGroupSelectionSummary() {
    if (!apGroupSummaryLabel)
        return;

    const bool isCiscoMode = modeTabs && modeTabs->currentIndex() == 1;
    const int count = isCiscoMode ? getCiscoWynnApGroups().size() : getSelectedGroups().size();
    apGroupSummaryLabel->setText(QString("%1 selected").arg(count));
#ifndef ACS_ROOM_WORKFLOW
    if (!isCiscoMode && ui->siteTabs->currentIndex()==WynnTowers && towersGroup) syncTowersForm();
#endif
}

void ACS_Wynn_Builder::updateBuyoutOptionsUi() {
    const bool isCiscoMode = modeTabs && modeTabs->currentIndex() == 1;
    const int site = ui->siteTabs->currentIndex();

    if (buyoutOptionsFrame)
        buyoutOptionsFrame->setVisible(isCiscoMode || site != WynnTowers);
    if (wynnBuyoutOptionsRow)
        wynnBuyoutOptionsRow->setVisible(!isCiscoMode && site == WynnEncore);
    if (stationsBuyoutOptionsRow)
        stationsBuyoutOptionsRow->setVisible(!isCiscoMode && site == Stations);
    if (ciscoBuyoutOptionsRow)
        ciscoBuyoutOptionsRow->setVisible(isCiscoMode);
}

void ACS_Wynn_Builder::showApGroupSelectorDialog(const QString& title, QTreeWidget* sourceTree) {
    if (!sourceTree)
        return;

    QDialog dialog(this);
    dialog.setWindowTitle(title);
    dialog.resize(500, 580);

    QVBoxLayout* layout = new QVBoxLayout(&dialog);
    QLineEdit* searchBox = new QLineEdit(&dialog);
    searchBox->setPlaceholderText("Search AP groups");
    QTreeWidget* dialogTree = apGroupPicker(&dialog);
    dialogTree->setAccessibleName("AP groups");
    searchBox->setClearButtonEnabled(true);
    searchBox->setAccessibleName("Search AP groups");
    dialogTree->setAlternatingRowColors(sourceTree->alternatingRowColors());
    auto* empty = new QLabel("No matching groups. Try another name or room number.", &dialog);
    empty->setWordWrap(true);
    empty->hide();

    for (int i = 0; i < sourceTree->topLevelItemCount(); ++i) {
        QTreeWidgetItem* sourceParent = sourceTree->topLevelItem(i);
        QTreeWidgetItem* dialogParent = sourceParent->clone();
        dialogTree->addTopLevelItem(dialogParent);
        dialogParent->setHidden(false);
        dialogParent->setExpanded(sourceTree==tree_towers);
        for (int j = 0; j < dialogParent->childCount(); ++j)
            dialogParent->child(j)->setHidden(false);
    }

    connect(searchBox, &QLineEdit::textChanged, &dialog, [this, dialogTree, empty](const QString& text) {
        executeSearch(dialogTree, text.trimmed());
        bool any = false;
        for (int i = 0; i < dialogTree->topLevelItemCount(); ++i)
            any |= !dialogTree->topLevelItem(i)->isHidden();
        empty->setVisible(!any);
    });

    auto* buttonBox = new QDialogButtonBox(QDialogButtonBox::Cancel, &dialog);
    auto* applySelection = new QPushButton("Apply selection");
    applySelection->setObjectName("applySelection");
    buttonBox->addButton(applySelection, QDialogButtonBox::AcceptRole);
    connect(buttonBox, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttonBox, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    layout->addWidget(searchBox);
    layout->addWidget(empty);
    layout->addWidget(dialogTree, 1);
    layout->addWidget(buttonBox);

    // Ctrl+F routes here when the inline search boxes are hidden, so the search
    // field must be ready to type into the moment the dialog appears.
    searchBox->setFocus();

    if (dialog.exec() != QDialog::Accepted)
        return;

    const QSignalBlocker selections(sourceTree);
    for (int i = 0; i < sourceTree->topLevelItemCount() && i < dialogTree->topLevelItemCount(); ++i) {
        QTreeWidgetItem* sourceParent = sourceTree->topLevelItem(i);
        QTreeWidgetItem* dialogParent = dialogTree->topLevelItem(i);
        for (int j = 0; j < sourceParent->childCount() && j < dialogParent->childCount(); ++j) {
            sourceParent->child(j)->setCheckState(0, dialogParent->child(j)->checkState(0));
        }
    }

    updateLivePreview();
}

void ACS_Wynn_Builder::applyWorkspaceTheme() {
    ActionButtons::install();
    // Keep native dialogs, menus and scrollbars legible against the dark workspace.
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    if (auto* hints = QGuiApplication::styleHints())
        hints->setColorScheme(Qt::ColorScheme::Dark);
#endif
    setStyleSheet(buildAppStyleSheet());
}

// ====================================================
// PHASE 3 UX: INLINE VALIDATION
// ====================================================
//
// Everything below is advisory only. It MIRRORS the generation-time rules that
// already live in buildConfigScript() and buildCiscoWlanConfig() and never
// blocks typing or the GENERATE buttons — the generator's "! ERROR: ..." output
// remains the authoritative check.
//
// Ranges mirrored from the QIntValidators already attached to these fields:
//   entry_vlan      1..4094  (optional: buildArubaConfig omits the vlan line when empty)
//   ciscoWlanId     1..512   (required by buildCiscoWlanConfig)
//   ciscoMaxClients 1..5000  (required by buildCiscoWlanConfig)
// PSK minimum length 8 mirrors the "WPA2-PSK requires a password of at least 8
// characters." errors. Neither generator enforces a maximum, so none is added.

namespace {

// A field is only eligible to be marked invalid once the user has actually
// typed in it, or once it holds text. This keeps a pristine, untouched form
// from lighting up red on launch.
bool inlineFieldShouldFlag(const QLineEdit* field) {
    if (!field)
        return false;
    return !field->text().trimmed().isEmpty() || field->property("fieldTouched").toBool();
}

const char* kRemovalDateFormat = "MM/dd/yyyy";

} // namespace

void ACS_Wynn_Builder::applyFieldValidity(QLineEdit* field, bool ok, const QString& hint) {
    if (!field)
        return;

    // Remember the field's designed tooltip once so a cleared error restores it
    // instead of blanking a tooltip somebody else set.
    if (!field->property("baseToolTip").isValid())
        field->setProperty("baseToolTip", field->toolTip());

    const bool wasInvalid = field->property("fieldInvalid").toBool();
    const bool isInvalid = !ok;

    field->setProperty("fieldInvalid", isInvalid);
    field->setToolTip(isInvalid ? hint : field->property("baseToolTip").toString());

    // Dynamic properties only affect painting after a style refresh.
    if (wasInvalid != isInvalid) {
        field->style()->unpolish(field);
        field->style()->polish(field);
        field->update();
    }
}

void ACS_Wynn_Builder::validateNumericField(QLineEdit* field, int minimum, int maximum,
    bool required, const QString& label)
{
    if (!field)
        return;

    const QString text = field->text().trimmed();
    if (text.isEmpty()) {
        // Only a required field complains about being empty, and only after the
        // user has been in it.
        if (required && field->property("fieldTouched").toBool())
            applyFieldValidity(field, false, label + " is required.");
        else
            applyFieldValidity(field, true, QString());
        return;
    }

    bool parsed = false;
    const int value = text.toInt(&parsed);
    if (!parsed || value < minimum || value > maximum) {
        applyFieldValidity(field, false,
            QString("%1 must be a number between %2 and %3.")
            .arg(label).arg(minimum).arg(maximum));
        return;
    }

    applyFieldValidity(field, true, QString());
}

void ACS_Wynn_Builder::validatePskField(QLineEdit* field, bool required) {
    if (!field)
        return;

    // Splash-page / open WLANs carry no passphrase, so the field is never wrong.
    if (!required) {
        applyFieldValidity(field, true, QString());
        return;
    }

    if (!inlineFieldShouldFlag(field)) {
        applyFieldValidity(field, true, QString());
        return;
    }

    if (field->text().length() < 8) {
        applyFieldValidity(field, false,
            "WPA2-PSK requires a password of at least 8 characters.");
        return;
    }

    applyFieldValidity(field, true, QString());
}

void ACS_Wynn_Builder::validateRemovalDateField() {
    if (!ciscoRemovalDate)
        return;

    const QString text = ciscoRemovalDate->text().trimmed();
    if (text.isEmpty()) {
        if (ciscoRemovalDate->property("fieldTouched").toBool())
            applyFieldValidity(ciscoRemovalDate, false, "Removal date is required (MM/DD/YYYY).");
        else
            applyFieldValidity(ciscoRemovalDate, true, QString());
        return;
    }

    // While the user is mid-way through typing a date, a partial string is not
    // an error yet. editingFinished re-runs this once focus leaves.
    if (ciscoRemovalDate->hasFocus() && text.length() < 10) {
        applyFieldValidity(ciscoRemovalDate, true, QString());
        return;
    }

    const QDate parsed = QDate::fromString(text, QString::fromLatin1(kRemovalDateFormat));
    if (!parsed.isValid()) {
        applyFieldValidity(ciscoRemovalDate, false,
            "Removal date must be in MM/DD/YYYY format (for example 12/31/2026).");
        return;
    }

    if (parsed < QDate::currentDate()) {
        applyFieldValidity(ciscoRemovalDate, false, "Removal date is in the past.");
        return;
    }

    applyFieldValidity(ciscoRemovalDate, true, QString());
}

void ACS_Wynn_Builder::revalidateInlineFields() {
    const bool arubaSplash = chkArubaSplashPage && chkArubaSplashPage->isChecked();
    const bool arubaPskRequired = !arubaSplash && ui && ui->combo_auth
        && ui->combo_auth->currentText() == "WPA2-PSK";
    if (ui)
        validatePskField(ui->entry_psk, arubaPskRequired);

    if (ui)
        validateNumericField(ui->entry_vlan, 1, 4094, false, "VLAN");

    validatePskField(ciscoPassword, !chkCiscoNoPassword->isChecked());
    validateNumericField(ciscoWlanId, 1, 512, true, "WLAN ID");
    validateNumericField(ciscoMaxClients, 1, 5000, true, "Max Clients");
    validateRemovalDateField();
}

void ACS_Wynn_Builder::clearInlineValidationState() {
    const QList<QLineEdit*> fields = {
        ui ? ui->entry_psk : nullptr,
        ui ? ui->entry_vlan : nullptr,
        ciscoPassword, ciscoWlanId, ciscoMaxClients, ciscoRemovalDate
    };

    for (QLineEdit* field : fields) {
        if (!field)
            continue;
        field->setProperty("fieldTouched", false);
        applyFieldValidity(field, true, QString());
    }
}

void ACS_Wynn_Builder::setupInlineValidation() {
    // textEdited fires only for genuine user input, so programmatic setText()
    // (reset, preset-free defaults, WLAN-ID autofill) never marks a field as
    // "touched".
    auto trackTouched = [](QLineEdit* field) {
        if (!field)
            return;
        QObject::connect(field, &QLineEdit::textEdited, field, [field](const QString&) {
            field->setProperty("fieldTouched", true);
        });
    };

    const QList<QLineEdit*> trackedFields = {
        ui ? ui->entry_psk : nullptr,
        ui ? ui->entry_vlan : nullptr,
        ciscoPassword, ciscoWlanId, ciscoMaxClients, ciscoRemovalDate
    };
    for (QLineEdit* field : trackedFields)
        trackTouched(field);

    if (ui && ui->entry_psk)
        connect(ui->entry_psk, &QLineEdit::textChanged, this, [this]() { revalidateInlineFields(); });
    if (ui && ui->entry_vlan)
        connect(ui->entry_vlan, &QLineEdit::textChanged, this, [this]() { revalidateInlineFields(); });
    if (ui && ui->combo_auth)
        connect(ui->combo_auth, &QComboBox::currentTextChanged, this, [this]() { revalidateInlineFields(); });
    if (chkArubaSplashPage)
        connect(chkArubaSplashPage, &QCheckBox::toggled, this, [this]() { revalidateInlineFields(); });

    if (ciscoPassword)
        connect(ciscoPassword, &QLineEdit::textChanged, this, [this]() { revalidateInlineFields(); });
    connect(chkCiscoNoPassword, &QCheckBox::toggled, this, [this]() { revalidateInlineFields(); });
    if (ciscoWlanId)
        connect(ciscoWlanId, &QLineEdit::textChanged, this, [this]() { revalidateInlineFields(); });
    if (ciscoMaxClients)
        connect(ciscoMaxClients, &QLineEdit::textChanged, this, [this]() { revalidateInlineFields(); });
    if (ciscoRemovalDate) {
        connect(ciscoRemovalDate, &QLineEdit::textChanged, this, [this]() { validateRemovalDateField(); });
        // Re-check once the user leaves the field, so a half-typed date that was
        // given the benefit of the doubt gets judged properly.
        connect(ciscoRemovalDate, &QLineEdit::editingFinished, this, [this]() { validateRemovalDateField(); });
    }

    revalidateInlineFields();
}

// ====================================================
// PHASE 3 UX: REMOVAL DATE PICKER
// ====================================================

void ACS_Wynn_Builder::showRemovalDatePicker() {
    if (!ciscoRemovalDate)
        return;

    // Qt::Popup closes itself on any outside click, which is the behaviour a
    // small calendar drop-down needs.
    QDialog popup(this, Qt::Popup);
    popup.setObjectName("removalDatePopup");
    QVBoxLayout* popupLayout = new QVBoxLayout(&popup);
    popupLayout->setContentsMargins(6, 6, 6, 6);
    popupLayout->setSpacing(0);

    QCalendarWidget* calendar = new QCalendarWidget(&popup);
    calendar->setMinimumSize(282, 220);
    QTextCharFormat heading;
    heading.setBackground(QColor("#323439"));
    heading.setForeground(QColor("#e3e2e0"));
    calendar->setHeaderTextFormat(heading);
    QTextCharFormat weekend;
    weekend.setForeground(QColor("#f3cd86"));
    calendar->setWeekdayTextFormat(Qt::Saturday, weekend);
    calendar->setWeekdayTextFormat(Qt::Sunday, weekend);

    const auto arrow = QIcon(":/chevron.svg").pixmap(16, 16);
    if (auto* previous = calendar->findChild<QToolButton*>("qt_calendar_prevmonth"))
        previous->setIcon(QIcon(arrow.transformed(QTransform().rotate(90))));
    if (auto* next = calendar->findChild<QToolButton*>("qt_calendar_nextmonth"))
        next->setIcon(QIcon(arrow.transformed(QTransform().rotate(-90))));
    calendar->setVerticalHeaderFormat(QCalendarWidget::NoVerticalHeader);
    calendar->setSelectionMode(QCalendarWidget::SingleSelection);

    // Seed with whatever is already typed when it parses; otherwise today.
    const QDate existing = QDate::fromString(ciscoRemovalDate->text().trimmed(),
        QString::fromLatin1(kRemovalDateFormat));
    calendar->setSelectedDate(existing.isValid() ? existing : QDate::currentDate());

    popupLayout->addWidget(calendar);

    connect(calendar, &QCalendarWidget::clicked, &popup, [this, &popup](const QDate& date) {
        if (!date.isValid())
            return;
        // Written in exactly the format the placeholder advertises and the
        // generator consumes verbatim.
        ciscoRemovalDate->setText(date.toString(QString::fromLatin1(kRemovalDateFormat)));
        ciscoRemovalDate->setProperty("fieldTouched", true);
        validateRemovalDateField();
        updateLivePreview();
        popup.accept();
    });

    // Anchor under the calendar button, nudged on-screen if it would overflow.
    QWidget* anchor = ciscoRemovalDateButton ? static_cast<QWidget*>(ciscoRemovalDateButton)
                                             : static_cast<QWidget*>(ciscoRemovalDate);
    popup.adjustSize();
    QPoint origin = anchor->mapToGlobal(QPoint(0, anchor->height() + 2));
    if (QScreen* screen = anchor->screen()) {
        const QRect available = screen->availableGeometry();
        if (origin.x() + popup.width() > available.right())
            origin.setX(available.right() - popup.width());
        if (origin.y() + popup.height() > available.bottom())
            origin.setY(anchor->mapToGlobal(QPoint(0, 0)).y() - popup.height() - 2);
        if (origin.x() < available.left())
            origin.setX(available.left());
    }
    popup.move(origin);
    popup.exec();
}

// ====================================================
// PHASE 3 UX: KEYBOARD SHORTCUTS
// ====================================================

void ACS_Wynn_Builder::focusActiveApGroupSearch() {
#ifdef ACS_ROOM_WORKFLOW
    if (modeTabs->currentIndex()==0 && ui->siteTabs->currentIndex()==WynnTowers) {
        if (auto *panel=findChild<QWidget*>("roomPanel"))
            static_cast<RoomPanel*>(panel)->focusSearch();
        return;
    }
#endif
    const bool isCiscoMode = modeTabs && modeTabs->currentIndex() == 1;
    QLineEdit* searchBox = nullptr;
    if (isCiscoMode)
        searchBox = search_cisco_wynn;
    else if (ui && ui->siteTabs && ui->siteTabs->currentIndex() != WynnTowers)
        searchBox = ui->siteTabs->currentIndex() == WynnEncore ? search_wynn : search_stations;

    if (searchBox && searchBox->isVisible()) {
        searchBox->setFocus(Qt::ShortcutFocusReason);
        searchBox->selectAll();
        return;
    }

    // The inline search boxes are hidden in the current layout — AP groups are
    // chosen through the selector dialog, whose own search box takes focus on
    // open. So Ctrl+F opens that dialog instead of doing nothing.
    if (btnSelectApGroups && btnSelectApGroups->isVisible() && btnSelectApGroups->isEnabled())
        btnSelectApGroups->click();
}

void ACS_Wynn_Builder::setupKeyboardShortcuts() {
    auto clickIfUsable = [](QPushButton* button) {
        if (button && button->isVisible() && button->isEnabled()) {
            button->click();
            return true;
        }
        return false;
    };

    // Ctrl+G — generate with whichever generator the active mode owns.
    QShortcut* generateShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_G), this);
    connect(generateShortcut, &QShortcut::activated, this, [this, clickIfUsable]() {
        const bool isCiscoMode = modeTabs && modeTabs->currentIndex() == 1;
        if (isCiscoMode)
            clickIfUsable(ui ? ui->btn_generate_cisco : nullptr);
        else
            clickIfUsable(ui ? ui->btn_generate : nullptr);
    });

    // Ctrl+D — deploy. Unlike GENERATE and COPY this one pushes config to a live
    // controller, and Ctrl+D is muscle memory for "duplicate"/"bookmark" in most
    // other apps. The DEPLOY button itself is unchanged; only the accidental
    // keystroke path is confirmed.
    QShortcut* deployShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_D), this);
    connect(deployShortcut, &QShortcut::activated, this, [this, clickIfUsable]() {
        QPushButton* deployButton = ui ? ui->btn_deploy : nullptr;
        if (!deployButton || !deployButton->isVisible() || !deployButton->isEnabled())
            return;

        const bool isCiscoMode = modeTabs && modeTabs->currentIndex() == 1;
        const QString target = isCiscoMode ? ui->entry_ip->text().trimmed()
                                           : currentArubaControllerIp();
        const QMessageBox::StandardButton answer = QMessageBox::question(
            this, "Deploy to controller?",
            QString("Ctrl+D will push the generated script to %1 now.\n\nContinue?")
                .arg(target.isEmpty() ? QString("the selected controller") : target),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (answer != QMessageBox::Yes)
            return;

        clickIfUsable(deployButton);
    });

    // Ctrl+Shift+C — copy the output panel.
    QShortcut* copyShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_C), this);
    connect(copyShortcut, &QShortcut::activated, this, [this, clickIfUsable]() {
        clickIfUsable(ui ? ui->btn_copy : nullptr);
    });

    // Ctrl+F — jump to the AP-group search for the active tab.
    QShortcut* findShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_F), this);
    connect(findShortcut, &QShortcut::activated, this, [this]() { focusActiveApGroupSearch(); });

    // Surface the bindings where the user will look for them.
    if (ui) {
        if (ui->btn_generate)
            ui->btn_generate->setToolTip("Build the Aruba CLI script from the form above.  (Ctrl+G)");
        if (ui->btn_generate_cisco)
            ui->btn_generate_cisco->setToolTip("Build the Cisco WLAN script from the form above.  (Ctrl+G)");
        if (ui->btn_deploy)
            ui->btn_deploy->setToolTip("Push the generated script to the controller.  (Ctrl+D)");
        if (ui->btn_copy)
            ui->btn_copy->setToolTip("Copy the output panel to the clipboard.  (Ctrl+Shift+C)");
    }
    if (btnSelectApGroups)
        btnSelectApGroups->setToolTip("Choose the AP groups this SSID lands on.  (Ctrl+F)");
}

// ====================================================
// SESSION PERSISTENCE (non-sensitive values only)
// ====================================================

// FIX (Correctness): every launch now starts from a clean form.
//
// Restoring the AP-group selections meant last session's groups were silently
// re-checked behind a freshly typed SSID, so GENERATE quietly produced a script
// for groups the user had not picked - which is why hitting RESET first and
// re-entering everything "fixed" a deploy. The site and mode tabs were restored
// for the same reason and decide which controller is written to, so they are no
// longer carried over either: the app always opens on Aruba / Wynn & Encore and
// the target has to be chosen deliberately.
//
// Only things that cannot change what gets deployed, or where, are kept: window
// geometry and the controller usernames.
void ACS_Wynn_Builder::saveSessionSettings() const {
#ifdef ACS_QA_BUILD
    QSettings settings("ACS",qaSettingsName);
#else
    QSettings settings("ACS", "ACS Tool");
#endif

    settings.setValue("ui/window_geometry", saveGeometry());

    // Usernames only. Passwords are never persisted.
    if (ui && ui->entry_user)
        settings.setValue("controllers/aruba_user", ui->entry_user->text().trimmed());
    if (ciscoControllerUserField)
        settings.setValue("controllers/cisco_user", ciscoControllerUserField->text().trimmed());

}

void ACS_Wynn_Builder::restoreSessionSettings() {
#ifdef ACS_QA_BUILD
    QSettings settings("ACS",qaSettingsName);
#else
    QSettings settings("ACS", "ACS Tool");
#endif

    // Usernames. The Aruba and Cisco username fields mirror each other, so a
    // single restore is enough; fall back to whichever key holds a value.
    QString savedUser = settings.value("controllers/aruba_user").toString().trimmed();
    if (savedUser.isEmpty())
        savedUser = settings.value("controllers/cisco_user").toString().trimmed();
    if (!savedUser.isEmpty()) {
        if (ui && ui->entry_user && ui->entry_user->text().trimmed().isEmpty())
            ui->entry_user->setText(savedUser);
        if (ciscoControllerUserField && ciscoControllerUserField->text().trimmed().isEmpty())
            ciscoControllerUserField->setText(savedUser);
    }

    // Tabs and AP-group selections are deliberately NOT restored - see
    // saveSessionSettings(). The constructor's on_btn_reset_clicked() leaves the
    // form clean and nothing here is allowed to undo that, so every launch starts
    // on Aruba / Wynn & Encore with no groups checked and the target chosen by
    // hand.
    //
    // The keys earlier versions wrote are dropped here rather than on save, so an
    // upgraded install is cleaned up on first launch instead of waiting for a
    // shutdown that may never happen cleanly.
    for (const QString& retiredKey : { QStringLiteral("ui/mode_tab"),
                                       QStringLiteral("ui/site_tab"),
                                       QStringLiteral("ap_groups/checked_wynn"),
                                       QStringLiteral("ap_groups/checked_stations"),
                                       QStringLiteral("ap_groups/checked_cisco") }) {
        settings.remove(retiredKey);
    }

    // Window position/size. restoreGeometry() already refuses geometry that no
    // longer fits any connected screen.
    const QByteArray geometry = settings.value("ui/window_geometry").toByteArray();
    if (!geometry.isEmpty())
        restoreGeometry(geometry);

    // One refresh for everything restored above.
    updateLivePreview();
}

void ACS_Wynn_Builder::resizeEvent(QResizeEvent* event) {
    QMainWindow::resizeEvent(event);
    // Preserve the type scale and fixed action rows on short laptop displays.
    const bool compact = height() < 620;
    if (!workspaceForm || compactForm == compact) return;
    compactForm = compact;
    workspaceForm->layout()->setContentsMargins(14, compact ? 5 : 11, 14, compact ? 0 : 4);
    workspaceForm->layout()->setSpacing(compact ? 4 : 8);
    ui->gridLayoutSSH->setVerticalSpacing(compact ? 3 : 5);
    ui->gridLayout1->setVerticalSpacing(compact ? 3 : 5);
    ui->gridLayout1->setContentsMargins(0, compact ? 0 : 4, 0, 0);
    apGroupSelectorFrame->layout()->setContentsMargins(0, compact ? 4 : 9, 0, 0);
    workspaceForm->setStyleSheet(compact ? "QLineEdit, QComboBox { padding: 3px 8px; }" : "");
}

void ACS_Wynn_Builder::closeEvent(QCloseEvent* event) {
#ifdef ACS_ROOM_WORKFLOW
    auto *roomPanel=static_cast<RoomPanel*>(findChild<QWidget*>("roomPanel"));
    if (roomPanel && roomPanel->working()) {
        statusBar()->showMessage("Wait for the room operation to finish before closing.",5000);
        event->ignore();
        return;
    }
#endif
    saveSessionSettings();
    QMainWindow::closeEvent(event);
}

// ====================================================
// JSON LOADER
// ====================================================

// Existing installations can have a local ap_groups.json predating Towers.
// Use the bundled Towers entry only if the local file omits it entirely.
static QJsonObject bundledTowersConfig() {
    QFile defaults(":/defaults/ap_groups.json");
    if (!defaults.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(defaults.readAll()).object()["wynn_towers"].toObject();
}

static void loadWynnTowers(const QJsonObject& obj, ApGroupData& data) {
    data.towers = {};
    data.towersCategories.clear();

    const QString ip = obj["controller_ip"].toString().trimmed();
    const QString path = obj["config_path"].toString().trimmed();
    const auto sameTarget = [&](const ArubaTarget& other) {
        return ip.compare(other.ip, Qt::CaseInsensitive) == 0
            && path.compare(other.path, Qt::CaseInsensitive) == 0;
    };
    if (!QRegularExpression(R"(^[A-Za-z0-9.:-]+$)").match(ip).hasMatch()
        || path!=towersConfigNode || ip!=bundledTowersConfig()["controller_ip"].toString()
        || sameTarget(data.wynn) || sameTarget(data.stations))
        return;

    const QRegularExpression invalidName(R"(["\r\n])");
    QList<QPair<QString, QStringList>> categories;
    QSet<QString> seen;
    for (const auto& entry : obj["categories"].toArray()) {
        const auto category = entry.toObject();
        const QString title = category["name"].toString().trimmed();
        QStringList groups;
        for (const auto& value : category["groups"].toArray()) {
            const QString name = value.toString().trimmed();
            if (name.isEmpty() || name.contains(invalidName) || seen.contains(name))
                return;
            seen.insert(name);
            groups << name;
        }
        if (title.isEmpty() || groups.isEmpty())
            return;
        categories.append({title, groups});
    }
    if (categories.isEmpty())
        return;
    data.towersCategories = categories;
    data.towers = { ip, path, "50Mbps-Per-User", "tunnel" };
}

void ACS_Wynn_Builder::loadApGroupsFromJson() {
    QString configPath = apGroupsConfigPath();
    QFile file(configPath);
    updateConfig.allowedHosts.clear();
    testingUpdateConfig.allowedHosts.clear();

    if (file.exists() && file.open(QIODevice::ReadOnly)) {
        QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
        QJsonObject   obj = doc.object();

        auto extractList = [&](const QString& key) {
            QStringList list;
            for (const QJsonValue& val : obj[key].toArray())
                list << val.toString();
            return list;
            };

        apData.wynnLegacy = extractList("wynn_legacy");
        apData.encoreMain = extractList("encore_main");
        apData.wynnExpansion = extractList("wynn_expansion");
        apData.wynnMisc = extractList("wynn_misc");
        apData.redRock = extractList("red_rock");
        apData.gvr = extractList("gvr");
        apData.durango = extractList("durango");
        apData.stationsMisc = extractList("stations_misc");
        apData.ciscoInterfaces = extractList("cisco_interfaces");
        if (apData.ciscoInterfaces.isEmpty())
            apData.ciscoInterfaces = extractList("cisco_vlans");
        for (const QString& fallbackInterface : defaultCiscoInterfaceList()) {
            if (!apData.ciscoInterfaces.contains(fallbackInterface))
                apData.ciscoInterfaces << fallbackInterface;
        }
        apData.ciscoInterfaces.sort();

        // FIX (Architecture): Load IPs and paths from JSON if present;
        // fall back to the struct's default values if keys are absent.
        if (obj.contains("wynn_controller_ip"))
            apData.wynn.ip = obj["wynn_controller_ip"].toString();
        if (obj.contains("stations_controller_ip"))
            apData.stations.ip = obj["stations_controller_ip"].toString();
        if (obj.contains("cisco_controller_ip"))
            apData.ciscoControllerIp = obj["cisco_controller_ip"].toString();
        if (obj.contains("wynn_config_path"))
            apData.wynn.path = obj["wynn_config_path"].toString();
        if (obj.contains("stations_config_path"))
            apData.stations.path = obj["stations_config_path"].toString();
        loadWynnTowers(obj.contains("wynn_towers") ? obj["wynn_towers"].toObject()
                                                  : bundledTowersConfig(), apData);
        if (obj.contains("updater_enabled"))
            updateConfig.enabled = obj["updater_enabled"].toBool(true);
        if (obj.contains("updater_metadata_url"))
            updateConfig.metadataUrl = QUrl(obj["updater_metadata_url"].toString().trimmed());
        if (obj.contains("updater_package_url"))
            updateConfig.packageUrl = QUrl(obj["updater_package_url"].toString().trimmed());
        if (obj.contains("updater_expected_sha256"))
            updateConfig.expectedSha256 = obj["updater_expected_sha256"].toString().trimmed().toLower();
        if (obj.contains("updater_allowed_hosts")) {
            for (const QJsonValue& val : obj["updater_allowed_hosts"].toArray()) {
                const QString host = val.toString().trimmed().toLower();
                if (!host.isEmpty())
                    updateConfig.allowedHosts << host;
            }
            updateConfig.allowedHosts.removeDuplicates();
        }
        if (obj.contains("testing_updater_enabled"))
            testingUpdateConfig.enabled = obj["testing_updater_enabled"].toBool(false);
        if (obj.contains("testing_updater_metadata_url"))
            testingUpdateConfig.metadataUrl = QUrl(obj["testing_updater_metadata_url"].toString().trimmed());
        if (obj.contains("testing_updater_package_url"))
            testingUpdateConfig.packageUrl = QUrl(obj["testing_updater_package_url"].toString().trimmed());
        if (obj.contains("testing_updater_expected_sha256"))
            testingUpdateConfig.expectedSha256 = obj["testing_updater_expected_sha256"].toString().trimmed().toLower();
        if (obj.contains("testing_updater_prefer_prerelease"))
            testingUpdateConfig.preferPrerelease = obj["testing_updater_prefer_prerelease"].toBool(true);
        if (obj.contains("testing_updater_allowed_hosts")) {
            for (const QJsonValue& val : obj["testing_updater_allowed_hosts"].toArray()) {
                const QString host = val.toString().trimmed().toLower();
                if (!host.isEmpty())
                    testingUpdateConfig.allowedHosts << host;
            }
            testingUpdateConfig.allowedHosts.removeDuplicates();
        }

        file.close();
    }
    else {
        // Fallback defaults (same as before, but stored in apData).
        apData.wynnLegacy = { "Alsace", "Chambertin", "Lafite_1|2|3", "Lafite_4|7|9", "Lafite_5|Stage", "Lafite_6|8", "Lafite_GreenRoom", "Lafite_Latour|Hallways", "Lafleur", "Latache", "Latour_1|4", "Latour_2|Stage", "Latour_3", "Latour_5|6|7", "Latour_GreenRoom", "Margaux", "Montrachet", "Mouton", "Palmer", "Petrus", "Registration_1", "Registration_2", "Registration_3", "Registration_4", "St_Julian", "St_Pierre", "Sunset_Terrace", "Wing-Lei" };
        apData.encoreMain = { "Bach", "Beethoven", "Brahms", "Chopin", "Debussy", "Encore_B_1|2|3", "Encore_B_4|5|6", "Encore_B_7|5|8", "Encore_Ballroom_Hallway", "Handel", "Mozart", "Puccini", "Ravel", "Registration_5", "Registration_6", "Schubert", "Strauss", "Vivaldi" };
        apData.wynnExpansion = { "Avignon", "Avize", "Bandol", "Bollinger", "Castillon", "Convention_Lounge", "Cristal_1|3", "Cristal_2|4", "Cristal_5|7", "Cristal_6|8", "Cristal_GreenRoom", "Cristal_Hallway", "Cristal_Terrace", "Epernay", "Fleurie", "Hermitage", "Krug", "Meursault", "Moet", "Mumm", "Musigny", "New_Wynn_BOH", "Pavillion/Garden", "Pomerol", "Registration_Desk_A", "Registration_Desk_B", "Reims", "Roederer", "Rotunda_Down", "Rotunda_Up", "Ruinart" };
        apData.wynnMisc = { "ACS-Office-TestAPs", "B10AP", "C4", "Catering_Office", "Delilah", "EncoreBusinessCenter", "Graton-Convention", "NoAuthApGroup", "WYNN|ENCORE-THEATRE", "WYNN|ENCORE-THEATRE|LOBBY", "WynnBusinessCenter", "XS_Nightclub", "default" };
        apData.redRock = { "ACS-RR-Office", "RR-Charleston_Ballroom", "RR-Pavilion_Ballroom", "RR-RedRock_Ballroom", "RR-Registration Area", "RR-Strip_Canyon_View", "RR-Summerlin_Ballroom", "RR-Tbones_Crimson", "RR_Veranda_Rooms" };
        apData.gvr = { "ACS_GVR_Office", "GVR-8200Suite", "GVR-Boardroom", "GVR-Cielos", "GVR-Conv-Libraryrooms", "GVR-Convention", "GVR-DelRoomsandLuna", "GVR-ElViento", "GVR-EstanciaBallroom", "GVR-GrandBallroom", "GVR-GVR PRECON", "GVR-LaCascada", "GVR-LaSirena", "GVR-Tech-Office" };
        apData.durango = { "DUR-Agave-BR-A", "DUR-Agave-BR-B", "DUR-Agave-BR-C", "DUR-Agave-BR-D", "DUR-Agave-BR-E", "DUR-Agave-BR-F", "DUR-Boardroom", "DUR-Cactus", "DUR-Lantana-A", "DUR-Lantana-B", "DUR-Pre-Function", "DUR-Sauguaro", "DURANGO|ACS" };
        apData.stationsMisc = { ".Boulder-Convention", ".FiestaHenderson-Convention", ".Palace-Convention", ".SantaFe-Convention", ".Sunset-Convention", ".Texas-Convention", "default" };
        apData.ciscoInterfaces = defaultCiscoInterfaceList();
        updateConfig.enabled = true;
        updateConfig.metadataUrl = QUrl("https://api.github.com/repos/congiirepair/ACS_Wynn_Builder/releases/latest");
        updateConfig.packageUrl = QUrl("https://github.com/congiirepair/ACS_Wynn_Builder/releases/latest/download/ACS_Wynn_Builder_Update.zip");
        updateConfig.expectedSha256 = "f6bc900c1c0fe7f65d41da0e1c4ef52d3142b95cc652fd0c36574647915584de";
        updateConfig.allowedHosts = {
            "api.github.com",
            "gist.githubusercontent.com",
            "github.com",
            "githubusercontent.com",
            "objects.githubusercontent.com",
            "release-assets.githubusercontent.com"
        };
        testingUpdateConfig.enabled = true;
        testingUpdateConfig.metadataUrl = QUrl("https://api.github.com/repos/congiirepair/ACS_Wynn_Builder/releases");
        testingUpdateConfig.packageUrl = QUrl("https://github.com/congiirepair/ACS_Wynn_Builder/releases/download/testing/ACS_Wynn_Builder_Update.zip");
        testingUpdateConfig.expectedSha256.clear();
        testingUpdateConfig.allowedHosts = updateConfig.allowedHosts;
        testingUpdateConfig.preferPrerelease = true;

        // Write defaults out to JSON so future launches load from file,
        // including the new IP/path fields.
        QJsonObject obj;
        auto toArray = [](const QStringList& list) {
            QJsonArray arr;
            for (const auto& s : list) arr.append(s);
            return arr;
            };
        obj["wynn_legacy"] = toArray(apData.wynnLegacy);
        obj["encore_main"] = toArray(apData.encoreMain);
        obj["wynn_expansion"] = toArray(apData.wynnExpansion);
        obj["wynn_misc"] = toArray(apData.wynnMisc);
        obj["wynn_towers"] = bundledTowersConfig();
        loadWynnTowers(obj["wynn_towers"].toObject(), apData);
        obj["red_rock"] = toArray(apData.redRock);
        obj["gvr"] = toArray(apData.gvr);
        obj["durango"] = toArray(apData.durango);
        obj["stations_misc"] = toArray(apData.stationsMisc);
        obj["cisco_interfaces"] = toArray(apData.ciscoInterfaces);
        obj["cisco_vlans"] = toArray(apData.ciscoInterfaces);
        obj["wynn_controller_ip"] = apData.wynn.ip;
        obj["stations_controller_ip"] = apData.stations.ip;
        obj["cisco_controller_ip"] = apData.ciscoControllerIp;
        obj["wynn_config_path"] = apData.wynn.path;
        obj["stations_config_path"] = apData.stations.path;
        obj["updater_enabled"] = updateConfig.enabled;
        obj["updater_metadata_url"] = updateConfig.metadataUrl.toString();
        obj["updater_package_url"] = updateConfig.packageUrl.toString();
        obj["updater_expected_sha256"] = updateConfig.expectedSha256;
        obj["testing_updater_enabled"] = testingUpdateConfig.enabled;
        obj["testing_updater_metadata_url"] = testingUpdateConfig.metadataUrl.toString();
        obj["testing_updater_package_url"] = testingUpdateConfig.packageUrl.toString();
        obj["testing_updater_expected_sha256"] = testingUpdateConfig.expectedSha256;
        obj["testing_updater_prefer_prerelease"] = testingUpdateConfig.preferPrerelease;

        QJsonArray updateHosts;
        for (const QString& host : updateConfig.allowedHosts)
            updateHosts.append(host);
        obj["updater_allowed_hosts"] = updateHosts;
        QJsonArray testingUpdateHosts;
        for (const QString& host : testingUpdateConfig.allowedHosts)
            testingUpdateHosts.append(host);
        obj["testing_updater_allowed_hosts"] = testingUpdateHosts;

        QFileInfo configInfo(configPath);
        QDir().mkpath(configInfo.absolutePath());
        if (file.open(QIODevice::WriteOnly)) {
            file.write(QJsonDocument(obj).toJson());
            file.close();
        }
    }
}

QString ACS_Wynn_Builder::apGroupsConfigPath() const {
    const QString appDirPath = QDir(QCoreApplication::applicationDirPath()).filePath("ap_groups.json");
    if (QFileInfo::exists(appDirPath))
        return appDirPath;

    const QString appConfigDir = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
    if (!appConfigDir.isEmpty()) {
        const QString userConfigPath = QDir(appConfigDir).filePath("ap_groups.json");
        if (QFileInfo::exists(userConfigPath))
            return userConfigPath;
        return userConfigPath;
    }

    return appDirPath;
}

bool ACS_Wynn_Builder::isTrustedUpdateUrl(const UpdateSecurityConfig& config, const QUrl& url, const QStringList& extraAllowedHosts) const {
    if (!config.enabled || !url.isValid())
        return false;

    if (url.scheme().compare("https", Qt::CaseInsensitive) != 0)
        return false;

    const QString host = url.host().trimmed().toLower();
    if (host.isEmpty())
        return false;

    QStringList allowedHosts = config.allowedHosts;
    allowedHosts << extraAllowedHosts;
    if (config.metadataUrl.isValid())
        allowedHosts << config.metadataUrl.host().trimmed().toLower();
    if (config.packageUrl.isValid())
        allowedHosts << config.packageUrl.host().trimmed().toLower();

    allowedHosts.removeAll(QString());
    allowedHosts.removeDuplicates();

    for (const QString& allowedHost : allowedHosts) {
        if (allowedHost.isEmpty())
            continue;

        if (host == allowedHost || host.endsWith("." + allowedHost))
            return true;
    }

    return false;
}

bool ACS_Wynn_Builder::resolveUpdateMetadata(const UpdateSecurityConfig& config,
    const QByteArray& metadataBytes,
    QString* latestVersion,
    QUrl* packageUrl,
    QString* expectedSha256,
    QStringList* allowedHosts) const {
    if (!latestVersion || !packageUrl || !expectedSha256 || !allowedHosts)
        return false;

    *latestVersion = QString::fromUtf8(metadataBytes).trimmed();
    *packageUrl = config.packageUrl;
    *expectedSha256 = config.expectedSha256.trimmed().toLower();
    expectedSha256->remove(QRegularExpression("\\s+"));
    *allowedHosts = config.allowedHosts;

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(metadataBytes, &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        *latestVersion = normalizeVersionLabel(*latestVersion);
        return !latestVersion->isEmpty();
    }

    QJsonObject obj;
    if (!selectGithubReleaseObject(document, config.preferPrerelease, &obj))
        return false;

    return resolveUpdateMetadataFromObject(config, obj, latestVersion, packageUrl, expectedSha256, allowedHosts);
}

bool ACS_Wynn_Builder::resolveUpdateMetadataFromObject(const UpdateSecurityConfig& config,
    const QJsonObject& obj,
    QString* latestVersion,
    QUrl* packageUrl,
    QString* expectedSha256,
    QStringList* allowedHosts) const {
    if (!latestVersion || !packageUrl || !expectedSha256 || !allowedHosts)
        return false;

    auto pullString = [&](const char* key) {
        return obj.value(QLatin1String(key)).toString().trimmed();
        };

    QString version = pullString("version");
    if (version.isEmpty())
        version = pullString("latest_version");
    if (version.isEmpty())
        version = pullString("tag_name");
    version = normalizeVersionLabel(version);
    if (!version.isEmpty())
        *latestVersion = version;

    QString checksum = pullString("sha256");
    if (checksum.isEmpty())
        checksum = pullString("package_sha256");
    if (checksum.isEmpty())
        checksum = pullString("updater_expected_sha256");
    checksum.remove(QRegularExpression("\\s+"));

    QString packageUrlString = pullString("package_url");
    if (packageUrlString.isEmpty())
        packageUrlString = pullString("download_url");
    if (packageUrlString.isEmpty())
        packageUrlString = pullString("browser_download_url");

    if (packageUrlString.isEmpty()) {
        QString configuredAssetName;
        if (config.packageUrl.isValid())
            configuredAssetName = QFileInfo(config.packageUrl.path()).fileName().trimmed();

        const QJsonArray assets = obj.value("assets").toArray();
        for (const QJsonValue& assetValue : assets) {
            const QJsonObject asset = assetValue.toObject();
            const QString assetName = asset.value("name").toString().trimmed();
            const QString assetUrl = asset.value("browser_download_url").toString().trimmed();
            QString assetDigest = asset.value("digest").toString().trimmed();
            if (assetUrl.isEmpty())
                continue;

            if (assetDigest.startsWith("sha256:", Qt::CaseInsensitive))
                assetDigest = assetDigest.mid(QString("sha256:").size());
            assetDigest.remove(QRegularExpression("\\s+"));

            const bool exactAssetMatch = !configuredAssetName.isEmpty()
                && QString::compare(assetName, configuredAssetName, Qt::CaseInsensitive) == 0;
            const bool usableFallbackAsset = assetName.endsWith(".zip", Qt::CaseInsensitive)
                || assetName.endsWith(".exe", Qt::CaseInsensitive)
                || assets.size() == 1;

            if (!exactAssetMatch && !usableFallbackAsset)
                continue;

            packageUrlString = assetUrl;
            if (checksum.isEmpty() && assetDigest.size() == 64)
                checksum = assetDigest.toLower();
            if (exactAssetMatch)
                break;
        }
    }

    if (!packageUrlString.isEmpty())
        *packageUrl = QUrl(packageUrlString);

    if (checksum.isEmpty()) {
        QString digest = pullString("digest");
        if (digest.startsWith("sha256:", Qt::CaseInsensitive))
            digest = digest.mid(QString("sha256:").size());
        digest.remove(QRegularExpression("\\s+"));
        if (digest.size() == 64)
            checksum = digest.toLower();
    }

    if (!checksum.isEmpty())
        *expectedSha256 = checksum.toLower();

    const QJsonArray hosts = obj.value("allowed_hosts").toArray();
    for (const QJsonValue& hostValue : hosts) {
        const QString host = hostValue.toString().trimmed().toLower();
        if (!host.isEmpty())
            allowedHosts->append(host);
    }
    if (obj.contains("assets")) {
        allowedHosts->append("api.github.com");
        allowedHosts->append("github.com");
        allowedHosts->append("githubusercontent.com");
        allowedHosts->append("objects.githubusercontent.com");
        allowedHosts->append("release-assets.githubusercontent.com");
    }
    allowedHosts->removeDuplicates();

    return !latestVersion->isEmpty();
}

QUrl ACS_Wynn_Builder::githubReleasesMetadataUrl() const {
    if (testingUpdateConfig.enabled
        && testingUpdateConfig.metadataUrl.isValid()
        && isTrustedUpdateUrl(testingUpdateConfig, testingUpdateConfig.metadataUrl)) {
        return testingUpdateConfig.metadataUrl;
    }

    auto deriveFromPackageUrl = [&](const UpdateSecurityConfig& config) -> QUrl {
        static const QRegularExpression githubDownloadPattern("^/([^/]+)/([^/]+)/releases/download/([^/]+)/([^/]+)$");
        const QRegularExpressionMatch match = githubDownloadPattern.match(config.packageUrl.path());
        if (!match.hasMatch())
            return QUrl();

        const QString owner = match.captured(1).trimmed();
        const QString repo = match.captured(2).trimmed();
        if (owner.isEmpty() || repo.isEmpty())
            return QUrl();

        return QUrl(QString("https://api.github.com/repos/%1/%2/releases").arg(owner, repo));
        };

    const QUrl stableUrl = deriveFromPackageUrl(updateConfig);
    if (stableUrl.isValid() && isTrustedUpdateUrl(updateConfig, stableUrl))
        return stableUrl;

    const QUrl testingUrl = deriveFromPackageUrl(testingUpdateConfig);
    if (testingUrl.isValid() && isTrustedUpdateUrl(testingUpdateConfig, testingUrl))
        return testingUrl;

    return QUrl();
}

QList<UpdateReleaseOption> ACS_Wynn_Builder::buildReleaseOptions(const QByteArray& metadataBytes) const {
    QList<UpdateReleaseOption> releases;

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(metadataBytes, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isArray())
        return releases;

    const QJsonArray releaseArray = document.array();
    QString latestStableVersion;

    for (const QJsonValue& releaseValue : releaseArray) {
        if (!releaseValue.isObject())
            continue;

        const QJsonObject releaseObject = releaseValue.toObject();
        if (releaseObject.value("draft").toBool(false))
            continue;

        const bool isTesting = releaseObject.value("prerelease").toBool(false);
        const UpdateSecurityConfig& config = isTesting ? testingUpdateConfig : updateConfig;
        QString version;
        QUrl packageUrl;
        QString expectedSha256;
        QStringList allowedHosts;
        if (!resolveUpdateMetadataFromObject(config, releaseObject, &version, &packageUrl, &expectedSha256, &allowedHosts))
            continue;
        if (version.isEmpty() || !isTrustedUpdateUrl(config, packageUrl, allowedHosts) || expectedSha256.size() != 64)
            continue;

        if (!isTesting && (latestStableVersion.isEmpty() || compareVersionStrings(version, latestStableVersion) > 0))
            latestStableVersion = version;

        UpdateReleaseOption option;
        option.version = version;
        option.packageUrl = packageUrl;
        option.expectedSha256 = expectedSha256;
        option.allowedHosts = allowedHosts;
        option.isTesting = isTesting;
        option.channelLabel = isTesting ? "testing" : "stable";

        const QString publishedAt = releaseObject.value("published_at").toString().trimmed();
        const QDateTime publishedDate = QDateTime::fromString(publishedAt, Qt::ISODate);
        option.publishedLabel = publishedDate.isValid()
            ? publishedDate.toLocalTime().date().toString("MMM d, yyyy")
            : QString();

        releases.append(option);
    }

    for (UpdateReleaseOption& option : releases) {
        if (!option.isTesting && option.version == latestStableVersion) {
            option.isLatestStable = true;
            option.channelLabel = "latest stable";
        }
    }

    std::sort(releases.begin(), releases.end(), [&](const UpdateReleaseOption& left, const UpdateReleaseOption& right) {
        if (left.isLatestStable != right.isLatestStable)
            return left.isLatestStable;
        if (left.isTesting != right.isTesting)
            return !left.isTesting;

        const int versionCompare = compareVersionStrings(left.version, right.version);
        if (versionCompare != 0)
            return versionCompare > 0;

        return QString::compare(left.publishedLabel, right.publishedLabel, Qt::CaseInsensitive) > 0;
        });

    if (releases.size() > 10) {
        // The sorted list is partitioned: non-testing entries first (latest stable at
        // the top), then testing entries. A plain truncation to 10 would hide every
        // prerelease as soon as 10 or more stable releases exist, so reserve up to two
        // of the ten slots for the newest testing builds.
        int stableCount = 0;
        while (stableCount < releases.size() && !releases.at(stableCount).isTesting)
            ++stableCount;

        const int testingCount = releases.size() - stableCount;
        const int reservedTestingSlots = qMin(2, testingCount);
        const int stableTake = qMin(stableCount, 10 - reservedTestingSlots);
        const int testingTake = qMin(testingCount, 10 - stableTake);

        QList<UpdateReleaseOption> trimmed;
        trimmed.reserve(stableTake + testingTake);
        for (int i = 0; i < stableTake; ++i)
            trimmed.append(releases.at(i));
        for (int i = 0; i < testingTake; ++i)
            trimmed.append(releases.at(stableCount + i));

        releases = trimmed;
    }

    return releases;
}

bool ACS_Wynn_Builder::promptForReleaseSelection(const QList<UpdateReleaseOption>& releases, const QString& installedVersion, bool preferTestingChannel) {
    if (releases.isEmpty())
        return false;

    QDialog dialog(this);
    dialog.setWindowTitle("Available Updates");
    dialog.setModal(true);
    dialog.resize(720, 430);

    QVBoxLayout* layout = new QVBoxLayout(&dialog);
    QLabel* summaryLabel = new QLabel(
        QString("Installed version: %1\nChoose a build to install. Showing the 10 most recent GitHub releases, with latest stable and testing clearly labeled.")
            .arg(installedVersion),
        &dialog);
    summaryLabel->setWordWrap(true);
    layout->addWidget(summaryLabel);

    QTreeWidget* releaseTree = new QTreeWidget(&dialog);
    releaseTree->setColumnCount(3);
    releaseTree->setHeaderLabels(QStringList() << "Version" << "Channel" << "Published");
    releaseTree->setRootIsDecorated(false);
    releaseTree->setAlternatingRowColors(true);
    releaseTree->setUniformRowHeights(true);

    int preferredRow = -1;
    for (int i = 0; i < releases.size(); ++i) {
        const UpdateReleaseOption& option = releases[i];
        QTreeWidgetItem* item = new QTreeWidgetItem(releaseTree);
        item->setText(0, option.version);
        item->setText(1, option.channelLabel);
        item->setText(2, option.publishedLabel);
        item->setData(0, Qt::UserRole, i);
        if (option.version == installedVersion)
            item->setText(1, option.channelLabel + " (installed)");
        if (preferredRow < 0) {
            const bool preferredMatch = preferTestingChannel ? option.isTesting : option.isLatestStable;
            if (preferredMatch)
                preferredRow = i;
        }
    }

    releaseTree->resizeColumnToContents(0);
    releaseTree->resizeColumnToContents(1);
    if (preferredRow < 0)
        preferredRow = 0;
    if (QTreeWidgetItem* initialItem = releaseTree->topLevelItem(preferredRow))
        releaseTree->setCurrentItem(initialItem);
    layout->addWidget(releaseTree);

    QDialogButtonBox* buttonBox = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    buttonBox->button(QDialogButtonBox::Ok)->setText("Install Selected");
    connect(buttonBox, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttonBox, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(releaseTree, &QTreeWidget::itemDoubleClicked, &dialog, [&dialog](QTreeWidgetItem*, int) { dialog.accept(); });
    layout->addWidget(buttonBox);

    if (dialog.exec() != QDialog::Accepted || !releaseTree->currentItem())
        return false;

    const int selectedIndex = releaseTree->currentItem()->data(0, Qt::UserRole).toInt();
    if (selectedIndex < 0 || selectedIndex >= releases.size())
        return false;

    const UpdateReleaseOption& selected = releases[selectedIndex];
    resolvedUpdateVersion = selected.version;
    resolvedUpdatePackageUrl = selected.packageUrl;
    resolvedUpdateSha256 = selected.expectedSha256;
    resolvedUpdateAllowedHosts = selected.allowedHosts;
    resolvedUpdateChannelLabel = selected.channelLabel;
    resolvedUpdateIsTesting = selected.isTesting;

    startUpdateDownload(resolvedUpdatePackageUrl);
    return true;
}

int ACS_Wynn_Builder::compareVersionStrings(const QString& left, const QString& right) const {
    const QString normalizedLeft = normalizeVersionLabel(left);
    const QString normalizedRight = normalizeVersionLabel(right);
    const QString leftCore = normalizedLeft.section('-', 0, 0);
    const QString rightCore = normalizedRight.section('-', 0, 0);
    const QString leftPrerelease = normalizedLeft.contains('-') ? normalizedLeft.section('-', 1) : QString();
    const QString rightPrerelease = normalizedRight.contains('-') ? normalizedRight.section('-', 1) : QString();

    const QStringList leftParts = leftCore.split('.', Qt::SkipEmptyParts);
    const QStringList rightParts = rightCore.split('.', Qt::SkipEmptyParts);
    const int count = qMax(leftParts.size(), rightParts.size());

    for (int i = 0; i < count; ++i) {
        bool leftOk = false;
        bool rightOk = false;
        const int leftValue = i < leftParts.size() ? leftParts[i].toInt(&leftOk) : 0;
        const int rightValue = i < rightParts.size() ? rightParts[i].toInt(&rightOk) : 0;

        if (leftOk && rightOk) {
            if (leftValue < rightValue)
                return -1;
            if (leftValue > rightValue)
                return 1;
            continue;
        }

        const QString leftPart = i < leftParts.size() ? leftParts[i] : QString();
        const QString rightPart = i < rightParts.size() ? rightParts[i] : QString();
        const int textCompare = QString::compare(leftPart, rightPart, Qt::CaseInsensitive);
        if (textCompare < 0)
            return -1;
        if (textCompare > 0)
            return 1;
    }

    if (leftPrerelease.isEmpty() && !rightPrerelease.isEmpty())
        return 1;
    if (!leftPrerelease.isEmpty() && rightPrerelease.isEmpty())
        return -1;
    if (!leftPrerelease.isEmpty() && !rightPrerelease.isEmpty()) {
        const QStringList leftPreParts = splitVersionTokenParts(leftPrerelease);
        const QStringList rightPreParts = splitVersionTokenParts(rightPrerelease);
        const int preCount = qMax(leftPreParts.size(), rightPreParts.size());
        for (int i = 0; i < preCount; ++i) {
            const QString leftPart = i < leftPreParts.size() ? leftPreParts[i] : QString();
            const QString rightPart = i < rightPreParts.size() ? rightPreParts[i] : QString();
            bool leftOk = false;
            bool rightOk = false;
            const int leftValue = leftPart.toInt(&leftOk);
            const int rightValue = rightPart.toInt(&rightOk);

            if (leftOk && rightOk) {
                if (leftValue < rightValue)
                    return -1;
                if (leftValue > rightValue)
                    return 1;
                continue;
            }

            if (leftPart.isEmpty() && !rightPart.isEmpty())
                return -1;
            if (!leftPart.isEmpty() && rightPart.isEmpty())
                return 1;

            const int textCompare = QString::compare(leftPart, rightPart, Qt::CaseInsensitive);
            if (textCompare < 0)
                return -1;
            if (textCompare > 0)
                return 1;
        }
    }

    return 0;
}

QString ACS_Wynn_Builder::installedVersionLabel() const {
    const QString fallbackVersion = CURRENT_VERSION.trimmed();
    const QString versionPath = QDir(QCoreApplication::applicationDirPath()).filePath("version.txt");
    QFile versionFile(versionPath);
    if (!versionFile.exists() || !versionFile.open(QIODevice::ReadOnly | QIODevice::Text))
        return fallbackVersion;

    const QString rawVersion = QString::fromUtf8(versionFile.readAll()).trimmed();
    versionFile.close();
    if (rawVersion.isEmpty())
        return fallbackVersion;

    const QString normalizedVersion = normalizeVersionLabel(rawVersion);
    const QRegularExpression versionPattern(R"(^\d+(?:\.\d+){1,3}(?:-[A-Za-z0-9.-]+)?$)");
    if (!versionPattern.match(normalizedVersion).hasMatch())
        return fallbackVersion;

    return normalizedVersion;
}

void ACS_Wynn_Builder::cleanupUpdateArtifacts() {
    if (downloadReply) {
        downloadReply->deleteLater();
        downloadReply = nullptr;
    }

    if (downloadFile) {
        if (downloadFile->isOpen())
            downloadFile->close();
        delete downloadFile;
        downloadFile = nullptr;
    }

}

// ====================================================
// AUTO UPDATER
// ====================================================

void ACS_Wynn_Builder::checkForUpdates(bool interactive, bool testingChannel, bool autoInstall) {
#ifdef ACS_QA_BUILD
    return;
#endif
    UpdateSecurityConfig& selectedConfig = testingChannel ? testingUpdateConfig : updateConfig;
    QPushButton* selectedButton = btnUpdateApp;
    const QString channelLabel = testingChannel ? "testing build" : "latest release";
    const bool showReleaseChooser = interactive;
    const QUrl metadataUrl = showReleaseChooser ? githubReleasesMetadataUrl() : selectedConfig.metadataUrl;

    // One update at a time: an in-flight quiet install owns the staging paths and
    // the restart, so a second launch-time check must not start a second one.
    if (autoInstall && quietUpdateInstall)
        return;

    if (selectedButton)
        selectedButton->setEnabled(false);

    if (!selectedConfig.enabled) {
        if (selectedButton)
            selectedButton->setEnabled(true);
        if (interactive) {
            QMessageBox::information(this,
                "Updater Disabled",
                QString("The GitHub %1 updater is currently disabled in configuration.").arg(channelLabel));
        }
        return;
    }

    if (!metadataUrl.isValid() || !isTrustedUpdateUrl(selectedConfig, metadataUrl)) {
        if (selectedButton)
            selectedButton->setEnabled(true);
        if (interactive) {
            QMessageBox::warning(this,
                "Updater Configuration Error",
                QString("The %1 metadata URL is missing, not HTTPS, or not on the trusted host list.").arg(showReleaseChooser ? "release list" : channelLabel));
        } else {
            qWarning() << "Updater disabled:" << (showReleaseChooser ? "release list" : channelLabel) << "metadata URL is missing, non-HTTPS, or not allow-listed.";
        }
        return;
    }

    if (interactive)
        this->statusBar()->showMessage(
            showReleaseChooser ? "Loading available GitHub builds..." :
            (testingChannel ? "Checking GitHub for the latest testing build..." : "Checking GitHub for the latest release..."),
            4000);

    QNetworkRequest request(metadataUrl);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setAttribute(QNetworkRequest::User, testingChannel ? kUpdateChannelTesting : kUpdateChannelStable);
    request.setAttribute(QNetworkRequest::UserMax, interactive);
    request.setAttribute(static_cast<QNetworkRequest::Attribute>(QNetworkRequest::User + 1), showReleaseChooser);
    request.setAttribute(static_cast<QNetworkRequest::Attribute>(QNetworkRequest::User + 2), autoInstall);
    request.setHeader(QNetworkRequest::UserAgentHeader, "ACS Tool Updater");
    request.setTransferTimeout(kUpdateMetadataTransferTimeoutMs);
    versionCheckManager->get(request);
}

void ACS_Wynn_Builder::onVersionCheckComplete(QNetworkReply* reply) {
    const bool testingChannel = reply->request().attribute(QNetworkRequest::User).toInt() == kUpdateChannelTesting;
    const bool interactive = reply->request().attribute(QNetworkRequest::UserMax).toBool();
    const bool showReleaseChooser = reply->request().attribute(static_cast<QNetworkRequest::Attribute>(QNetworkRequest::User + 1)).toBool();
    const bool autoInstall = reply->request().attribute(static_cast<QNetworkRequest::Attribute>(QNetworkRequest::User + 2)).toBool();
    UpdateSecurityConfig& selectedConfig = testingChannel ? testingUpdateConfig : updateConfig;
    QPushButton* selectedButton = btnUpdateApp;

    if (selectedButton)
        selectedButton->setEnabled(true);

    if (reply->error() != QNetworkReply::NoError || !isTrustedUpdateUrl(selectedConfig, reply->url())) {
        if (interactive) {
            QMessageBox::warning(this,
                "Update Check Failed",
                reply->error() == QNetworkReply::NoError
                ? "The release metadata was returned from an untrusted URL."
                : "GitHub release metadata could not be fetched.\n\n" + reply->errorString());
        }
        reply->deleteLater();
        return;
    }

    QString latestVersion;
    QUrl packageUrl;
    QString expectedSha256;
    QStringList allowedHosts;
    const QByteArray metadataBytes = reply->readAll();
    const QString installedVersion = installedVersionLabel();

    if (showReleaseChooser) {
        const QList<UpdateReleaseOption> releases = buildReleaseOptions(metadataBytes);
        if (releases.isEmpty()) {
            if (interactive) {
                QMessageBox::warning(this,
                    "Update Check Failed",
                    "The GitHub release list could not be parsed into installable builds.");
            }
            reply->deleteLater();
            return;
        }

        const bool startedInstall = promptForReleaseSelection(releases, installedVersion, testingChannel);
        if (!startedInstall)
            this->statusBar()->showMessage("Update selection canceled.", 3000);
        reply->deleteLater();
        return;
    }

    if (!resolveUpdateMetadata(selectedConfig, metadataBytes, &latestVersion, &packageUrl, &expectedSha256, &allowedHosts)) {
        if (interactive) {
            QMessageBox::warning(this,
                "Update Check Failed",
                "The latest release metadata could not be parsed into a version and downloadable asset.");
        }
        reply->deleteLater();
        return;
    }

    const int versionCompare = compareVersionStrings(latestVersion, installedVersion);
    const bool testingCoreMatchUpgrade =
        testingChannel
        && !latestVersion.isEmpty()
        && versionCompare <= 0
        && versionCore(latestVersion) == versionCore(installedVersion)
        && !versionPrerelease(latestVersion).isEmpty()
        && versionPrerelease(installedVersion).isEmpty();

    if (!latestVersion.isEmpty() && (versionCompare > 0 || testingCoreMatchUpgrade)) {
        if (!isTrustedUpdateUrl(selectedConfig, packageUrl, allowedHosts) || expectedSha256.size() != 64) {
            if (interactive) {
                QMessageBox::warning(this,
                    "Update Check Blocked",
                    QString("A %1 was found, but the release asset is missing a trusted HTTPS download URL or SHA-256 digest.\n\n"
                            "Publish a release asset with a SHA-256 digest, or provide the checksum in ap_groups.json metadata.")
                        .arg(testingChannel ? "testing build" : "release update"));
            } else {
                this->statusBar()->showMessage(
                    testingChannel
                        ? "A newer testing build is available, but the updater could not validate it."
                        : "A newer release is available, but the updater could not validate it.",
                    5000);
            }
            reply->deleteLater();
            return;
        }

        resolvedUpdateVersion = latestVersion;
        resolvedUpdatePackageUrl = packageUrl;
        resolvedUpdateSha256 = expectedSha256;
        resolvedUpdateAllowedHosts = allowedHosts;
        resolvedUpdateChannelLabel = testingChannel ? "testing build" : "release update";
        resolvedUpdateIsTesting = testingChannel;

        if (selectedButton)
            selectedButton->setText("UPDATE " + latestVersion);

        if (interactive) {
            const QMessageBox::StandardButton response = QMessageBox::question(
                this,
                "Install Update",
                QString("Current version: %1\nLatest GitHub %2: %3\n\nDownload and install this update now?")
                .arg(installedVersion, testingChannel ? "testing build" : "release", latestVersion),
                QMessageBox::Yes | QMessageBox::No,
                QMessageBox::Yes);
            if (response == QMessageBox::Yes)
                startUpdateDownload(resolvedUpdatePackageUrl);
            else
                this->statusBar()->showMessage("Update is available whenever you're ready.", 4000);
        } else if (autoInstall) {
            // Launch-time path: install it, no prompt, but say so on screen. The
            // notice doubles as the download progress display.
            this->statusBar()->showMessage(
                QString("Updating to %1. The app will relaunch when it is ready...").arg(latestVersion), 0);
            showAutoUpdateProgress(latestVersion);
            startUpdateDownload(resolvedUpdatePackageUrl, true);
        } else {
            this->statusBar()->showMessage(
                "A newer build is available. Click UPDATE APP to choose and install it.",
                5000);
        }

        reply->deleteLater();
        return;
    }

    if (selectedButton)
        selectedButton->setText("Update app");
    if (interactive) {
        QMessageBox::information(this,
            "Up To Date",
            QString("This build is already current compared with the 10 most recent releases.\n\nInstalled version: %1")
                .arg(installedVersion));
    }

    reply->deleteLater();
}

// The launch-time install is announced: the box stays up for the whole download
// and is the only thing the user has to look at. Closing it cancels this launch's
// update and leaves the app usable on the installed version.
void ACS_Wynn_Builder::showAutoUpdateProgress(const QString& version) {
    closeUpdateProgress();
    autoUpdateNoticeCancelled = false;
    updateDownloadedBytes = 0;
    updateTotalBytes = 0;

    updateProgressDialog = new QProgressDialog(
        QString("Updating to version %1.\n\nThe app will close and restart by itself when the update is ready.")
            .arg(version),
        "Skip for now", 0, 0, this);
    updateProgressDialog->setWindowTitle("Updating ACS Tool");
    updateProgressDialog->setWindowModality(Qt::ApplicationModal);
    updateProgressDialog->setMinimumDuration(0);
    updateProgressDialog->setAutoClose(false);
    updateProgressDialog->setAutoReset(false);
    updateProgressDialog->setMinimumWidth(420);
    updateProgressDialog->setValue(0);
    updateProgressDialog->setWindowFlag(Qt::WindowContextHelpButtonHint, false);

    connect(updateProgressDialog, &QProgressDialog::canceled, this, [this]() {
        autoUpdateNoticeCancelled = true;
        if (downloadReply)
            downloadReply->abort();
        closeUpdateProgress();
        this->statusBar()->showMessage(
            "Update skipped. Use UPDATE APP when you are ready to install it.", 8000);
    });

    updateProgressDialog->show();
}

void ACS_Wynn_Builder::closeUpdateProgress() {
    if (!updateProgressDialog)
        return;

    QProgressDialog* dialog = updateProgressDialog;
    updateProgressDialog = nullptr;
    dialog->hide();
    dialog->deleteLater();
}

// A failed update must never block the app. On the announced launch-time path the
// notice disappears and one message says what happened; a user-initiated update
// gets the usual dialog, because that click is what asked the question.
void ACS_Wynn_Builder::reportUpdateProblem(const QString& title, const QString& message, bool critical) {
    const bool noticeWasShowing = updateProgressDialog != nullptr;
    closeUpdateProgress();

    if (quietUpdateInstall) {
        if (autoUpdateNoticeCancelled) {
            // The user closed the notice; the status line already said so.
            return;
        }

        qWarning() << "Updater:" << title << "-" << message;
        if (noticeWasShowing) {
            QMessageBox::warning(this, title,
                message + "\n\nThe installed version keeps working. Try again later or use UPDATE APP.");
            return;
        }

        this->statusBar()->showMessage("Update not applied. Continuing on the installed version.", 8000);
        return;
    }

    if (critical)
        QMessageBox::critical(this, title, message);
    else
        QMessageBox::warning(this, title, message);
}

void ACS_Wynn_Builder::startUpdateDownload(const QUrl& url, bool quiet) {
    quietUpdateInstall = quiet;
    updateDownloadedBytes = 0;
    updateTotalBytes = 0;
    if (!quiet)
        closeUpdateProgress();
    const UpdateSecurityConfig& selectedConfig = resolvedUpdateIsTesting ? testingUpdateConfig : updateConfig;
    if (!isTrustedUpdateUrl(selectedConfig, url, resolvedUpdateAllowedHosts)) {
        reportUpdateProblem("Update Blocked",
            "The update package URL is not trusted. Only allow-listed HTTPS endpoints are permitted.",
            false);
        quietUpdateInstall = false;
        return;
    }

    const QString packageName = QFileInfo(url.path()).fileName().trimmed();
    const bool packageIsExecutable = packageName.endsWith(".exe", Qt::CaseInsensitive);

    this->statusBar()->showMessage("Downloading update package. Please wait...", 0);
    if (!quiet) {
        QMessageBox::information(this,
            "Updating Application",
            QString("Version %1 is ready to install as a %2.\n\nThe application will download the release asset, close, replace the installed files, and relaunch automatically.")
                .arg(resolvedUpdateVersion.isEmpty() ? QString("update") : resolvedUpdateVersion,
                    resolvedUpdateChannelLabel.isEmpty() ? QString("build") : resolvedUpdateChannelLabel));
        QApplication::processEvents();
    }

    cleanupUpdateArtifacts();

    QString stagingBase = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (stagingBase.isEmpty())
        stagingBase = QStandardPaths::writableLocation(QStandardPaths::TempLocation);
    if (stagingBase.isEmpty())
        stagingBase = QCoreApplication::applicationDirPath();

    const QString stagingRoot = QDir(stagingBase).filePath("Updater");
    const QString payloadRoot = QDir(stagingRoot).filePath("payload");
    QDir().mkpath(stagingRoot);
    QDir(payloadRoot).removeRecursively();

    updateZipPath = QDir(stagingRoot).filePath(packageIsExecutable ? "update.exe" : "update.zip");
    updateBatchPath = QDir(stagingRoot).filePath("update.ps1");
    updateExtractPath = payloadRoot;

    QFile::remove(updateZipPath);
    QFile::remove(updateBatchPath);
    if (QFileInfo(updateZipPath).isDir())
        QDir(updateZipPath).removeRecursively();
    downloadFile = new QFile(updateZipPath);
    if (!downloadFile->open(QIODevice::WriteOnly)) {
        reportUpdateProblem("Update Failed",
            "The updater could not create the temporary package file.\n\nPath: " + updateZipPath +
            "\nError: " + downloadFile->errorString());
        quietUpdateInstall = false;
        cleanupUpdateArtifacts();
        return;
    }

    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setHeader(QNetworkRequest::UserAgentHeader, "ACS Tool Updater");
    request.setTransferTimeout(kUpdatePackageTransferTimeoutMs);
    downloadReply = downloadManager->get(request);
    connect(downloadReply, &QNetworkReply::readyRead, this, &ACS_Wynn_Builder::onDownloadReadyRead);
    connect(downloadReply, &QNetworkReply::finished, this, &ACS_Wynn_Builder::onDownloadFinished);
}

void ACS_Wynn_Builder::onDownloadReadyRead() {
    if (!downloadFile || !downloadReply)
        return;

    const QByteArray chunk = downloadReply->readAll();
    downloadFile->write(chunk);
    updateDownloadedBytes += chunk.size();

    if (!updateProgressDialog)
        return;

    // The first chunk may arrive before the size header is read, so switch the
    // dialog from its busy indicator to a real bar as soon as the total is known.
    if (updateTotalBytes <= 0) {
        updateTotalBytes = downloadReply->header(QNetworkRequest::ContentLengthHeader).toLongLong();
        if (updateTotalBytes > 0)
            updateProgressDialog->setRange(0, static_cast<int>(updateTotalBytes));
    }
    if (updateTotalBytes > 0) {
        updateProgressDialog->setValue(static_cast<int>(qMin(updateDownloadedBytes, updateTotalBytes)));
    }
}

void ACS_Wynn_Builder::onDownloadFinished() {
    if (!downloadReply || !downloadFile) {
        cleanupUpdateArtifacts();
        return;
    }

    downloadFile->write(downloadReply->readAll());
    downloadFile->close();

    const UpdateSecurityConfig& selectedConfig = resolvedUpdateIsTesting ? testingUpdateConfig : updateConfig;
    if (downloadReply->error() != QNetworkReply::NoError || !isTrustedUpdateUrl(selectedConfig, downloadReply->url(), resolvedUpdateAllowedHosts)) {
        reportUpdateProblem("Update Failed",
            "The update download did not complete from a trusted HTTPS source.");
        quietUpdateInstall = false;
        QFile::remove(updateZipPath);
        cleanupUpdateArtifacts();
        return;
    }

    QString expectedSha256 = resolvedUpdateSha256.trimmed().toLower();
    expectedSha256.remove(QRegularExpression("\\s+"));
    if (expectedSha256.size() != 64) {
        reportUpdateProblem("Update Failed",
            "The secure updater is missing a valid SHA-256 checksum.");
        quietUpdateInstall = false;
        QFile::remove(updateZipPath);
        cleanupUpdateArtifacts();
        return;
    }

    QFile packageCheck(updateZipPath);
    if (packageCheck.open(QIODevice::ReadOnly)) {
        QCryptographicHash hash(QCryptographicHash::Sha256);
        hash.addData(&packageCheck);
        packageCheck.close();

        const QString actualHash = QString::fromLatin1(hash.result().toHex());
        if (actualHash != expectedSha256) {
            reportUpdateProblem("Update Failed",
                "Integrity check failed. The downloaded update file does not match "
                "the expected checksum and will not be applied.\n\n"
                "Please download the update manually from GitHub.");
            quietUpdateInstall = false;
            QFile::remove(updateZipPath);
            cleanupUpdateArtifacts();
            return;
        }
    }
    else {
        reportUpdateProblem("Update Failed",
            "The updater could not reopen the downloaded package for checksum validation.");
        quietUpdateInstall = false;
        QFile::remove(updateZipPath);
        cleanupUpdateArtifacts();
        return;
    }

    QFile updateScript(updateBatchPath);
    if (!updateScript.open(QIODevice::WriteOnly | QIODevice::Text)) {
        reportUpdateProblem("Update Failed",
            "The updater could not create the installer script.");
        quietUpdateInstall = false;
        QFile::remove(updateZipPath);
        cleanupUpdateArtifacts();
        return;
    }

    const QString nativePackagePath = QDir::toNativeSeparators(updateZipPath);
    const QString nativeExtractPath = QDir::toNativeSeparators(updateExtractPath);
    const QString nativeAppDir = QDir::toNativeSeparators(QCoreApplication::applicationDirPath());
    const QString nativeTargetExePath = QDir::toNativeSeparators(
        QDir(QCoreApplication::applicationDirPath()).filePath(QFileInfo(QCoreApplication::applicationFilePath()).fileName()));
    const bool packageIsExecutable = nativePackagePath.endsWith(".exe", Qt::CaseInsensitive);

    QTextStream out(&updateScript);
    out << "$ErrorActionPreference = 'Stop'\n"
        << "function Invoke-WithRetry([scriptblock]$Operation, [string]$Description) {\n"
        << "    for ($attempt = 1; $attempt -le 12; $attempt++) {\n"
        << "        try {\n"
        << "            & $Operation\n"
        << "            return\n"
        << "        } catch {\n"
        << "            if ($attempt -eq 12) {\n"
        << "                throw ($Description + ': ' + $_.Exception.Message)\n"
        << "            }\n"
        << "            Start-Sleep -Milliseconds 750\n"
        << "        }\n"
        << "    }\n"
        << "}\n"
        << "Start-Sleep -Seconds 6\n";
    if (packageIsExecutable) {
        out << "$package = \"" << nativePackagePath << "\"\n"
            << "$targetExe = \"" << nativeTargetExePath << "\"\n"
            << "$targetDir = Split-Path -Parent $targetExe\n"
            << "Invoke-WithRetry { Copy-Item -LiteralPath $package -Destination $targetExe -Force } 'Replace executable'\n"
            << "Start-Process -FilePath $targetExe -WorkingDirectory $targetDir\n";
    } else {
        out << "$zip = \"" << nativePackagePath << "\"\n"
            << "$extract = \"" << nativeExtractPath << "\"\n"
            << "$target = \"" << nativeAppDir << "\"\n"
            << "$targetExe = \"" << nativeTargetExePath << "\"\n"
            << "Remove-Item -LiteralPath $extract -Recurse -Force -ErrorAction SilentlyContinue\n"
            << "Expand-Archive -LiteralPath $zip -DestinationPath $extract -Force\n"
            << "$items = Get-ChildItem -LiteralPath $extract\n"
            << "$source = if ($items.Count -eq 1 -and $items[0].PSIsContainer) { $items[0].FullName } else { $extract }\n"
            << "Invoke-WithRetry {\n"
            << "    Get-ChildItem -LiteralPath $source -Force | ForEach-Object {\n"
            << "        Copy-Item -LiteralPath $_.FullName -Destination $target -Recurse -Force\n"
            << "    }\n"
            << "} 'Copy extracted update files'\n"
            << "Start-Process -FilePath $targetExe -WorkingDirectory $target\n";
    }
    out << "Remove-Item -LiteralPath \"" << nativePackagePath << "\" -Force -ErrorAction SilentlyContinue\n"
        << "Remove-Item -LiteralPath \"" << nativeExtractPath << "\" -Recurse -Force -ErrorAction SilentlyContinue\n"
        << "$scriptPath = $MyInvocation.MyCommand.Path\n"
        << "Start-Sleep -Milliseconds 500\n"
        << "Remove-Item -LiteralPath $scriptPath -Force -ErrorAction SilentlyContinue\n";
    updateScript.close();

    if (!QProcess::startDetached("powershell.exe", QStringList()
        << "-NoProfile"
        << "-ExecutionPolicy" << "Bypass"
        << "-WindowStyle" << "Hidden"
        << "-File" << updateBatchPath)) {
        reportUpdateProblem("Update Failed",
            "The updater could not launch the installer script.");
        quietUpdateInstall = false;
        QFile::remove(updateZipPath);
        QFile::remove(updateBatchPath);
        return;
    }

    // Leave the notice up, say the update landed, and let it repaint before quitting
    // so the last thing on screen is not a frozen progress bar.
    if (updateProgressDialog) {
        if (updateProgressDialog->maximum() > 0)
            updateProgressDialog->setValue(updateProgressDialog->maximum());
        updateProgressDialog->setLabelText("Update ready. Restarting the app...");
        updateProgressDialog->setCursor(Qt::WaitCursor);
        updateProgressDialog->repaint();
    }
    cleanupUpdateArtifacts();
    this->statusBar()->showMessage("Update downloaded. Restarting to apply update...", 0);
    QApplication::processEvents();
    QApplication::quit();
}

// ====================================================
// FRAMELESS WINDOW DRAG
// ====================================================

void ACS_Wynn_Builder::mousePressEvent(QMouseEvent* event) {
    // FIX (UI/UX): Expanded drag zone from 40px to 50px for easier grabbing.
    // The manual move() loop has been replaced with the native Windows move
    // loop so Aero Snap, snap-to-edge and drag-to-maximise all work again.
    if (event->button() == Qt::LeftButton && event->pos().y() < 50) {
#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0)
        if (QWindow* handle = windowHandle()) {
            if (handle->startSystemMove()) {
                event->accept();
                return;
            }
        }
#endif
        // Fallback for platforms/back-ends without a system move loop.
        dragPosition = event->globalPosition().toPoint() - frameGeometry().topLeft();
        event->accept();
        return;
    }

    QMainWindow::mousePressEvent(event);
}

void ACS_Wynn_Builder::mouseMoveEvent(QMouseEvent* event) {
    // Only reached when startSystemMove() was unavailable or refused.
    if (event->buttons() & Qt::LeftButton && event->pos().y() < 50) {
        move(event->globalPosition().toPoint() - dragPosition);
        event->accept();
        return;
    }

    QMainWindow::mouseMoveEvent(event);
}



