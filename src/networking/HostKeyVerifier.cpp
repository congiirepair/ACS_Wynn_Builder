#include "networking/HostKeyVerifier.h"
#include "networking/HostTrust.h"
#include "networking/SshClient.h"
#include "networking/Timeouts.h"
#include <QDate>
#include <QDateTime>
#include <QTcpSocket>

struct ControllerPreflightCacheEntry {
    QString ip;
    QString user;
    bool isCiscoMode = false;
    qint64 verifiedAtMs = 0;
};

static ControllerPreflightCacheEntry preflightCache;

QString normalizedControllerIdentity(QString value) {
    return value.trimmed().toLower();
}

bool hasFreshTrustedControllerPreflight(const QString &ip, const QString &user,
                                        const DeploymentOptions &deployOptions) {
    if (preflightCache.verifiedAtMs <= 0)
        return false;

    const qint64 ageMs = QDateTime::currentMSecsSinceEpoch() - preflightCache.verifiedAtMs;
    if (ageMs < 0 || ageMs > kTrustedControllerPreflightCacheMs)
        return false;

    return preflightCache.isCiscoMode == deployOptions.useCiscoShellLogin &&
           normalizedControllerIdentity(preflightCache.ip) == normalizedControllerIdentity(ip) &&
           normalizedControllerIdentity(preflightCache.user) == normalizedControllerIdentity(user);
}

void rememberTrustedControllerPreflight(const QString &ip, const QString &user,
                                        const DeploymentOptions &deployOptions) {
    preflightCache.ip = ip.trimmed();
    preflightCache.user = user.trimmed();
    preflightCache.isCiscoMode = deployOptions.useCiscoShellLogin;
    preflightCache.verifiedAtMs = QDateTime::currentMSecsSinceEpoch();
}

void clearTrustedControllerPreflightCache() {
    preflightCache = ControllerPreflightCacheEntry();
}

bool probeControllerEndpoint(const QString &ip, int port, int timeoutMs, QString *errorMessage) {
    if (errorMessage)
        errorMessage->clear();

    QTcpSocket socket;
    socket.connectToHost(ip.trimmed(), quint16(port));
    if (socket.waitForConnected(timeoutMs)) {
        socket.abort();
        return true;
    }

    if (errorMessage) {
        *errorMessage =
            QString("Could not reach %1:%2 within %3 ms. Check the controller IP and VPN connection.")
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

static QString sshFingerprint(ssh_session session) {
    ssh_key key = nullptr;
    unsigned char *hash = nullptr;
    size_t length = 0;
    QString result;
    if (ssh_get_server_publickey(session, &key) == SSH_OK &&
        ssh_get_publickey_hash(key, SSH_PUBLICKEY_HASH_SHA256, &hash, &length) == SSH_OK && hash &&
        length) {
        char *printed = ssh_get_fingerprint_hash(SSH_PUBLICKEY_HASH_SHA256, hash, length);
        if (printed) {
            result = QString::fromUtf8(printed);
            ssh_string_free_char(printed);
        }
    }
    if (hash)
        ssh_clean_pubkey_hash(&hash);
    if (key)
        ssh_key_free(key);
    return result;
}

HostTrustProbeResult inspectTrustedHost(const QString &ip, const QString &user,
                                        const DeploymentOptions &deployOptions) {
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

    const long sshTimeoutSeconds =
        deployOptions.useCiscoShellLogin ? kCiscoTrustCheckTimeoutSeconds : kArubaTrustCheckTimeoutSeconds;
    applySshOptions(session, ip, user, deployOptions.useCiscoShellLogin, sshTimeoutSeconds);

    const auto cleanupSession = [&]() {
        closeSshSession(session);
    };

    if (ssh_connect(session) != SSH_OK) {
        result.errorMessage =
            QString("Connection failed during host trust check: %1").arg(ssh_get_error(session));
        cleanupSession();
        return result;
    }

    const int knownState = ssh_session_is_known_server(session);
    if (knownState == SSH_KNOWN_HOSTS_OK) {
        result.trusted = true;
        cleanupSession();
        return result;
    }

    result.fingerprint = sshFingerprint(session);
    if (result.fingerprint.isEmpty())
        result.errorMessage = "Could not read the controller fingerprint.";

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
            result.errorMessage =
                QString("Unable to verify the controller host key: %1").arg(ssh_get_error(session));
            break;
    }

    if (result.errorMessage.isEmpty())
        result.needsApproval = true;

    cleanupSession();
    return result;
}

bool saveTrustedHost(const QString &ip, const QString &user, const DeploymentOptions &deployOptions,
                     const QString &expected, QString *errorMessage) {
    if (errorMessage)
        errorMessage->clear();

    ssh_session session = ssh_new();
    if (!session) {
        if (errorMessage)
            *errorMessage = "Unable to create SSH session for host trust acceptance.";
        return false;
    }

    const long sshTimeoutSeconds =
        deployOptions.useCiscoShellLogin ? kCiscoTrustCheckTimeoutSeconds : kArubaTrustCheckTimeoutSeconds;
    applySshOptions(session, ip, user, deployOptions.useCiscoShellLogin, sshTimeoutSeconds);

    const auto cleanupSession = [&]() {
        closeSshSession(session);
    };

    if (ssh_connect(session) != SSH_OK) {
        if (errorMessage)
            *errorMessage =
                QString("Connection failed while saving host trust: %1").arg(ssh_get_error(session));
        cleanupSession();
        return false;
    }

    if (expected.isEmpty() || sshFingerprint(session) != expected) {
        if (errorMessage)
            *errorMessage = "Host key changed during approval. No key was saved.";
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
