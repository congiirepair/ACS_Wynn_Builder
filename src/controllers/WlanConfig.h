#pragma once
#include "controllers/Sites.h"

QString buildArubaConfig(const QString &ssid, const QString &vlan, const QString &auth, const QString &psk,
                         const QString &role, bool hideSsid, bool splashPage, int siteIdx,
                         const QStringList &groups, const ApGroupData &apData,
                         const QString &internalName = QString());

enum class CiscoWlanSecurity { Wpa2Psk, Open, SplashPage };

QString buildCiscoWlanConfig(const QString &ssid, const QString &vlan, const QString &psk,
                             const QString &wlanId, const QString &companyName, const QString &removalDate,
                             const QString &maxClients, CiscoWlanSecurity security,
                             const QStringList &groups);
