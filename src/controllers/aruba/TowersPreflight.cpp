#include "controllers/Validation.h"
#include "controllers/aruba/ArubaConfig.h"
#include "controllers/aruba/TowersPreflight.h"
#include "networking/ShellProtocol.h"
#include <QRegularExpression>
#include <QSet>
#include <QMap>
#include <algorithm>
#include <functional>

static const QStringList towersDefinitionTypes{"ap-group",
                                               "wlan virtual-ap",
                                               "wlan ssid-profile",
                                               "wlan ht-ssid-profile",
                                               "aaa authentication dot1x",
                                               "aaa profile"};

static QString towersDefinitionType(const QString &line) {
    for (const auto &type : towersDefinitionTypes)
        if (line.startsWith(type) && (line.size() == type.size() || line.at(type.size()).isSpace()))
            return type;
    return {};
}

static QString normalizeTowersListing(QString reply) {
    static const QRegularExpression ansi(R"(\x1B\[[0-9;?]*[A-Za-z])");
    return reply.remove(ansi).replace('\r', '\n');
}

// The shared node may already have a profile with this name, even when the
// selected group does not use it. Read definition names only, before config mode.
QString checkTowersDefinitions(const QString &script, const QString &listing) {
    static const QRegularExpression definition(
        R"rx(^(ap-group|wlan virtual-ap|wlan ssid-profile|wlan ht-ssid-profile|aaa authentication dot1x|aaa profile)\s+(?:"([^"]+)"|([A-Za-z0-9_.:-]+))$)rx");
    const QString incomplete =
        "Cannot verify controller profile and group names. No configuration commands sent.";
    QMap<QString, QSet<QString>> names;
    // Literal include filters also return references and unrelated AAA lines.
    // Count only definitions. A malformed relevant line could hide a collision.
    const QString clean = normalizeTowersListing(listing);
    if (clean.contains("--More--", Qt::CaseInsensitive))
        return incomplete;
    for (const auto &raw : clean.split('\n')) {
        const QString line = raw.trimmed();
        const QString type = towersDefinitionType(line);
        if (type.isEmpty())
            continue;
        const auto match = definition.match(line);
        const QString name = match.captured(2).isEmpty() ? match.captured(3) : match.captured(2);
        if (!match.hasMatch() || name.trimmed().isEmpty() || !safeCliValue(name))
            return "Cannot read a " + type + " name. No configuration commands sent.";
        names[type].insert(name);
    }
    for (const auto &type : towersDefinitionTypes)
        if (!names.contains(type))
            return "No " + type +
                   " definitions returned at the Towers node. No configuration commands sent.";
    const bool creating = script.contains("\nwlan virtual-ap ");
    const bool groupOnly =
        !creating && !script.contains("\n  virtual-ap ") && !script.contains("\n  no virtual-ap ");
    const bool detach = script.contains("\n  no virtual-ap ");
    for (const auto &raw : script.split('\n')) {
        const QString line = raw.trimmed();
        const auto match = definition.match(line);
        if (match.hasMatch()) {
            const auto type = match.captured(1);
            const auto name = match.captured(2).isEmpty() ? match.captured(3) : match.captured(2);
            const bool exists = names.value(type).contains(name);
            if (type == "ap-group") {
                if (!exists && (existingTowersDestination(name) || detach))
                    return "Selected group is missing. No configuration commands sent.";
                if (exists && groupOnly)
                    return "This ACS group already exists. No configuration commands sent.";
            } else {
                for (const auto &existing : names.value(type))
                    if (existing.compare(name, Qt::CaseInsensitive) == 0)
                        return "An existing WLAN or AAA profile would be changed. Use Link existing WLAN or choose a different name.";
            }
        } else if (!creating && (line.startsWith("virtual-ap ") || line.startsWith("no virtual-ap "))) {
            const auto profile = line.section('"', 1, 1);
            if (!names.value("wlan virtual-ap").contains(profile))
                return "Existing virtual AP profile not found. No configuration commands sent.";
            if (line.startsWith("no virtual-ap ")) {
                // This check works on another PC without saving customer data.
                // Ownership is confirmed separately in the deployment review.
                if (profile.compare("default", Qt::CaseInsensitive) == 0)
                    return "The default profile is protected. No configuration commands sent.";
                for (const auto &type : towersDefinitionTypes)
                    if (type != "ap-group" && !names.value(type).contains(profile))
                        return "No exact " + type + " match for this WLAN. No configuration commands sent.";
            }
        }
    }
    return {};
}

// Keep replies in memory only. Never include controller output in diagnostics.
QString verifyTowersBeforeConfig(const QString &script, const QString &node,
                                 const std::function<bool(const QString &, QString &)> &readCommand) {
    QString listing;
    bool pending = false;
    for (const QString &filter : QStringList{"", "ap-group", "virtual-ap", "ssid-profile", "aaa"}) {
        const QString command =
            filter.isEmpty() ? "no paging" : "show configuration effective | include " + filter;
        const QString step = filter.isEmpty() ? "disable paging" : "read " + filter + " definitions";
        QString reply;
        const bool finished = readCommand(command, reply);
        const auto failed = [&](const QString &why) {
            return "Could not " + step + " (" + why + "). No configuration commands sent.";
        };
        if (reply.contains("--More--", Qt::CaseInsensitive))
            return failed("paged output");
        if (!findCommandErrorLine(command, reply, false).isEmpty())
            return failed("controller rejected the command");
        if (!finished)
            return failed("incomplete response or timeout");
        const auto prompt = parseTowersPrompt(reply);
        if (prompt.node != node.section('/', -1))
            return failed("wrong configuration node");
        pending = pending || prompt.pending;
        if (filter.isEmpty())
            continue;
        // Only take definitions from their own query. An incidental match in
        // another response cannot stand in for a missing inventory.
        const auto rows = normalizeTowersListing(reply).split('\n');
        for (const auto &raw : rows) {
            const auto line = raw.trimmed();
            if (towersDefinitionType(line).contains(filter))
                listing += line + "\n";
        }
    }
    // Before entering configuration mode, a caret can refer to any node.
    // Never save an earlier partial deployment or another admin's pending work here.
    if (pending) {
        const QString command = "show configuration unsaved-nodes";
        QString reply;
        const QString unresolved =
            "Cannot verify pending changes. Review unsaved nodes before retrying. No configuration commands sent.";
        if (!readCommand(command, reply) || !towersPromptMatches(reply, node) ||
            reply.contains("--More--", Qt::CaseInsensitive) ||
            !findCommandErrorLine(command, reply, false).isEmpty())
            return unresolved;
        bool foundNode = false;
        for (auto path : normalizeTowersListing(reply).split('\n')) {
            path = path.trimmed();
            if (!path.startsWith('/'))
                continue;
            if (path.endsWith('/'))
                path.chop(1);
            if (path.contains(' ') || path.contains('\t'))
                return unresolved;
            if (path.compare(node, Qt::CaseInsensitive) == 0)
                return "Wynn Towers has pending changes. Review them before retrying. No configuration commands sent.";
            if (path.startsWith("/md/") || path.startsWith("/mm/"))
                foundNode = true;
        }
        if (!foundNode)
            return unresolved;
    }
    return checkTowersDefinitions(script, listing);
}
