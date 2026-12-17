#include "application/ACS_Wynn_Builder.h"
#include "updates/UpdateDefaults.h"
#include "updates/Version.h"
#include <QCoreApplication>
#include <QMessageBox>
#include <QCryptographicHash>

void ACS_Wynn_Builder::openUpdateMenu() {
    checkForUpdates(true, false);
}

QString ACS_Wynn_Builder::installedVersionLabel() const {
    const QString fallbackVersion = CURRENT_VERSION.trimmed();
    const QString versionPath = QDir(QCoreApplication::applicationDirPath()).filePath("version.txt");
    QFile versionFile(versionPath);
    if (!versionFile.exists() || !versionFile.open(QIODevice::ReadOnly | QIODevice::Text))
        return fallbackVersion;

    const QString rawVersion = QString::fromUtf8(versionFile.readAll()).trimmed();
    versionFile.close();
    if (rawVersion.isEmpty())
        return fallbackVersion;

    const QString normalizedVersion = normalizeVersionLabel(rawVersion);
    const QRegularExpression versionPattern(R"(^\d+(?:\.\d+){1,3}(?:-[A-Za-z0-9.-]+)?$)");
    if (!versionPattern.match(normalizedVersion).hasMatch())
        return fallbackVersion;

    return normalizedVersion;
}

void ACS_Wynn_Builder::cleanupUpdateArtifacts() {
    if (downloadReply) {
        downloadReply->deleteLater();
        downloadReply = nullptr;
    }

    if (downloadFile) {
        if (downloadFile->isOpen())
            downloadFile->close();
        delete downloadFile;
        downloadFile = nullptr;
    }
}

void ACS_Wynn_Builder::checkForUpdates(bool interactive, bool testingChannel, bool autoInstall) {
#ifdef ACS_QA_BUILD
    return;
#endif
    UpdateSecurityConfig &selectedConfig = testingChannel ? testingUpdateConfig : updateConfig;
    QPushButton *selectedButton = btnUpdateApp;
    const QString channelLabel = testingChannel ? "testing build" : "latest release";
    const bool showReleaseChooser = interactive;
    const QUrl metadataUrl = showReleaseChooser ? githubReleasesMetadataUrl() : selectedConfig.metadataUrl;

    // Concurrent installs would overwrite the same staging files.
    if (autoInstall && quietUpdateInstall)
        return;

    if (selectedButton)
        selectedButton->setEnabled(false);

    if (!selectedConfig.enabled) {
        if (selectedButton)
            selectedButton->setEnabled(true);
        if (interactive) {
            QMessageBox::information(
                this, "Updater Disabled",
                QString("The GitHub %1 updater is currently disabled in configuration.").arg(channelLabel));
        }
        return;
    }

    if (!metadataUrl.isValid() || !isTrustedUpdateUrl(selectedConfig, metadataUrl)) {
        if (selectedButton)
            selectedButton->setEnabled(true);
        if (interactive) {
            QMessageBox::warning(
                this, "Updater Configuration Error",
                QString("The %1 metadata URL is missing, not HTTPS, or not on the trusted host list.")
                    .arg(showReleaseChooser ? "release list" : channelLabel));
        } else {
            qWarning() << "Updater disabled:" << (showReleaseChooser ? "release list" : channelLabel)
                       << "metadata URL is missing, non-HTTPS, or not allow-listed.";
        }
        return;
    }

    if (interactive)
        this->statusBar()->showMessage(
            showReleaseChooser ? "Loading available GitHub builds..."
                               : (testingChannel ? "Checking GitHub for the latest testing build..."
                                                 : "Checking GitHub for the latest release..."),
            4000);

    QNetworkRequest request(metadataUrl);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setAttribute(QNetworkRequest::User,
                         testingChannel ? kUpdateChannelTesting : kUpdateChannelStable);
    request.setAttribute(QNetworkRequest::UserMax, interactive);
    request.setAttribute(static_cast<QNetworkRequest::Attribute>(QNetworkRequest::User + 1),
                         showReleaseChooser);
    request.setAttribute(static_cast<QNetworkRequest::Attribute>(QNetworkRequest::User + 2), autoInstall);
    request.setHeader(QNetworkRequest::UserAgentHeader, "ACS Tool Updater");
    request.setTransferTimeout(kUpdateMetadataTransferTimeoutMs);
    versionCheckManager->get(request);
}

void ACS_Wynn_Builder::onVersionCheckComplete(QNetworkReply *reply) {
    const bool testingChannel =
        reply->request().attribute(QNetworkRequest::User).toInt() == kUpdateChannelTesting;
    const bool interactive = reply->request().attribute(QNetworkRequest::UserMax).toBool();
    const bool showReleaseChooser =
        reply->request()
            .attribute(static_cast<QNetworkRequest::Attribute>(QNetworkRequest::User + 1))
            .toBool();
    const bool autoInstall =
        reply->request()
            .attribute(static_cast<QNetworkRequest::Attribute>(QNetworkRequest::User + 2))
            .toBool();
    UpdateSecurityConfig &selectedConfig = testingChannel ? testingUpdateConfig : updateConfig;
    QPushButton *selectedButton = btnUpdateApp;

    if (selectedButton)
        selectedButton->setEnabled(true);

    if (reply->error() != QNetworkReply::NoError || !isTrustedUpdateUrl(selectedConfig, reply->url())) {
        if (interactive) {
            QMessageBox::warning(this, "Update Check Failed",
                                 reply->error() == QNetworkReply::NoError
                                     ? "The release metadata was returned from an untrusted URL."
                                     : "GitHub release metadata could not be fetched.\n\n" +
                                           reply->errorString());
        }
        reply->deleteLater();
        return;
    }

    QString latestVersion;
    QUrl packageUrl;
    QString expectedSha256;
    QStringList allowedHosts;
    const QByteArray metadataBytes = reply->readAll();
    const QString installedVersion = installedVersionLabel();

    if (showReleaseChooser) {
        const QList<UpdateReleaseOption> releases = buildReleaseOptions(metadataBytes);
        if (releases.isEmpty()) {
            if (interactive) {
                QMessageBox::warning(
                    this, "Update Check Failed",
                    "The GitHub release list could not be parsed into installable builds.");
            }
            reply->deleteLater();
            return;
        }

        const bool startedInstall = promptForReleaseSelection(releases, installedVersion, testingChannel);
        if (!startedInstall)
            this->statusBar()->showMessage("Update selection canceled.", 3000);
        reply->deleteLater();
        return;
    }

    if (!resolveUpdateMetadata(selectedConfig, metadataBytes, &latestVersion, &packageUrl, &expectedSha256,
                               &allowedHosts)) {
        if (interactive) {
            QMessageBox::warning(
                this, "Update Check Failed",
                "The latest release metadata could not be parsed into a version and downloadable asset.");
        }
        reply->deleteLater();
        return;
    }

    const int versionCompare = compareVersionStrings(latestVersion, installedVersion);
    const bool testingCoreMatchUpgrade =
        testingChannel && !latestVersion.isEmpty() && versionCompare <= 0 &&
        versionCore(latestVersion) == versionCore(installedVersion) &&
        !versionPrerelease(latestVersion).isEmpty() && versionPrerelease(installedVersion).isEmpty();

    if (!latestVersion.isEmpty() && (versionCompare > 0 || testingCoreMatchUpgrade)) {
        if (!isTrustedUpdateUrl(selectedConfig, packageUrl, allowedHosts) || expectedSha256.size() != 64) {
            if (interactive) {
                QMessageBox::warning(
                    this, "Update Check Blocked",
                    QString(
                        "A %1 was found, but the release asset is missing a trusted HTTPS download URL or SHA-256 digest.\n\n"
                        "Publish a release asset with a SHA-256 digest, or provide the checksum in ap_groups.json metadata.")
                        .arg(testingChannel ? "testing build" : "release update"));
            } else {
                this->statusBar()->showMessage(
                    testingChannel
                        ? "A newer testing build is available, but the updater could not validate it."
                        : "A newer release is available, but the updater could not validate it.",
                    5000);
            }
            reply->deleteLater();
            return;
        }

        resolvedUpdateVersion = latestVersion;
        resolvedUpdatePackageUrl = packageUrl;
        resolvedUpdateSha256 = expectedSha256;
        resolvedUpdateAllowedHosts = allowedHosts;
        resolvedUpdateChannelLabel = testingChannel ? "testing build" : "release update";
        resolvedUpdateIsTesting = testingChannel;

        if (selectedButton)
            selectedButton->setText("UPDATE " + latestVersion);

        if (interactive) {
            const QMessageBox::StandardButton response = QMessageBox::question(
                this, "Install Update",
                QString(
                    "Current version: %1\nLatest GitHub %2: %3\n\nDownload and install this update now?")
                    .arg(installedVersion, testingChannel ? "testing build" : "release", latestVersion),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
            if (response == QMessageBox::Yes)
                startUpdateDownload(resolvedUpdatePackageUrl);
            else
                this->statusBar()->showMessage("Update is available whenever you're ready.", 4000);
        } else if (autoInstall) {
            this->statusBar()->showMessage(
                QString("Updating to %1. The app will relaunch when it is ready...").arg(latestVersion), 0);
            showAutoUpdateProgress(latestVersion);
            startUpdateDownload(resolvedUpdatePackageUrl, true);
        } else {
            this->statusBar()->showMessage(
                "A newer build is available. Click UPDATE APP to choose and install it.", 5000);
        }

        reply->deleteLater();
        return;
    }

    if (selectedButton)
        selectedButton->setText("Update app");
    if (interactive) {
        QMessageBox::information(
            this, "Up To Date",
            QString(
                "This build is already current compared with the 10 most recent releases.\n\nInstalled version: %1")
                .arg(installedVersion));
    }

    reply->deleteLater();
}

// Closing the progress dialog cancels this update.
void ACS_Wynn_Builder::showAutoUpdateProgress(const QString &version) {
    closeUpdateProgress();
    autoUpdateNoticeCancelled = false;
    updateDownloadedBytes = 0;
    updateTotalBytes = 0;

    updateProgressDialog = new QProgressDialog(
        QString(
            "Updating to version %1.\n\nThe app will close and restart by itself when the update is ready.")
            .arg(version),
        "Skip for now", 0, 0, this);
    updateProgressDialog->setWindowTitle("Updating ACS Tool");
    updateProgressDialog->setWindowModality(Qt::ApplicationModal);
    updateProgressDialog->setMinimumDuration(0);
    updateProgressDialog->setAutoClose(false);
    updateProgressDialog->setAutoReset(false);
    updateProgressDialog->setMinimumWidth(420);
    updateProgressDialog->setValue(0);
    updateProgressDialog->setWindowFlag(Qt::WindowContextHelpButtonHint, false);

    connect(updateProgressDialog, &QProgressDialog::canceled, this, [this]() {
        autoUpdateNoticeCancelled = true;
        if (downloadReply)
            downloadReply->abort();
        closeUpdateProgress();
        this->statusBar()->showMessage("Update skipped. Use UPDATE APP when you are ready to install it.",
                                       8000);
    });

    updateProgressDialog->show();
}

void ACS_Wynn_Builder::closeUpdateProgress() {
    if (!updateProgressDialog)
        return;

    QProgressDialog *dialog = updateProgressDialog;
    updateProgressDialog = nullptr;
    dialog->hide();
    dialog->deleteLater();
}

// Report startup failures without blocking the workspace.
void ACS_Wynn_Builder::reportUpdateProblem(const QString &title, const QString &message, bool critical) {
    const bool noticeWasShowing = updateProgressDialog != nullptr;
    closeUpdateProgress();

    if (quietUpdateInstall) {
        if (autoUpdateNoticeCancelled) {
            // The user closed the notice; the status line already said so.
            return;
        }

        qWarning() << "Updater:" << title << "-" << message;
        if (noticeWasShowing) {
            QMessageBox::warning(
                this, title,
                message + "\n\nThe installed version keeps working. Try again later or use UPDATE APP.");
            return;
        }

        this->statusBar()->showMessage("Update not applied. Continuing on the installed version.", 8000);
        return;
    }

    if (critical)
        QMessageBox::critical(this, title, message);
    else
        QMessageBox::warning(this, title, message);
}

void ACS_Wynn_Builder::startUpdateDownload(const QUrl &url, bool quiet) {
    quietUpdateInstall = quiet;
    updateDownloadedBytes = 0;
    updateTotalBytes = 0;
    if (!quiet)
        closeUpdateProgress();
    const UpdateSecurityConfig &selectedConfig =
        resolvedUpdateIsTesting ? testingUpdateConfig : updateConfig;
    if (!isTrustedUpdateUrl(selectedConfig, url, resolvedUpdateAllowedHosts)) {
        reportUpdateProblem(
            "Update Blocked",
            "The update package URL is not trusted. Only allow-listed HTTPS endpoints are permitted.",
            false);
        quietUpdateInstall = false;
        return;
    }

    const QString packageName = QFileInfo(url.path()).fileName().trimmed();
    const bool packageIsExecutable = packageName.endsWith(".exe", Qt::CaseInsensitive);

    this->statusBar()->showMessage("Downloading update package. Please wait...", 0);
    if (!quiet) {
        QMessageBox::information(
            this, "Updating Application",
            QString(
                "Version %1 is ready to install as a %2.\n\nThe application will download the release asset, close, replace the installed files, and relaunch automatically.")
                .arg(resolvedUpdateVersion.isEmpty() ? QString("update") : resolvedUpdateVersion,
                     resolvedUpdateChannelLabel.isEmpty() ? QString("build") : resolvedUpdateChannelLabel));
        QApplication::processEvents();
    }

    cleanupUpdateArtifacts();

    QString stagingBase = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (stagingBase.isEmpty())
        stagingBase = QStandardPaths::writableLocation(QStandardPaths::TempLocation);
    if (stagingBase.isEmpty())
        stagingBase = QCoreApplication::applicationDirPath();

    const QString stagingRoot = QDir(stagingBase).filePath("Updater");
    const QString payloadRoot = QDir(stagingRoot).filePath("payload");
    QDir().mkpath(stagingRoot);
    QDir(payloadRoot).removeRecursively();

    updateZipPath = QDir(stagingRoot).filePath(packageIsExecutable ? "update.exe" : "update.zip");
    updateBatchPath = QDir(stagingRoot).filePath("update.ps1");
    updateExtractPath = payloadRoot;

    QFile::remove(updateZipPath);
    QFile::remove(updateBatchPath);
    if (QFileInfo(updateZipPath).isDir())
        QDir(updateZipPath).removeRecursively();
    downloadFile = new QFile(updateZipPath);
    if (!downloadFile->open(QIODevice::WriteOnly)) {
        reportUpdateProblem("Update Failed",
                            "The updater could not create the temporary package file.\n\nPath: " +
                                updateZipPath + "\nError: " + downloadFile->errorString());
        quietUpdateInstall = false;
        cleanupUpdateArtifacts();
        return;
    }

    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setHeader(QNetworkRequest::UserAgentHeader, "ACS Tool Updater");
    request.setTransferTimeout(kUpdatePackageTransferTimeoutMs);
    downloadReply = downloadManager->get(request);
    connect(downloadReply, &QNetworkReply::readyRead, this, &ACS_Wynn_Builder::onDownloadReadyRead);
    connect(downloadReply, &QNetworkReply::finished, this, &ACS_Wynn_Builder::onDownloadFinished);
}

void ACS_Wynn_Builder::onDownloadReadyRead() {
    if (!downloadFile || !downloadReply)
        return;

    const QByteArray chunk = downloadReply->readAll();
    downloadFile->write(chunk);
    updateDownloadedBytes += chunk.size();

    if (!updateProgressDialog)
        return;

    // Content length can arrive after the first download chunk.
    if (updateTotalBytes <= 0) {
        updateTotalBytes = downloadReply->header(QNetworkRequest::ContentLengthHeader).toLongLong();
        if (updateTotalBytes > 0)
            updateProgressDialog->setRange(0, static_cast<int>(updateTotalBytes));
    }
    if (updateTotalBytes > 0) {
        updateProgressDialog->setValue(static_cast<int>(qMin(updateDownloadedBytes, updateTotalBytes)));
    }
}

void ACS_Wynn_Builder::onDownloadFinished() {
    if (!downloadReply || !downloadFile) {
        cleanupUpdateArtifacts();
        return;
    }

    downloadFile->write(downloadReply->readAll());
    downloadFile->close();

    const UpdateSecurityConfig &selectedConfig =
        resolvedUpdateIsTesting ? testingUpdateConfig : updateConfig;
    if (downloadReply->error() != QNetworkReply::NoError ||
        !isTrustedUpdateUrl(selectedConfig, downloadReply->url(), resolvedUpdateAllowedHosts)) {
        reportUpdateProblem("Update Failed",
                            "The update download did not complete from a trusted HTTPS source.");
        quietUpdateInstall = false;
        QFile::remove(updateZipPath);
        cleanupUpdateArtifacts();
        return;
    }

    QString expectedSha256 = resolvedUpdateSha256.trimmed().toLower();
    expectedSha256.remove(QRegularExpression("\\s+"));
    if (expectedSha256.size() != 64) {
        reportUpdateProblem("Update Failed", "The secure updater is missing a valid SHA-256 checksum.");
        quietUpdateInstall = false;
        QFile::remove(updateZipPath);
        cleanupUpdateArtifacts();
        return;
    }

    QFile packageCheck(updateZipPath);
    if (packageCheck.open(QIODevice::ReadOnly)) {
        QCryptographicHash hash(QCryptographicHash::Sha256);
        hash.addData(&packageCheck);
        packageCheck.close();

        const QString actualHash = QString::fromLatin1(hash.result().toHex());
        if (actualHash != expectedSha256) {
            reportUpdateProblem("Update Failed",
                                "Integrity check failed. The downloaded update file does not match "
                                "the expected checksum and will not be applied.\n\n"
                                "Please download the update manually from GitHub.");
            quietUpdateInstall = false;
            QFile::remove(updateZipPath);
            cleanupUpdateArtifacts();
            return;
        }
    } else {
        reportUpdateProblem("Update Failed",
                            "The updater could not reopen the downloaded package for checksum validation.");
        quietUpdateInstall = false;
        QFile::remove(updateZipPath);
        cleanupUpdateArtifacts();
        return;
    }

    QFile updateScript(updateBatchPath);
    if (!updateScript.open(QIODevice::WriteOnly | QIODevice::Text)) {
        reportUpdateProblem("Update Failed", "The updater could not create the installer script.");
        quietUpdateInstall = false;
        QFile::remove(updateZipPath);
        cleanupUpdateArtifacts();
        return;
    }

    const QString nativePackagePath = QDir::toNativeSeparators(updateZipPath);
    const QString nativeExtractPath = QDir::toNativeSeparators(updateExtractPath);
    const QString nativeAppDir = QDir::toNativeSeparators(QCoreApplication::applicationDirPath());
    const QString nativeTargetExePath = QDir::toNativeSeparators(
        QDir(QCoreApplication::applicationDirPath())
            .filePath(QFileInfo(QCoreApplication::applicationFilePath()).fileName()));
    const bool packageIsExecutable = nativePackagePath.endsWith(".exe", Qt::CaseInsensitive);

    QTextStream out(&updateScript);
    out << "$ErrorActionPreference = 'Stop'\n"
        << "function Invoke-WithRetry([scriptblock]$Operation, [string]$Description) {\n"
        << "    for ($attempt = 1; $attempt -le 12; $attempt++) {\n"
        << "        try {\n"
        << "            & $Operation\n"
        << "            return\n"
        << "        } catch {\n"
        << "            if ($attempt -eq 12) {\n"
        << "                throw ($Description + ': ' + $_.Exception.Message)\n"
        << "            }\n"
        << "            Start-Sleep -Milliseconds 750\n"
        << "        }\n"
        << "    }\n"
        << "}\n"
        << "Start-Sleep -Seconds 6\n";
    if (packageIsExecutable) {
        out << "$package = \"" << nativePackagePath << "\"\n"
            << "$targetExe = \"" << nativeTargetExePath << "\"\n"
            << "$targetDir = Split-Path -Parent $targetExe\n"
            << "Invoke-WithRetry { Copy-Item -LiteralPath $package -Destination $targetExe -Force } 'Replace executable'\n"
            << "Start-Process -FilePath $targetExe -WorkingDirectory $targetDir\n";
    } else {
        out << "$zip = \"" << nativePackagePath << "\"\n"
            << "$extract = \"" << nativeExtractPath << "\"\n"
            << "$target = \"" << nativeAppDir << "\"\n"
            << "$targetExe = \"" << nativeTargetExePath << "\"\n"
            << "Remove-Item -LiteralPath $extract -Recurse -Force -ErrorAction SilentlyContinue\n"
            << "Expand-Archive -LiteralPath $zip -DestinationPath $extract -Force\n"
            << "$items = Get-ChildItem -LiteralPath $extract\n"
            << "$source = if ($items.Count -eq 1 -and $items[0].PSIsContainer) { $items[0].FullName } else { $extract }\n"
            << "Invoke-WithRetry {\n"
            << "    Get-ChildItem -LiteralPath $source -Force | ForEach-Object {\n"
            << "        Copy-Item -LiteralPath $_.FullName -Destination $target -Recurse -Force\n"
            << "    }\n"
            << "} 'Copy extracted update files'\n"
            << "Start-Process -FilePath $targetExe -WorkingDirectory $target\n";
    }
    out << "Remove-Item -LiteralPath \"" << nativePackagePath << "\" -Force -ErrorAction SilentlyContinue\n"
        << "Remove-Item -LiteralPath \"" << nativeExtractPath
        << "\" -Recurse -Force -ErrorAction SilentlyContinue\n"
        << "$scriptPath = $MyInvocation.MyCommand.Path\n"
        << "Start-Sleep -Milliseconds 500\n"
        << "Remove-Item -LiteralPath $scriptPath -Force -ErrorAction SilentlyContinue\n";
    updateScript.close();

    if (!QProcess::startDetached("powershell.exe", QStringList() << "-NoProfile"
                                                                 << "-ExecutionPolicy" << "Bypass"
                                                                 << "-WindowStyle" << "Hidden"
                                                                 << "-File" << updateBatchPath)) {
        reportUpdateProblem("Update Failed", "The updater could not launch the installer script.");
        quietUpdateInstall = false;
        QFile::remove(updateZipPath);
        QFile::remove(updateBatchPath);
        return;
    }

    // Leave the notice up, say the update landed, and let it repaint before quitting
    // so the last thing on screen is not a frozen progress bar.
    if (updateProgressDialog) {
        if (updateProgressDialog->maximum() > 0)
            updateProgressDialog->setValue(updateProgressDialog->maximum());
        updateProgressDialog->setLabelText("Update ready. Restarting the app...");
        updateProgressDialog->setCursor(Qt::WaitCursor);
        updateProgressDialog->repaint();
    }
    cleanupUpdateArtifacts();
    this->statusBar()->showMessage("Update downloaded. Restarting to apply update...", 0);
    QApplication::processEvents();
    QApplication::quit();
}
