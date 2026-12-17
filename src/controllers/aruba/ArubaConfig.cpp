#include "controllers/Sites.h"
#include "controllers/Validation.h"
#include "controllers/WlanConfig.h"
#include "controllers/aruba/ArubaConfig.h"
#include "controllers/aruba/Profiles.h"
#include <QRegularExpression>

bool existingTowersDestination(const QString &name) {
    static const QRegularExpression digi(R"(^DigiValet-Villa-RM-[0-9]{3,5}\z)");
    return name == kOfficeGroup || name == "Fairway-Villa-Wireless" || digi.match(name).hasMatch();
}

bool customDestination(const QString &name) {
    static const QRegularExpression acs(R"(^ACS_[A-Za-z0-9][A-Za-z0-9_-]{0,26}\z)");
    return acs.match(name).hasMatch() && name.compare(kOfficeGroup, Qt::CaseInsensitive) != 0 &&
           !name.contains("DigiValet", Qt::CaseInsensitive);
}

bool allowedTowersGroup(const QString &name, const ApGroupData &data) {
    if (customDestination(name))
        return true;
    if (!existingTowersDestination(name))
        return false;
    for (const auto &category : data.towersCategories)
        if (category.second.contains(name))
            return true;
    return false;
}

QString siteDisplayName(int site) {
    switch (site) {
        case WynnEncore:
            return QStringLiteral("Wynn & Encore");
        case Stations:
            return QStringLiteral("Stations Casinos");
        case WynnTowers:
            return QStringLiteral("Wynn Towers");
        default:
            return {};
    }
}

// Two controllers can use the same node path, and different sites can share
// a Conductor. Verify both the target stamps and the actual node commands.
bool matchesArubaTarget(const QString &script, int site, const ApGroupData &data) {
    const auto target = data.target(site);
    if (target.ip.isEmpty() || target.path.isEmpty() || script.startsWith("! ERROR:"))
        return false;

    if (site == WynnTowers && (target.path != towersConfigNode ||
                               !script.contains("\n! CONFIG NODE: " + towersConfigNode + "\n")))
        return false;
    static const QRegularExpression nodeCommand(R"(^(?:cd|change-config-node)\s+(.+)$)",
                                                QRegularExpression::CaseInsensitiveOption);
    bool hasNode = false;
    bool hasController = false;
    bool hasSite = false;
    for (const auto &raw : script.split('\n')) {
        const QString line = raw.trimmed();
        const auto node = nodeCommand.match(line);
        if (node.hasMatch()) {
            if (site == WynnTowers && (hasNode || line != "cd " + towersConfigNode))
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
    const bool needsStamps =
        site == WynnTowers || target.path.compare(data.towers.path, Qt::CaseInsensitive) == 0;
    return hasNode && (!needsStamps || (hasSite && hasController));
}

QString nodeCommandForSite(int site, const QString &path) {
    return (site == Stations ? "change-config-node " : "cd ") + path;
}

QString buildArubaConfig(const QString &ssid, const QString &vlan, const QString &auth, const QString &psk,
                         const QString &role, bool hideSsid, bool splashPage, int siteIdx,
                         const QStringList &groups, const ApGroupData &apData,
                         const QString &internalName) {
    const QString profile = internalName.isEmpty() ? ssid : internalName;
    const auto target = apData.target(siteIdx);
    if (ssid.trimmed().isEmpty() || ssid.toUtf8().size() > 32 || !safeCliValue(ssid) ||
        !safeCliValue(profile) || !safeCliValue(role) || !safeCliValue(target.role) ||
        !validGroupList(groups) || !safeCliValue(target.path))
        return "! ERROR: Check the SSID (1-32 bytes), role and group names. Quotes, backslashes and control characters are not allowed.";
    if (!vlan.isEmpty() && !numberInRange(vlan, 4094))
        return "! ERROR: Enter VLAN 1-4094 or leave it blank.";
    if (siteIdx == WynnTowers) {
        if (target.path != towersConfigNode)
            return "! ERROR: Verify the Towers configuration node.";
        // Towers creation goes through the reviewed form. Only AP groups get an automatic prefix.
        if (internalName != ssid)
            return "! ERROR: Use the SSID as the profile name in the Towers form.";
        for (const auto &g : groups)
            if (!allowedTowersGroup(g, apData))
                return "! ERROR: Towers only supports custom ACS groups and the listed existing groups.";
    }

    if (!splashPage && auth != "Open" && auth != "WPA2-PSK")
        return "! ERROR: Unknown security mode.";
    if (!splashPage && auth == "WPA2-PSK" && !validPassphrase(psk))
        return "! ERROR: Enter 8-63 printable ASCII characters without double quotes or backslashes.";
    if (target.ip.isEmpty() || target.path.isEmpty())
        return "! ERROR: This Aruba site is not configured.";

    const QString htProfile = profile;
    const QString effectiveRole = role.trimmed().isEmpty() ? target.role : role.trimmed();
    if (siteIdx == Stations && !kStationsRoles.contains(effectiveRole))
        return "! ERROR: Select a valid Stations Casinos role.";
    if (siteIdx == WynnTowers && !kTowersRoles.contains(effectiveRole))
        return "! ERROR: Select a valid Wynn Towers role.";
    const QString effectiveAuth = splashPage ? "Open" : auth;

    QStringList config;
    config << "! ==========================================";
    // Bind AP group names to the reviewed site, controller and node.
    config << "! TARGET SITE: " + siteDisplayName(siteIdx);
    config << "! TARGET CONTROLLER: " + target.ip;
    config << "! CONFIG NODE: " + target.path;
    config << "! TARGET SSID: " + ssid;
    if (siteIdx == WynnTowers) {
        config << "! NEW WLAN PROFILE: " + profile
               << "! Confirm the profile name is unused before applying.";
        if (groups.isEmpty())
            config << "! Unassigned WLAN. No AP group will broadcast it.";
    }

    config << "! TARGET AP GROUPS (" + QString::number(groups.size()) + " Total):";
    for (const QString &g : groups)
        config << "!   - " + g;
    config << "! ==========================================\n";

    config << nodeCommandForSite(siteIdx, target.path);
    config << "configure terminal";

    config << "aaa authentication dot1x \"" + profile + "\"" << "!";
    config << "aaa profile \"" + profile + "\"" << "  authentication-dot1x \"" + profile + "\""
           << "  initial-role \"" + effectiveRole + "\"" << "  enforce-dhcp" << "!";

    config << "wlan ht-ssid-profile \"" + htProfile + "\"" << "  no 80mhz-enable"
           << "  no 40mhz-enable" << "!";

    config << "wlan ssid-profile \"" + profile + "\"" << "  essid \"" + ssid + "\"";

    if (hideSsid)
        config << "  hide-ssid";

    if (effectiveAuth == "WPA2-PSK")
        config << "  wpa-passphrase \"" + psk + "\"" << "  opmode wpa2-psk-aes";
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

    config << "wlan virtual-ap \"" + profile + "\"" << "  aaa-profile \"" + profile + "\""
           << "  dot11k-profile \"default\"";

    if (!vlan.isEmpty())
        config << "  vlan " + vlan;

    config << "  forward-mode " + target.forwardMode;

    config << "  band-steering"
           << "  broadcast-filter all"
           << "  ssid-profile \"" + profile + "\"" << "!";

    for (const QString &g : groups) {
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
