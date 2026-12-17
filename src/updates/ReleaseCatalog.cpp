#include "application/ACS_Wynn_Builder.h"
#include "updates/Version.h"
#include <QDateTime>
#include <QDialogButtonBox>
#include <algorithm>

bool ACS_Wynn_Builder::isTrustedUpdateUrl(const UpdateSecurityConfig &config, const QUrl &url,
                                          const QStringList &extraAllowedHosts) const {
    if (!config.enabled || !url.isValid())
        return false;

    if (url.scheme().compare("https", Qt::CaseInsensitive) != 0)
        return false;

    const QString host = url.host().trimmed().toLower();
    if (host.isEmpty())
        return false;

    QStringList allowedHosts = config.allowedHosts;
    allowedHosts << extraAllowedHosts;
    if (config.metadataUrl.isValid())
        allowedHosts << config.metadataUrl.host().trimmed().toLower();
    if (config.packageUrl.isValid())
        allowedHosts << config.packageUrl.host().trimmed().toLower();

    allowedHosts.removeAll(QString());
    allowedHosts.removeDuplicates();

    for (const QString &allowedHost : allowedHosts) {
        if (allowedHost.isEmpty())
            continue;

        if (host == allowedHost || host.endsWith("." + allowedHost))
            return true;
    }

    return false;
}

bool ACS_Wynn_Builder::resolveUpdateMetadata(const UpdateSecurityConfig &config,
                                             const QByteArray &metadataBytes, QString *latestVersion,
                                             QUrl *packageUrl, QString *expectedSha256,
                                             QStringList *allowedHosts) const {
    if (!latestVersion || !packageUrl || !expectedSha256 || !allowedHosts)
        return false;

    *latestVersion = QString::fromUtf8(metadataBytes).trimmed();
    *packageUrl = config.packageUrl;
    *expectedSha256 = config.expectedSha256.trimmed().toLower();
    expectedSha256->remove(QRegularExpression("\\s+"));
    *allowedHosts = config.allowedHosts;

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(metadataBytes, &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        *latestVersion = normalizeVersionLabel(*latestVersion);
        return !latestVersion->isEmpty();
    }

    QJsonObject obj;
    if (!selectGithubReleaseObject(document, config.preferPrerelease, &obj))
        return false;

    return resolveUpdateMetadataFromObject(config, obj, latestVersion, packageUrl, expectedSha256,
                                           allowedHosts);
}

bool ACS_Wynn_Builder::resolveUpdateMetadataFromObject(const UpdateSecurityConfig &config,
                                                       const QJsonObject &obj, QString *latestVersion,
                                                       QUrl *packageUrl, QString *expectedSha256,
                                                       QStringList *allowedHosts) const {
    if (!latestVersion || !packageUrl || !expectedSha256 || !allowedHosts)
        return false;

    auto pullString = [&](const char *key) {
        return obj.value(QLatin1String(key)).toString().trimmed();
    };

    QString version = pullString("version");
    if (version.isEmpty())
        version = pullString("latest_version");
    if (version.isEmpty())
        version = pullString("tag_name");
    version = normalizeVersionLabel(version);
    if (!version.isEmpty())
        *latestVersion = version;

    QString checksum = pullString("sha256");
    if (checksum.isEmpty())
        checksum = pullString("package_sha256");
    if (checksum.isEmpty())
        checksum = pullString("updater_expected_sha256");
    checksum.remove(QRegularExpression("\\s+"));

    QString packageUrlString = pullString("package_url");
    if (packageUrlString.isEmpty())
        packageUrlString = pullString("download_url");
    if (packageUrlString.isEmpty())
        packageUrlString = pullString("browser_download_url");

    if (packageUrlString.isEmpty()) {
        QString configuredAssetName;
        if (config.packageUrl.isValid())
            configuredAssetName = QFileInfo(config.packageUrl.path()).fileName().trimmed();

        const QJsonArray assets = obj.value("assets").toArray();
        for (const QJsonValue &assetValue : assets) {
            const QJsonObject asset = assetValue.toObject();
            const QString assetName = asset.value("name").toString().trimmed();
            const QString assetUrl = asset.value("browser_download_url").toString().trimmed();
            QString assetDigest = asset.value("digest").toString().trimmed();
            if (assetUrl.isEmpty())
                continue;

            if (assetDigest.startsWith("sha256:", Qt::CaseInsensitive))
                assetDigest = assetDigest.mid(QString("sha256:").size());
            assetDigest.remove(QRegularExpression("\\s+"));

            const bool exactAssetMatch =
                !configuredAssetName.isEmpty() &&
                QString::compare(assetName, configuredAssetName, Qt::CaseInsensitive) == 0;
            const bool usableFallbackAsset = assetName.endsWith(".zip", Qt::CaseInsensitive) ||
                                             assetName.endsWith(".exe", Qt::CaseInsensitive) ||
                                             assets.size() == 1;

            if (!exactAssetMatch && !usableFallbackAsset)
                continue;

            packageUrlString = assetUrl;
            if (checksum.isEmpty() && assetDigest.size() == 64)
                checksum = assetDigest.toLower();
            if (exactAssetMatch)
                break;
        }
    }

    if (!packageUrlString.isEmpty())
        *packageUrl = QUrl(packageUrlString);

    if (checksum.isEmpty()) {
        QString digest = pullString("digest");
        if (digest.startsWith("sha256:", Qt::CaseInsensitive))
            digest = digest.mid(QString("sha256:").size());
        digest.remove(QRegularExpression("\\s+"));
        if (digest.size() == 64)
            checksum = digest.toLower();
    }

    if (!checksum.isEmpty())
        *expectedSha256 = checksum.toLower();

    const QJsonArray hosts = obj.value("allowed_hosts").toArray();
    for (const QJsonValue &hostValue : hosts) {
        const QString host = hostValue.toString().trimmed().toLower();
        if (!host.isEmpty())
            allowedHosts->append(host);
    }
    if (obj.contains("assets")) {
        allowedHosts->append("api.github.com");
        allowedHosts->append("github.com");
        allowedHosts->append("githubusercontent.com");
        allowedHosts->append("objects.githubusercontent.com");
        allowedHosts->append("release-assets.githubusercontent.com");
    }
    allowedHosts->removeDuplicates();

    return !latestVersion->isEmpty();
}

QUrl ACS_Wynn_Builder::githubReleasesMetadataUrl() const {
    if (testingUpdateConfig.enabled && testingUpdateConfig.metadataUrl.isValid() &&
        isTrustedUpdateUrl(testingUpdateConfig, testingUpdateConfig.metadataUrl)) {
        return testingUpdateConfig.metadataUrl;
    }

    auto deriveFromPackageUrl = [&](const UpdateSecurityConfig &config) -> QUrl {
        static const QRegularExpression githubDownloadPattern(
            "^/([^/]+)/([^/]+)/releases/download/([^/]+)/([^/]+)$");
        const QRegularExpressionMatch match = githubDownloadPattern.match(config.packageUrl.path());
        if (!match.hasMatch())
            return QUrl();

        const QString owner = match.captured(1).trimmed();
        const QString repo = match.captured(2).trimmed();
        if (owner.isEmpty() || repo.isEmpty())
            return QUrl();

        return QUrl(QString("https://api.github.com/repos/%1/%2/releases").arg(owner, repo));
    };

    const QUrl stableUrl = deriveFromPackageUrl(updateConfig);
    if (stableUrl.isValid() && isTrustedUpdateUrl(updateConfig, stableUrl))
        return stableUrl;

    const QUrl testingUrl = deriveFromPackageUrl(testingUpdateConfig);
    if (testingUrl.isValid() && isTrustedUpdateUrl(testingUpdateConfig, testingUrl))
        return testingUrl;

    return QUrl();
}

QList<UpdateReleaseOption> ACS_Wynn_Builder::buildReleaseOptions(const QByteArray &metadataBytes) const {
    QList<UpdateReleaseOption> releases;

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(metadataBytes, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isArray())
        return releases;

    const QJsonArray releaseArray = document.array();
    QString latestStableVersion;

    for (const QJsonValue &releaseValue : releaseArray) {
        if (!releaseValue.isObject())
            continue;

        const QJsonObject releaseObject = releaseValue.toObject();
        if (releaseObject.value("draft").toBool(false))
            continue;

        const bool isTesting = releaseObject.value("prerelease").toBool(false);
        const UpdateSecurityConfig &config = isTesting ? testingUpdateConfig : updateConfig;
        QString version;
        QUrl packageUrl;
        QString expectedSha256;
        QStringList allowedHosts;
        if (!resolveUpdateMetadataFromObject(config, releaseObject, &version, &packageUrl, &expectedSha256,
                                             &allowedHosts))
            continue;
        if (version.isEmpty() || !isTrustedUpdateUrl(config, packageUrl, allowedHosts) ||
            expectedSha256.size() != 64)
            continue;

        if (!isTesting &&
            (latestStableVersion.isEmpty() || compareVersionStrings(version, latestStableVersion) > 0))
            latestStableVersion = version;

        UpdateReleaseOption option;
        option.version = version;
        option.packageUrl = packageUrl;
        option.expectedSha256 = expectedSha256;
        option.allowedHosts = allowedHosts;
        option.isTesting = isTesting;
        option.channelLabel = isTesting ? "testing" : "stable";

        const QString publishedAt = releaseObject.value("published_at").toString().trimmed();
        const QDateTime publishedDate = QDateTime::fromString(publishedAt, Qt::ISODate);
        option.publishedLabel = publishedDate.isValid()
                                    ? publishedDate.toLocalTime().date().toString("MMM d, yyyy")
                                    : QString();

        releases.append(option);
    }

    for (UpdateReleaseOption &option : releases) {
        if (!option.isTesting && option.version == latestStableVersion) {
            option.isLatestStable = true;
            option.channelLabel = "latest stable";
        }
    }

    std::sort(releases.begin(), releases.end(),
              [&](const UpdateReleaseOption &left, const UpdateReleaseOption &right) {
                  if (left.isLatestStable != right.isLatestStable)
                      return left.isLatestStable;
                  if (left.isTesting != right.isTesting)
                      return !left.isTesting;

                  const int versionCompare = compareVersionStrings(left.version, right.version);
                  if (versionCompare != 0)
                      return versionCompare > 0;

                  return QString::compare(left.publishedLabel, right.publishedLabel, Qt::CaseInsensitive) >
                         0;
              });

    if (releases.size() > 10) {
        // The sorted list is partitioned: non-testing entries first (latest stable at
        // the top), then testing entries. A plain truncation to 10 would hide every
        // prerelease as soon as 10 or more stable releases exist, so reserve up to two
        // of the ten slots for the newest testing builds.
        int stableCount = 0;
        while (stableCount < releases.size() && !releases.at(stableCount).isTesting)
            ++stableCount;

        const int testingCount = releases.size() - stableCount;
        const int reservedTestingSlots = qMin(2, testingCount);
        const int stableTake = qMin(stableCount, 10 - reservedTestingSlots);
        const int testingTake = qMin(testingCount, 10 - stableTake);

        QList<UpdateReleaseOption> trimmed;
        trimmed.reserve(stableTake + testingTake);
        for (int i = 0; i < stableTake; ++i)
            trimmed.append(releases.at(i));
        for (int i = 0; i < testingTake; ++i)
            trimmed.append(releases.at(stableCount + i));

        releases = trimmed;
    }

    return releases;
}

bool ACS_Wynn_Builder::promptForReleaseSelection(const QList<UpdateReleaseOption> &releases,
                                                 const QString &installedVersion,
                                                 bool preferTestingChannel) {
    if (releases.isEmpty())
        return false;

    QDialog dialog(this);
    dialog.setWindowTitle("Available Updates");
    dialog.setModal(true);
    dialog.resize(720, 430);

    QVBoxLayout *layout = new QVBoxLayout(&dialog);
    QLabel *summaryLabel = new QLabel(
        QString(
            "Installed version: %1\nChoose a build to install. Showing the 10 most recent GitHub releases, with latest stable and testing clearly labeled.")
            .arg(installedVersion),
        &dialog);
    summaryLabel->setWordWrap(true);
    layout->addWidget(summaryLabel);

    QTreeWidget *releaseTree = new QTreeWidget(&dialog);
    releaseTree->setColumnCount(3);
    releaseTree->setHeaderLabels(QStringList() << "Version" << "Channel" << "Published");
    releaseTree->setRootIsDecorated(false);
    releaseTree->setAlternatingRowColors(true);
    releaseTree->setUniformRowHeights(true);

    int preferredRow = -1;
    for (int i = 0; i < releases.size(); ++i) {
        const UpdateReleaseOption &option = releases[i];
        QTreeWidgetItem *item = new QTreeWidgetItem(releaseTree);
        item->setText(0, option.version);
        item->setText(1, option.channelLabel);
        item->setText(2, option.publishedLabel);
        item->setData(0, Qt::UserRole, i);
        if (option.version == installedVersion)
            item->setText(1, option.channelLabel + " (installed)");
        if (preferredRow < 0) {
            const bool preferredMatch = preferTestingChannel ? option.isTesting : option.isLatestStable;
            if (preferredMatch)
                preferredRow = i;
        }
    }

    releaseTree->resizeColumnToContents(0);
    releaseTree->resizeColumnToContents(1);
    if (preferredRow < 0)
        preferredRow = 0;
    if (QTreeWidgetItem *initialItem = releaseTree->topLevelItem(preferredRow))
        releaseTree->setCurrentItem(initialItem);
    layout->addWidget(releaseTree);

    QDialogButtonBox *buttonBox =
        new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    buttonBox->button(QDialogButtonBox::Ok)->setText("Install Selected");
    connect(buttonBox, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttonBox, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(releaseTree, &QTreeWidget::itemDoubleClicked, &dialog, [&dialog](QTreeWidgetItem *, int) {
        dialog.accept();
    });
    layout->addWidget(buttonBox);

    if (dialog.exec() != QDialog::Accepted || !releaseTree->currentItem())
        return false;

    const int selectedIndex = releaseTree->currentItem()->data(0, Qt::UserRole).toInt();
    if (selectedIndex < 0 || selectedIndex >= releases.size())
        return false;

    const UpdateReleaseOption &selected = releases[selectedIndex];
    resolvedUpdateVersion = selected.version;
    resolvedUpdatePackageUrl = selected.packageUrl;
    resolvedUpdateSha256 = selected.expectedSha256;
    resolvedUpdateAllowedHosts = selected.allowedHosts;
    resolvedUpdateChannelLabel = selected.channelLabel;
    resolvedUpdateIsTesting = selected.isTesting;

    startUpdateDownload(resolvedUpdatePackageUrl);
    return true;
}
