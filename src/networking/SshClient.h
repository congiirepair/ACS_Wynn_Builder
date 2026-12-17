#pragma once
#include "networking/Authentication.h"
#include "networking/Timeouts.h"
#include <libssh/libssh.h>
#include <functional>
#include <QStringList>

void applySshOptions(ssh_session session, const QString &host, const QString &user, bool isCiscoMode,
                     long timeoutSeconds);
void closeSshChannel(ssh_channel &channel);
void closeSshSession(ssh_session &session);
bool readNonBlockingShell(ssh_channel channel, char *readBuf, int readBufSize, QString *collected,
                          std::function<void(const QString &)> onChunk = {});
bool waitForPrompt(ssh_channel channel, char *readBuf, int readBufSize, const QStringList &prompts,
                   int timeoutMs, QString *transcript, QString *errorMessage, const QString &stageLabel,
                   std::function<void(const QString &)> onChunk = {});
bool waitForShellQuiet(ssh_channel channel, char *readBuf, int readBufSize, int quietWindowMs,
                       int maxWaitMs, QString *transcript = nullptr,
                       std::function<void(const QString &)> onChunk = {});
int writeShellLine(ssh_channel channel, const QString &line);
bool completeCiscoShellLogin(ssh_channel channel, const QString &user, const QString &pass, char *readBuf,
                             int readBufSize, QString *errorMessage = nullptr,
                             std::function<void(const QString &)> onChunk = {},
                             std::function<void(const QString &)> onLog = {},
                             int overallTimeoutMs = kCiscoLoginOverallTimeoutMs);
QString stripCiscoPagerTokens(QString chunk);
QString controllerLoginMismatch(ssh_session session, const QString &host, const QString &user);
QString sshDenial(bool interactive, bool answered, int methods);
QString authenticateController(ssh_session session, const QString &pass, bool keyboardInteractive,
                               const SshAuthApi &api = {});
