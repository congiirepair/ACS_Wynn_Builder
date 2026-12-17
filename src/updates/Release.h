#pragma once
#include <QStringList>
#include <QUrl>

struct UpdateSecurityConfig {
    bool enabled = false;
    QUrl metadataUrl;
    QUrl packageUrl;
    QString expectedSha256;
    QStringList allowedHosts;
    bool preferPrerelease = false;
};

struct UpdateReleaseOption {
    QString version;
    QUrl packageUrl;
    QString expectedSha256;
    QStringList allowedHosts;
    QString channelLabel;
    QString publishedLabel;
    bool isTesting = false;
    bool isLatestStable = false;
};
