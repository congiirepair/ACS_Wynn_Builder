#pragma once
#include "networking/Protocol.h"
#include <libssh/libssh.h>
#include <functional>
#include <QtGlobal>
#include <QStringList>

int commandMaxWaitMs(const QString &rawLine, const QString &previousRawLine = QString());
bool tailLooksLikeControllerPrompt(const QString &buffer);
TowersPrompt parseTowersPrompt(const QString &reply);
bool towersPromptMatches(const QString &reply, const QString &node);
bool isScriptComment(const QString &rawLine);
CommandCompletionSignal completionSignalForCommand(const QString &rawLine, const QString &previousRawLine,
                                                   const QString &nextRawLine);
bool commandCanFinishAfterQuiet(CommandCompletionSignal signal, const QString &response);
bool waitForCommandCompletion(ssh_channel channel, char *readBuf, int readBufSize, int quietWindowMs,
                              int maxWaitMs, CommandCompletionSignal signal, QString *commandOutput,
                              QString *transcript = nullptr,
                              std::function<void(const QString &)> onChunk = {});
QString findCommandErrorLine(const QString &command, const QString &response, bool isCiscoMode);
QStringList deploymentSummaryLines(int commandCount, const QList<QPair<QString, QString>> &failures,
                                   qint64 elapsedMs);
int progressStepForCommandCount(int commandCount);
