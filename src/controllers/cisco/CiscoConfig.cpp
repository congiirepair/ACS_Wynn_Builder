#include <QString>
static QString resolveCiscoInterfaceName(const QString &selection);
#include "controllers/Validation.h"
#include "controllers/WlanConfig.h"
#include "controllers/cisco/CiscoConfig.h"
#include <QRegularExpression>
#include <QDate>

QString buildCiscoWlanConfig(const QString &ssid, const QString &vlan, const QString &psk,
                             const QString &wlanId, const QString &companyName, const QString &removalDate,
                             const QString &maxClients, CiscoWlanSecurity security,
                             const QStringList &groups) {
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

    if (!numberInRange(wlanId.trimmed(), 512) || !numberInRange(maxClients.trimmed(), 5000))
        return "! ERROR: WLAN ID must be 1-512 and max clients 1-5000.";
    const auto date = QDate::fromString(removalDate.trimmed(), "MM/dd/yyyy");
    if (!date.isValid() || date < QDate::currentDate())
        return "! ERROR: Enter a valid removal date today or later (MM/DD/YYYY).";
    if (!validGroupList(groups) || !safeCliValue(ssid) || ssid.toUtf8().size() > 32 ||
        !safeCliValue(companyName) || !safeCliValue(vlan) ||
        (security == CiscoWlanSecurity::Wpa2Psk && !validPassphrase(psk)))
        return "! ERROR: Check SSID length, passphrase and command characters.";
    if (!QRegularExpression(R"(^[A-Za-z0-9_.:-]+\z)").match(resolveCiscoInterfaceName(vlan)).hasMatch() ||
        (vlan.trimmed().contains(QRegularExpression("^[0-9]+$")) && !numberInRange(vlan.trimmed(), 4094)))
        return "! ERROR: Select a valid interface or enter VLAN 1-4094.";
    const QString trimmedWlanId = wlanId.trimmed();
    const QString profileLabel = companyName.trimmed() + " " + removalDate.trimmed();
    const QString interfaceName = resolveCiscoInterfaceName(vlan);

    QStringList config;
    config << "! ==========================================";
    config << "! CISCO WYNN WLAN TEMPLATE";
    config << "! Review the company/date label, interface/VLAN, and selected AP groups before deployment.";
    config << "! TARGET AP GROUPS (" + QString::number(groups.size()) + " Total):";
    for (const QString &group : groups)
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
    config << "config wlan override-rate-limit " + trimmedWlanId +
                  " average-data-rate per-client downstream 51000";
    config << "config wlan override-rate-limit " + trimmedWlanId +
                  " average-data-rate per-client upstream 51000";
    config << "config wlan override-rate-limit " + trimmedWlanId +
                  " average-realtime-rate per-client downstream 51000";
    config << "config wlan override-rate-limit " + trimmedWlanId +
                  " average-realtime-rate per-client upstream 51000";
    config << "config wlan override-rate-limit " + trimmedWlanId +
                  " burst-data-rate per-client downstream 52000";
    config << "config wlan override-rate-limit " + trimmedWlanId +
                  " burst-data-rate per-client upstream 52000";
    config << "config wlan override-rate-limit " + trimmedWlanId +
                  " burst-realtime-rate per-client downstream 52000";
    config << "config wlan override-rate-limit " + trimmedWlanId +
                  " burst-realtime-rate per-client upstream 52000";
    config << "config wlan enable " + trimmedWlanId;
    config << "save config";
    config << "y";

    for (const QString &group : groups)
        config << "config wlan apgroup interface-mapping add " + group + " " + trimmedWlanId + " \"" +
                      interfaceName + "\"";

    config << "save config";
    config << "y";

    return config.join("\n");
}

QStringList defaultCiscoInterfaceList() {
    return {"wynn-acs-1",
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
            "encore_wired"};
}

static QString resolveCiscoInterfaceName(const QString &selection) {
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

QString formatCiscoInterfaceLabel(const QString &interfaceName) {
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
    return {"C4",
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
            "XS Encore Beachclub"};
}
