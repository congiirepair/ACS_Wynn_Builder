#pragma once
#include <QStringList>

// ACS_Office is shared and must already exist, even though it has the custom prefix.
inline const QString kOfficeGroup = QStringLiteral("ACS_Office");
inline const QStringList kTowersRoles{"10Mbps-Per-User", "25Mbps-Per-User", "50Mbps-Per-User",
                                      "100Mbps-Per-User"};
enum TowersOperation { NewWlan, LinkWlan, GroupOnly };
// Role names on Stations are case-sensitive. Its existing 10 Mbps role
// uses a lowercase m, unlike the similarly named role on Towers.
inline const QStringList kStationsRoles{"50Mbps-Per-User", "10mbps-Per-User"};
inline const QString towersConfigNode = QStringLiteral("/md/WYNN-ENCORE");
