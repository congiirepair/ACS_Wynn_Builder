#pragma once
#include "SuiteWorkflow.h"
#include <QRegularExpression>

namespace Rooms {

// This installation has one Towers group with managed devices directly below it.
// Match all enrolled devices to the switch inventory. Never use an unparsed node
// path in a controller command, or treat a missing branch as an empty branch.
inline QMap<QString, QString> towersDevices(const QString &hierarchy, const QString &switches) {
    static const QRegularExpression group(R"(^/md/WYNN-ENCORE\s+Group$)");
    static const QRegularExpression device(
        R"(^(/md/WYNN-ENCORE/(?:[0-9a-fA-F]{2}:){5}[0-9a-fA-F]{2})\s+Device\s+([A-Za-z0-9_.-]+)$)");
    static const QRegularExpression row(R"(^\S+\s+\S+\s+(\S+)\s+\S+\s+(MD|conductor)\s+\S+\s+\S+\s+(\S+))",
                                        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression total(R"(^Total Switches:\s*(\d+)$)");
    QMap<QString, QString> paths;
    bool seenGroup = false;
    for (auto line : hierarchy.split('\n')) {
        line = line.trimmed();
        if (!line.startsWith("/md/WYNN-ENCORE", Qt::CaseInsensitive))
            continue;
        if (group.match(line).hasMatch() && !seenGroup) {
            seenGroup = true;
            continue;
        }
        const auto m = device.match(line);
        const auto name = m.captured(2).toLower();
        if (!m.hasMatch() || paths.contains(name) ||
            QStringList(paths.values()).contains(m.captured(1), Qt::CaseInsensitive))
            return {};
        paths.insert(name, m.captured(1));
    }
    if (!seenGroup || paths.isEmpty())
        return {};
    int count = -1, conductors = 0;
    QSet<QString> seen;
    for (auto line : switches.split('\n')) {
        line = line.trimmed();
        const auto footer = total.match(line);
        if (footer.hasMatch()) {
            if (count != -1)
                return {};
            count = footer.captured(1).toInt();
        }
        const auto m = row.match(line);
        if (!m.hasMatch())
            continue;
        if (count != -1 || m.captured(3).compare("up", Qt::CaseInsensitive) != 0)
            return {};
        if (m.captured(2).compare("MD", Qt::CaseInsensitive) != 0) {
            ++conductors;
            continue;
        }
        const auto name = m.captured(1).toLower();
        if (!paths.contains(name) || seen.contains(name))
            return {};
        seen.insert(name);
    }
    if (conductors != 1 || count != seen.size() + conductors || seen.size() != paths.size())
        return {};
    return paths;
}

// Inspect lines in memory as the CLI responds. Only expected names, counts and
// block context survive. An unknown use of a protected name blocks the order.
class CleanupAudit {
    QString group, device;
    QSet<QString> profiles;
    QMap<QString, QSet<QString>> remaining;
    QString block, owner;
    QByteArray pending;
    bool identified = false, localGroup = false;
    QRegularExpression names;

    bool inspect(QString raw) {
        static const QRegularExpression ansi(R"(\x1B\[[0-9;?]*[A-Za-z])");
        static const QRegularExpression bad(
            R"(^(?:%|error\b|access denied|permission denied|invalid input|authorization failed|warning\b|incomplete command|failed\b))",
            QRegularExpression::CaseInsensitiveOption);
        static const QRegularExpression entry(
            R"rx(^([a-z0-9-]+(?: (?:virtual-ap|ssid-profile|ht-ssid-profile|profile|authentication dot1x))?)\s+(?:"([^"]+)"|([A-Za-z0-9_.:-]+))$)rx");
        raw.remove(ansi);
        const auto text = raw.trimmed();
        if (text.isEmpty())
            return true;
        if (bad.match(text).hasMatch() || text.contains(QChar::ReplacementCharacter) ||
            text.contains("--More--", Qt::CaseInsensitive) || text.contains('\b'))
            return false;
        const bool header = !raw.front().isSpace() || text == "!";
        const auto m = entry.match(text);
        const QString key = m.captured(1), name = m.captured(2).isEmpty() ? m.captured(3) : m.captured(2);
        if (header) {
            block = key;
            owner = name;
        }
        if (!device.isEmpty() && header && key == "hostname") {
            if (identified || name.compare(device, Qt::CaseInsensitive) != 0)
                return false;
            identified = true;
        }
        if (!names.match(text).hasMatch())
            return true;
        if (!device.isEmpty() || !m.hasMatch())
            return false;
        if (header && key == "ap-group" && name == group && !localGroup) {
            localGroup = true;
            return true;
        }
        if (!profiles.contains(name))
            return false;
        if (header)
            return remaining[name].remove(key);
        if (block == "ap-group" && owner == group && key == "virtual-ap")
            return remaining[name].remove(key);
        return owner == name && remaining[name].remove(block + "/" + key);
    }

public:
    CleanupAudit(const QString &groupName, const QSet<QString> &customer, const QString &child = {})
        : group(groupName), device(child), profiles(customer) {
        QStringList escaped{QRegularExpression::escape(group)};
        for (const auto &p : profiles) {
            escaped << QRegularExpression::escape(p);
            remaining[p] = {"wlan virtual-ap",
                            "aaa profile",
                            "aaa authentication dot1x",
                            "wlan ssid-profile",
                            "wlan ht-ssid-profile",
                            "virtual-ap",
                            "wlan virtual-ap/aaa-profile",
                            "wlan virtual-ap/ssid-profile",
                            "wlan ssid-profile/essid",
                            "wlan ssid-profile/ht-ssid-profile",
                            "aaa profile/authentication-dot1x"};
        }
        names = QRegularExpression("(?<![A-Za-z0-9_.-])(?:" + escaped.join("|") + ")(?![A-Za-z0-9_.-])",
                                   QRegularExpression::CaseInsensitiveOption);
    }
    bool consume(QByteArray part) {
        if (!names.isValid())
            return false;
        pending += part.replace('\r', '\n');
        qsizetype pos = 0;
        for (;;) {
            auto end = pending.indexOf('\n', pos);
            if (end < 0)
                break;
            if (!inspect(QString::fromUtf8(pending.mid(pos, end - pos))))
                return false;
            pos = end + 1;
        }
        pending.remove(0, pos);
        return pending.size() < 65536;
    }
    bool complete() const {
        if (!device.isEmpty())
            return identified;
        for (const auto &missing : remaining)
            if (!missing.isEmpty())
                return false;
        return localGroup;
    }
};
}
