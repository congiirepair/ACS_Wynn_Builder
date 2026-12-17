#include "application/ACS_Wynn_Builder.h"
#include "controllers/SiteConfig.h"
#include "controllers/Sites.h"
#include "controllers/aruba/Profiles.h"
#include "controllers/cisco/CiscoConfig.h"
#include <QCoreApplication>

// Existing installations can have a local ap_groups.json predating Towers.
// Use the bundled Towers entry only if the local file omits it entirely.
QJsonObject bundledTowersConfig() {
    QFile defaults(":/defaults/ap_groups.json");
    if (!defaults.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(defaults.readAll()).object()["wynn_towers"].toObject();
}

void loadWynnTowers(const QJsonObject &obj, ApGroupData &data) {
    data.towers = {};
    data.towersCategories.clear();

    const QString ip = obj["controller_ip"].toString().trimmed();
    const QString path = obj["config_path"].toString().trimmed();
    const auto sameTarget = [&](const ArubaTarget &other) {
        return ip.compare(other.ip, Qt::CaseInsensitive) == 0 &&
               path.compare(other.path, Qt::CaseInsensitive) == 0;
    };
    if (!QRegularExpression(R"(^[A-Za-z0-9.:-]+$)").match(ip).hasMatch() || path != towersConfigNode ||
        ip != bundledTowersConfig()["controller_ip"].toString() || sameTarget(data.wynn) ||
        sameTarget(data.stations))
        return;

    const QRegularExpression invalidName(R"(["\r\n])");
    QList<QPair<QString, QStringList>> categories;
    QSet<QString> seen;
    for (const auto &entry : obj["categories"].toArray()) {
        const auto category = entry.toObject();
        const QString title = category["name"].toString().trimmed();
        QStringList groups;
        for (const auto &value : category["groups"].toArray()) {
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
    data.towers = {ip, path, "50Mbps-Per-User", "tunnel"};
}

void ACS_Wynn_Builder::loadApGroupsFromJson() {
    QString configPath = apGroupsConfigPath();
    QFile file(configPath);
    updateConfig.allowedHosts.clear();
    testingUpdateConfig.allowedHosts.clear();

    if (file.exists() && file.open(QIODevice::ReadOnly)) {
        QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
        QJsonObject obj = doc.object();

        auto extractList = [&](const QString &key) {
            QStringList list;
            for (const QJsonValue &val : obj[key].toArray())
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
        for (const QString &fallbackInterface : defaultCiscoInterfaceList()) {
            if (!apData.ciscoInterfaces.contains(fallbackInterface))
                apData.ciscoInterfaces << fallbackInterface;
        }
        apData.ciscoInterfaces.sort();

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
        loadWynnTowers(obj.contains("wynn_towers") ? obj["wynn_towers"].toObject() : bundledTowersConfig(),
                       apData);
        if (obj.contains("updater_enabled"))
            updateConfig.enabled = obj["updater_enabled"].toBool(true);
        if (obj.contains("updater_metadata_url"))
            updateConfig.metadataUrl = QUrl(obj["updater_metadata_url"].toString().trimmed());
        if (obj.contains("updater_package_url"))
            updateConfig.packageUrl = QUrl(obj["updater_package_url"].toString().trimmed());
        if (obj.contains("updater_expected_sha256"))
            updateConfig.expectedSha256 = obj["updater_expected_sha256"].toString().trimmed().toLower();
        if (obj.contains("updater_allowed_hosts")) {
            for (const QJsonValue &val : obj["updater_allowed_hosts"].toArray()) {
                const QString host = val.toString().trimmed().toLower();
                if (!host.isEmpty())
                    updateConfig.allowedHosts << host;
            }
            updateConfig.allowedHosts.removeDuplicates();
        }
        if (obj.contains("testing_updater_enabled"))
            testingUpdateConfig.enabled = obj["testing_updater_enabled"].toBool(false);
        if (obj.contains("testing_updater_metadata_url"))
            testingUpdateConfig.metadataUrl =
                QUrl(obj["testing_updater_metadata_url"].toString().trimmed());
        if (obj.contains("testing_updater_package_url"))
            testingUpdateConfig.packageUrl = QUrl(obj["testing_updater_package_url"].toString().trimmed());
        if (obj.contains("testing_updater_expected_sha256"))
            testingUpdateConfig.expectedSha256 =
                obj["testing_updater_expected_sha256"].toString().trimmed().toLower();
        if (obj.contains("testing_updater_prefer_prerelease"))
            testingUpdateConfig.preferPrerelease = obj["testing_updater_prefer_prerelease"].toBool(true);
        if (obj.contains("testing_updater_allowed_hosts")) {
            for (const QJsonValue &val : obj["testing_updater_allowed_hosts"].toArray()) {
                const QString host = val.toString().trimmed().toLower();
                if (!host.isEmpty())
                    testingUpdateConfig.allowedHosts << host;
            }
            testingUpdateConfig.allowedHosts.removeDuplicates();
        }

        file.close();
    } else {
        // Fallback defaults (same as before, but stored in apData).
        apData.wynnLegacy = {
            "Alsace",         "Chambertin",     "Lafite_1|2|3",     "Lafite_4|7|9",
            "Lafite_5|Stage", "Lafite_6|8",     "Lafite_GreenRoom", "Lafite_Latour|Hallways",
            "Lafleur",        "Latache",        "Latour_1|4",       "Latour_2|Stage",
            "Latour_3",       "Latour_5|6|7",   "Latour_GreenRoom", "Margaux",
            "Montrachet",     "Mouton",         "Palmer",           "Petrus",
            "Registration_1", "Registration_2", "Registration_3",   "Registration_4",
            "St_Julian",      "St_Pierre",      "Sunset_Terrace",   "Wing-Lei"};
        apData.encoreMain = {"Bach",           "Beethoven",      "Brahms",
                             "Chopin",         "Debussy",        "Encore_B_1|2|3",
                             "Encore_B_4|5|6", "Encore_B_7|5|8", "Encore_Ballroom_Hallway",
                             "Handel",         "Mozart",         "Puccini",
                             "Ravel",          "Registration_5", "Registration_6",
                             "Schubert",       "Strauss",        "Vivaldi"};
        apData.wynnExpansion = {"Avignon",
                                "Avize",
                                "Bandol",
                                "Bollinger",
                                "Castillon",
                                "Convention_Lounge",
                                "Cristal_1|3",
                                "Cristal_2|4",
                                "Cristal_5|7",
                                "Cristal_6|8",
                                "Cristal_GreenRoom",
                                "Cristal_Hallway",
                                "Cristal_Terrace",
                                "Epernay",
                                "Fleurie",
                                "Hermitage",
                                "Krug",
                                "Meursault",
                                "Moet",
                                "Mumm",
                                "Musigny",
                                "New_Wynn_BOH",
                                "Pavillion/Garden",
                                "Pomerol",
                                "Registration_Desk_A",
                                "Registration_Desk_B",
                                "Reims",
                                "Roederer",
                                "Rotunda_Down",
                                "Rotunda_Up",
                                "Ruinart"};
        apData.wynnMisc = {"ACS-Office-TestAPs",
                           "B10AP",
                           "C4",
                           "Catering_Office",
                           "Delilah",
                           "EncoreBusinessCenter",
                           "Graton-Convention",
                           "NoAuthApGroup",
                           "WYNN|ENCORE-THEATRE",
                           "WYNN|ENCORE-THEATRE|LOBBY",
                           "WynnBusinessCenter",
                           "XS_Nightclub",
                           "default"};
        apData.redRock = {"ACS-RR-Office",         "RR-Charleston_Ballroom", "RR-Pavilion_Ballroom",
                          "RR-RedRock_Ballroom",   "RR-Registration Area",   "RR-Strip_Canyon_View",
                          "RR-Summerlin_Ballroom", "RR-Tbones_Crimson",      "RR_Veranda_Rooms"};
        apData.gvr = {"ACS_GVR_Office",        "GVR-8200Suite",     "GVR-Boardroom",       "GVR-Cielos",
                      "GVR-Conv-Libraryrooms", "GVR-Convention",    "GVR-DelRoomsandLuna", "GVR-ElViento",
                      "GVR-EstanciaBallroom",  "GVR-GrandBallroom", "GVR-GVR PRECON",      "GVR-LaCascada",
                      "GVR-LaSirena",          "GVR-Tech-Office"};
        apData.durango = {"DUR-Agave-BR-A", "DUR-Agave-BR-B", "DUR-Agave-BR-C",   "DUR-Agave-BR-D",
                          "DUR-Agave-BR-E", "DUR-Agave-BR-F", "DUR-Boardroom",    "DUR-Cactus",
                          "DUR-Lantana-A",  "DUR-Lantana-B",  "DUR-Pre-Function", "DUR-Sauguaro",
                          "DURANGO|ACS"};
        apData.stationsMisc = {".Boulder-Convention",
                               ".FiestaHenderson-Convention",
                               ".Palace-Convention",
                               ".SantaFe-Convention",
                               ".Sunset-Convention",
                               ".Texas-Convention",
                               "default"};
        apData.ciscoInterfaces = defaultCiscoInterfaceList();
        updateConfig.enabled = true;
        updateConfig.metadataUrl =
            QUrl("https://api.github.com/repos/congiirepair/ACS_Wynn_Builder/releases/latest");
        updateConfig.packageUrl = QUrl(
            "https://github.com/congiirepair/ACS_Wynn_Builder/releases/latest/download/ACS_Wynn_Builder_Update.zip");
        updateConfig.expectedSha256 = "f6bc900c1c0fe7f65d41da0e1c4ef52d3142b95cc652fd0c36574647915584de";
        updateConfig.allowedHosts = {"api.github.com",
                                     "gist.githubusercontent.com",
                                     "github.com",
                                     "githubusercontent.com",
                                     "objects.githubusercontent.com",
                                     "release-assets.githubusercontent.com"};
        testingUpdateConfig.enabled = true;
        testingUpdateConfig.metadataUrl =
            QUrl("https://api.github.com/repos/congiirepair/ACS_Wynn_Builder/releases");
        testingUpdateConfig.packageUrl = QUrl(
            "https://github.com/congiirepair/ACS_Wynn_Builder/releases/download/testing/ACS_Wynn_Builder_Update.zip");
        testingUpdateConfig.expectedSha256.clear();
        testingUpdateConfig.allowedHosts = updateConfig.allowedHosts;
        testingUpdateConfig.preferPrerelease = true;

        // Write defaults out to JSON so future launches load from file,
        // including the new IP/path fields.
        QJsonObject obj;
        auto toArray = [](const QStringList &list) {
            QJsonArray arr;
            for (const auto &s : list)
                arr.append(s);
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
        for (const QString &host : updateConfig.allowedHosts)
            updateHosts.append(host);
        obj["updater_allowed_hosts"] = updateHosts;
        QJsonArray testingUpdateHosts;
        for (const QString &host : testingUpdateConfig.allowedHosts)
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
        return userConfigPath;
    }

    return appDirPath;
}
