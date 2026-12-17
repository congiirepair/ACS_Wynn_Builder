#include "networking/Authentication.h"
#include "networking/SshClient.h"
#include "networking/Timeouts.h"
#include <QDate>
#include <QChar>
#include <QThread>
#include <QDateTime>
#include <QElapsedTimer>
#include <algorithm>
#include <functional>

void applySshOptions(ssh_session session, const QString &host, const QString &user, bool isCiscoMode,
                     long timeoutSeconds) {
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

    const char *preferredHostKeys = "ssh-rsa,rsa-sha2-256,rsa-sha2-512,ecdsa-sha2-nistp256,ssh-ed25519";
    const char *preferredKex =
        "diffie-hellman-group14-sha1,diffie-hellman-group14-sha256,diffie-hellman-group1-sha1,diffie-hellman-group-exchange-sha1,diffie-hellman-group-exchange-sha256,ecdh-sha2-nistp256,curve25519-sha256";
    const char *preferredCiphers = "aes128-ctr,aes192-ctr,aes256-ctr,aes128-cbc,aes256-cbc,3des-cbc";
    const char *preferredHmacs = "hmac-sha1,hmac-sha2-256,hmac-sha2-512";

    ssh_options_set(session, SSH_OPTIONS_HOSTKEYS, preferredHostKeys);
    ssh_options_set(session, SSH_OPTIONS_KEY_EXCHANGE, preferredKex);
    ssh_options_set(session, SSH_OPTIONS_CIPHERS_C_S, preferredCiphers);
    ssh_options_set(session, SSH_OPTIONS_CIPHERS_S_C, preferredCiphers);
    ssh_options_set(session, SSH_OPTIONS_HMAC_C_S, preferredHmacs);
    ssh_options_set(session, SSH_OPTIONS_HMAC_S_C, preferredHmacs);
}

void closeSshChannel(ssh_channel &channel) {
    if (!channel)
        return;

    ssh_channel_send_eof(channel);
    ssh_channel_close(channel);
    ssh_channel_free(channel);
    channel = nullptr;
}

void closeSshSession(ssh_session &session) {
    if (!session)
        return;

    ssh_disconnect(session);
    ssh_free(session);
    session = nullptr;
}

bool readNonBlockingShell(ssh_channel channel, char *readBuf, int readBufSize, QString *collected,
                          std::function<void(const QString &)> onChunk) {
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

bool waitForPrompt(ssh_channel channel, char *readBuf, int readBufSize, const QStringList &prompts,
                   int timeoutMs, QString *transcript, QString *errorMessage, const QString &stageLabel,
                   std::function<void(const QString &)> onChunk) {
    QString collected = transcript ? *transcript : QString();
    QElapsedTimer timer;
    timer.start();

    while (timer.elapsed() < timeoutMs) {
        const bool receivedData = readNonBlockingShell(channel, readBuf, readBufSize, &collected, onChunk);
        const QString lowered = collected.toLower();
        for (const QString &prompt : prompts) {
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

bool waitForShellQuiet(ssh_channel channel, char *readBuf, int readBufSize, int quietWindowMs,
                       int maxWaitMs, QString *transcript, std::function<void(const QString &)> onChunk) {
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

int writeShellLine(ssh_channel channel, const QString &line) {
    const QByteArray payload = (line + "\n").toUtf8();
    return ssh_channel_write(channel, payload.constData(), static_cast<uint32_t>(payload.size()));
}

bool completeCiscoShellLogin(ssh_channel channel, const QString &user, const QString &pass, char *readBuf,
                             int readBufSize, QString *errorMessage,
                             std::function<void(const QString &)> onChunk,
                             std::function<void(const QString &)> onLog, int overallTimeoutMs) {
    auto log = [&](const QString &message) {
        if (onLog)
            onLog(message);
    };

    QElapsedTimer loginTimer;
    loginTimer.start();
    auto remainingLoginBudget = [&]() {
        return overallTimeoutMs - static_cast<int>(loginTimer.elapsed());
    };
    auto failIfOutOfBudget = [&](const QString &stageLabel) {
        if (remainingLoginBudget() > 0)
            return false;

        if (errorMessage)
            *errorMessage =
                QString(
                    "Timed out during %1. The Cisco controller did not finish shell login before the safety deadline.")
                    .arg(stageLabel);
        return true;
    };

    auto waitForCiscoPrompt = [&](const QStringList &prompts, const QString &stageLabel,
                                  QString *transcript) {
        if (failIfOutOfBudget(stageLabel))
            return false;

        const int firstAttemptTimeout = qMin(kCiscoPromptTimeoutMs, remainingLoginBudget());
        if (waitForPrompt(channel, readBuf, readBufSize, prompts, firstAttemptTimeout, transcript,
                          errorMessage, stageLabel, onChunk))
            return true;

        if (failIfOutOfBudget(stageLabel + " retry"))
            return false;
        log(">>> Cisco shell login: no prompt detected, sending another Enter...");
        writeShellLine(channel, QString());
        const int retryTimeout = qMin(kCiscoLoginRetryTimeoutMs, remainingLoginBudget());
        if (retryTimeout > 0 && waitForPrompt(channel, readBuf, readBufSize, prompts, retryTimeout,
                                              transcript, errorMessage, stageLabel + " retry", onChunk))
            return true;

        if (failIfOutOfBudget(stageLabel + " final retry"))
            return false;
        log(">>> Cisco shell login: still waiting, sending one final Enter...");
        writeShellLine(channel, QString());
        const int finalRetryTimeout = qMin(kCiscoLoginRetryTimeoutMs, remainingLoginBudget());
        return finalRetryTimeout > 0 &&
               waitForPrompt(channel, readBuf, readBufSize, prompts, finalRetryTimeout, transcript,
                             errorMessage, stageLabel + " final retry", onChunk);
    };

    ssh_channel_write(channel, "\n", 1);
    QThread::msleep(300);

    QString transcript;
    if (!waitForCiscoPrompt({"login as:", "please enter the user", "user:", "password:", ">", "#"},
                            "initial Cisco controller prompt", &transcript))
        return false;

    QString loweredTranscript = transcript.toLower();
    if (loweredTranscript.contains("login as:")) {
        log(">>> Cisco shell login: sending blank login name...");
        writeShellLine(channel, QString());
        transcript.clear();
        if (!waitForCiscoPrompt({"please enter the user", "user:", "password:", ">", "#"},
                                "blank login name handoff", &transcript))
            return false;
        loweredTranscript = transcript.toLower();
    }

    if (loweredTranscript.contains("user:")) {
        log(">>> Cisco shell login: sending username...");
        writeShellLine(channel, user);
        transcript.clear();
        if (!waitForCiscoPrompt({"password:", "user:", ">", "#"}, "username submission", &transcript))
            return false;
        loweredTranscript = transcript.toLower();

        if (loweredTranscript.contains("user:")) {
            log(">>> Cisco shell login: controller repeated user prompt, sending username again...");
            writeShellLine(channel, user);
            transcript.clear();
            if (!waitForCiscoPrompt({"password:", ">", "#"}, "username resubmission", &transcript))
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
        if (!waitForPrompt(channel, readBuf, readBufSize, {">", "#", "save config", "config wlan"},
                           passwordTimeout, &transcript, errorMessage, "password submission", onChunk))
            return false;
    }

    return true;
}

QString stripCiscoPagerTokens(QString chunk) {
    chunk.replace("--More-- or (q)uit", "", Qt::CaseInsensitive);
    chunk.replace("--More--", "", Qt::CaseInsensitive);
    chunk.replace("(q)uit", "", Qt::CaseInsensitive);
    return chunk;
}

// Check libssh's effective options after ssh_connect processes local SSH config.
// Host-key trust is checked separately before either authentication method runs.
QString controllerLoginMismatch(ssh_session session, const QString &host, const QString &user) {
    auto matches = [session](ssh_options_e option, const QString &expected) {
        char *value = nullptr;
        const bool ok = ssh_options_get(session, option, &value) == SSH_OK && value &&
                        !expected.isEmpty() && expected.toUtf8() == QByteArray(value);
        if (value)
            ssh_string_free_char(value);
        return ok;
    };
    unsigned int port = 0;
    if (!matches(SSH_OPTIONS_HOST, host) || ssh_options_get_port(session, &port) != SSH_OK || port != 22)
        return "SSH could not confirm the selected controller and port 22. No password was sent.";
    if (!matches(SSH_OPTIONS_USER, user))
        return "SSH could not confirm the username entered on the form. No password was sent.";
    return {};
}

QString sshDenial(bool interactive, bool answered, int methods) {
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
        if (methods & SSH_AUTH_METHOD_PASSWORD)
            offered << "password";
        if (methods & SSH_AUTH_METHOD_INTERACTIVE)
            offered << "keyboard-interactive";
        if (methods & SSH_AUTH_METHOD_PUBLICKEY)
            offered << "public key";
        if (methods & SSH_AUTH_METHOD_GSSAPI_MIC)
            offered << "GSSAPI";
        if (methods & SSH_AUTH_METHOD_HOSTBASED)
            offered << "host-based";
    }
    if (!offered.isEmpty())
        reason += "\nServer listed " + offered.join(", ") + ".";
    return reason + "\nNo retry was made. Rejection time " +
           QDateTime::currentDateTimeUtc().toString("yyyy-MM-dd HH:mm:ss 'UTC'");
}

// Run exactly the chosen method after host verification. Never try a second
// password on denial or substitute the password for an OTP or a new password.
QString authenticateController(ssh_session session, const QString &pass, bool keyboardInteractive,
                               const SshAuthApi &api) {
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
            if (count == 0)
                continue; // Informational message with no input.
            char echo = 1;
            const auto prompt = count == 1
                                    ? QString::fromUtf8(api.prompt(session, 0, &echo)).trimmed().toLower()
                                    : QString();
            if (answered || echo ||
                (prompt != "password:" && prompt != "password" && prompt != "enter password:"))
                return "SSH requested extra or unrecognized input. The prompt was left unanswered.";
            auto bytes = pass.toUtf8();
            const int rc = api.answer(session, 0, bytes.constData());
            bytes.fill(0);
            if (rc != SSH_OK)
                return "Could not answer the SSH password prompt.";
            answered = true;
        }
    }
    if (result == SSH_AUTH_SUCCESS)
        return {};
    if (result == SSH_AUTH_PARTIAL)
        return "SSH requires additional verification. Check with the controller administrator.";
    if (result == SSH_AUTH_DENIED)
        return sshDenial(keyboardInteractive, answered, api.methods(session, nullptr));
    return "SSH sign-in could not finish. Check the connection to the controller.";
}
