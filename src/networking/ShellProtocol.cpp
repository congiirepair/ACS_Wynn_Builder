#include "networking/Protocol.h"
#include "networking/ShellProtocol.h"
#include "networking/SshClient.h"
#include "networking/Timeouts.h"
#ifdef ACS_ROOM_PROVISIONING
#include "provisioning/rooms/SuiteWorkflow.h"
#endif
#include <QRegularExpression>
#include <QThread>
#include <QElapsedTimer>
#include <algorithm>
#include <functional>

int commandMaxWaitMs(const QString &rawLine, const QString &previousRawLine) {
    const QString line = rawLine.trimmed().toLower();
    const QString previousLine = previousRawLine.trimmed().toLower();
    if (line.isEmpty())
        return 2000;

    if (line == "configuration commit" || line == "write memory" || line == "save config" ||
        line.startsWith("copy running-config startup-config")) {
        return 15000;
    }

    if (line == "y" &&
        (previousLine == "save config" || previousLine.startsWith("copy running-config startup-config"))) {
        return 15000;
    }

    return 2000;
}

// Returns the last non-empty line of the buffer tail with terminal noise
// removed. `hasPrecedingContent` reports whether anything came before that
// line, which is how we make sure the command echo has already landed.
static QString controllerTailLine(const QString &buffer, bool *hasPrecedingContent = nullptr) {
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
        *hasPrecedingContent =
            truncated || (lastBreak >= 0 && !QStringView(tail).left(lastBreak).trimmed().isEmpty());
    }

    return lastBreak >= 0 ? tail.mid(lastBreak + 1) : tail;
}

// True when the buffer ends with something that really looks like a
// controller prompt handed back to us.
//   Aruba : "(WYNN-MC1) #", "(WYNN-MC1) [mynode] #", "(WYNN-MC1) *[mynode] (config) #"
//   Cisco : "(Cisco Controller) >"
// The leading "(hostname)" group is required, which is what keeps a stray '#'
// in command output from ever advancing the loop.
bool tailLooksLikeControllerPrompt(const QString &buffer) {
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

TowersPrompt parseTowersPrompt(const QString &reply) {
    bool hasContent = false;
    const QString line = controllerTailLine(reply, &hasContent);
    if (!hasContent || line.size() > 256)
        return {};
    static const QRegularExpression shape(
        R"rx(^\s*\([^()\r\n]{1,60}\)\s*([*^~]{0,3})\s*\[([^\[\]\r\n]{1,60})\]\s*)rx"
        R"rx((?:\((?:[^()"\r\n]|"[^"\r\n]*")+\)\s*)?#(?:[ \t\x08]*#)?[ \t\x08]*$)rx");
    const auto match = shape.match(line);
    if (!match.hasMatch())
        return {};
    return {match.captured(2), match.captured(1).contains('^')};
}

bool towersPromptMatches(const QString &reply, const QString &node) {
    const auto prompt = parseTowersPrompt(reply);
    return !prompt.node.isEmpty() && prompt.node == node.section('/', -1);
}

// True when the buffer ends with a yes/no confirmation question. Used only for
// commands whose very next script line answers the question (a bare "y"), so a
// detected question means "the controller is ready for the answer".
static bool tailLooksLikeConfirmationQuestion(const QString &buffer) {
    bool hasPrecedingContent = false;
    const QString line = controllerTailLine(buffer, &hasPrecedingContent);
    if (!hasPrecedingContent || line.isEmpty() || line.size() > 300)
        return false;

    static const QRegularExpression questionShape(
        R"((?:\(\s*y\s*/\s*n\s*\)|\(\s*yes\s*/\s*no\s*\))\s*[:?]?\s*$)",
        QRegularExpression::CaseInsensitiveOption);
    return questionShape.match(line).hasMatch();
}

bool isScriptComment(const QString &rawLine) {
    const QString line = rawLine.trimmed();
    return line.isEmpty() || line.startsWith('!');
}

// Decides how a given script line is allowed to complete early.
CommandCompletionSignal completionSignalForCommand(const QString &rawLine, const QString &previousRawLine,
                                                   const QString &nextRawLine) {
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

bool commandCanFinishAfterQuiet(CommandCompletionSignal signal, const QString &response) {
    return signal != CommandCompletionSignal::RequiredPrompt || !parseTowersPrompt(response).node.isEmpty();
}

// Drop-in replacement for waitForShellQuiet() that additionally captures the
// individual command's response and can finish early on a prompt/question.
// With CommandCompletionSignal::QuietOnly it is behaviourally identical to
// waitForShellQuiet(), including the false-on-timeout return value that both
// deploy loops turn into the existing WARNING message.
bool waitForCommandCompletion(ssh_channel channel, char *readBuf, int readBufSize, int quietWindowMs,
                              int maxWaitMs, CommandCompletionSignal signal, QString *commandOutput,
                              QString *transcript, std::function<void(const QString &)> onChunk) {
    QString localOutput;
    QString *response = commandOutput ? commandOutput : &localOutput;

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
        } else {
            // Use the same quiet window as Wynn & Encore. On Towers the final
            // redraw must still be a complete prompt with an explicit node.
            if (quietTimer.elapsed() >= quietWindowMs && commandCanFinishAfterQuiet(signal, *response))
                return true;
            QThread::msleep(kCiscoReadPollMs);
        }
    }

    return false;
}

// Extend these lists as new controller wording shows up. Matching is
// case-insensitive substring matching against the command's own response, with
// the echoed command line skipped so an unlucky SSID can never trip a match.

const QStringList &arubaErrorPatterns() {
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

const QStringList &ciscoErrorPatterns() {
    static const QStringList patterns = {
        "incorrect usage",
        // AireOS also reports syntax errors as "Incorrect input!".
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
QString findCommandErrorLine(const QString &command, const QString &response, bool isCiscoMode) {
    if (response.trimmed().isEmpty())
        return QString();

    const QStringList &patterns = isCiscoMode ? ciscoErrorPatterns() : arubaErrorPatterns();
    const QString normalizedCommand = command.trimmed();

    QString cleaned = response;
    static const QRegularExpression ansiEscape(R"(\x1B\[[0-9;?]*[A-Za-z])");
    cleaned.remove(ansiEscape);
    cleaned = stripCiscoPagerTokens(cleaned);
    cleaned.replace("\r\n", "\n");
    cleaned.replace('\r', '\n');

    const QStringList responseLines = cleaned.split('\n');
    for (const QString &rawResponseLine : responseLines) {
        const QString line = rawResponseLine.trimmed();
        if (line.isEmpty())
            continue;

        if (line == normalizedCommand)
            continue;

        // Ignore prompt-prefixed echoes so SSIDs containing error text remain valid.
        if (!normalizedCommand.isEmpty() && line.endsWith(normalizedCommand)) {
            const QString echoPrefix = line.left(line.size() - normalizedCommand.size()).trimmed();
            if (echoPrefix.endsWith('#') || echoPrefix.endsWith('>'))
                continue;
        }

        const QString lowered = line.toLower();
        for (const QString &pattern : patterns) {
            if (lowered.contains(pattern))
                return line;
        }
    }

    return QString();
}

QStringList deploymentSummaryLines(int commandCount, const QList<QPair<QString, QString>> &failures,
                                   qint64 elapsedMs) {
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
    for (const QPair<QString, QString> &failure : failures)
        summary << QString(">>>     FAILED: '%1' -> %2").arg(failure.first, failure.second);
    summary << ">>> Review the transcript above and re-check these commands on the";
    summary << ">>> controller before treating this deployment as done.";
    summary << ">>> !!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!";
    return summary;
}

int progressStepForCommandCount(int commandCount) {
    return qMax(10, commandCount / 10);
}

#ifdef ACS_ROOM_PROVISIONING
Rooms::RoomPrompt Rooms::roomPrompt(const QString &tail, bool opening) {
    // The login banner has no command echo.
    const auto prompt = parseTowersPrompt(opening ? "login\n" + tail : tail);
    return {prompt.node, prompt.pending};
}
#endif
