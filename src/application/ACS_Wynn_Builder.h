#pragma once
#include "controllers/Sites.h"
#include "updates/Release.h"
#include "networking/ControllerSession.h"
#include "ui/ArubaHighlighter.h"
#include <QtWidgets/QMainWindow>
#include <QProgressBar>
#include <QWizard>
#include <QWizardPage>
#include <QLineEdit>
#include <QLabel>
#include <QVBoxLayout>
#include <QComboBox>
#include <QTreeWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QCheckBox>
#include <QPushButton>
#include <QIntValidator>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QFrame>
#include <QDialog>
#include <QFile>
#include <QFileDialog>
#include <QDir>
#include <QThread>
#include <QStatusBar>
#include <QSyntaxHighlighter>
#include <QPalette>
#include <QTabBar>
#include <QRegularExpression>
#include <QSet>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>
#include <QUrl>
#include <QDesktopServices>
#include <QProcess>
#include <QSettings>
#include <QMouseEvent>
#include <QCryptographicHash>
#include <QTextStream>
#include <QStandardPaths>
#include <QTimer>
#include <QScrollArea>
#include <QToolButton>
#include <QShortcut>
#include <QCalendarWidget>
#include <QDate>
#include <QStyle>
#include <QProgressDialog>

#include "ui_ACS_Wynn_Builder.h"

void loadWorkspaceFonts();

class ACS_Wynn_Builder : public QMainWindow {
    Q_OBJECT

public:
    ACS_Wynn_Builder(QWidget *parent = nullptr);
    ~ACS_Wynn_Builder();
    bool hasActiveCiscoSession() const;
    // Never send a script over a connection to the previous site.
    bool hasActiveControllerSession(bool isCiscoMode, const QString &expectedIp,
                                    const QString &expectedUser = QString()) const;
    bool hasControllerSessionInMode(bool isCiscoMode) const;
    QString activeCiscoSessionIp() const;
    QString activeCiscoSessionUser() const;
    QString defaultCiscoControllerIp() const;
    void setCiscoSessionCredentials(const QString &ip, const QString &user, const QString &pass);
    ControllerSessionManager *controllerSessionManager() const;

protected:
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void closeEvent(QCloseEvent *event) override;

signals:
    void ciscoSessionStateChanged();
    void ciscoSuggestedWlanIdChanged(const QString &wlanId);

private slots:
    void on_siteTabs_currentChanged(int index);
    void on_btn_generate_clicked();
    void on_btn_generate_cisco_clicked();
    void on_btn_remove_clicked();
    void on_btn_deploy_clicked();
    void on_btn_test_ssh_clicked();
    void on_btn_open_mremote_clicked();
    void on_btn_reset_clicked();
    void on_btn_copy_clicked();
    void on_btn_wizard_clicked();
    void switchControllerMode(int index);
    void selectApGroups();
    void checkCiscoWlanIds();
    void handleSshLog(QString message);
    void openUpdateMenu();

    void updateLivePreview();
    void onSearchWynn(const QString &text);
    void onSearchStations(const QString &text);
    void onSearchCiscoWynn(const QString &text);

    // Auto-updater slots
    void onVersionCheckComplete(QNetworkReply *reply);
    void startUpdateDownload(const QUrl &url, bool quiet = false);
    void onDownloadReadyRead();
    void onDownloadFinished();
    void showAutoUpdateProgress(const QString &version);
    void closeUpdateProgress();

private:
    void setupArubaForm();
    void setupGroupControls();
    void setupCiscoForm();
    void setupGroupTrees();
    void connectPreviewSignals();
    void startControllerSession();
    void setupOrderImport(QAction *importOrder);

    Ui::ACS_Wynn_BuilderClass *ui;
    QWidget *workspaceForm = nullptr;
    bool compactForm = false;
    QPoint dragPosition;
    bool ciscoSessionConnected = false;
    QString ciscoSessionIp;
    QString ciscoSessionUser;
    bool ciscoSessionIsCiscoMode = false;
    bool pendingAutoCiscoWlanIdSelection = false;
    bool pendingPostDeployCiscoWlanRefresh = false;
    bool pendingPersistentDeploy = false;
    bool pendingPersistentDeployIsCiscoMode = false;
    QString pendingPersistentDeployScript;
    QThread *controllerTrustThread = nullptr;
    QThread *persistentSessionThread = nullptr;
    ControllerSessionManager *persistentSessionManager = nullptr;
    QLabel *outputTitleLabel = nullptr;
    class QProgressBar *deployProgressBar = nullptr;

    QTreeWidget *tree_wynn = nullptr;
    QTreeWidget *tree_stations = nullptr;
    QTreeWidget *tree_towers = nullptr;
    QTreeWidget *activeArubaTree() const;
    QLineEdit *search_wynn;
    QLineEdit *search_stations;
    ArubaHighlighter *highlighter;
    QTabBar *modeTabs = nullptr;
    QFrame *apGroupSelectorFrame = nullptr;
    QPushButton *btnSelectApGroups = nullptr;
    QLabel *apGroupSummaryLabel = nullptr;
    QFrame *buyoutOptionsFrame = nullptr;
    QWidget *wynnBuyoutOptionsRow = nullptr;
    QWidget *stationsBuyoutOptionsRow = nullptr;
    QWidget *ciscoBuyoutOptionsRow = nullptr;
    QPushButton *btnCheckWlanIds = nullptr;
    QFrame *ciscoFrame = nullptr;
    QFrame *ciscoLoginFrame = nullptr;
    QLineEdit *ciscoControllerIpField = nullptr;
    QLineEdit *ciscoControllerUserField = nullptr;
    QLineEdit *ciscoControllerPassField = nullptr;
    QLineEdit *ciscoCompanyName = nullptr;
    QLineEdit *ciscoRemovalDate = nullptr;
    QLineEdit *ciscoSsid = nullptr;
    QLineEdit *ciscoPassword = nullptr;
    QLineEdit *ciscoWlanId = nullptr;
    QLineEdit *ciscoMaxClients = nullptr;
    QComboBox *ciscoVlan = nullptr;
    QLabel *ciscoConnectionStatusLabel = nullptr;
    QFrame *ciscoDetailsFrame = nullptr;
    QTreeWidget *tree_cisco_wynn = nullptr;
    QLineEdit *search_cisco_wynn = nullptr;
    QCheckBox *chk_cisco_legacy = nullptr;
    QCheckBox *chk_cisco_encore = nullptr;
    QCheckBox *chk_cisco_expansion = nullptr;
    QCheckBox *chkHideSsid = nullptr;
    QCheckBox *chkArubaNoPassword = nullptr;
    QCheckBox *chkCiscoNoPassword = nullptr;
    QCheckBox *chkArubaSplashPage = nullptr;
    QCheckBox *chkCiscoSplashPage = nullptr;

    ApGroupData apData;
    QString arubaWynnRole;
    QComboBox *towersRole = nullptr;
    QComboBox *stationsRole = nullptr;
    bool controllerDeploying = false;
    QString selectedArubaRole() const;
    QComboBox *towersAction = nullptr;
    QLineEdit *towersGroup = nullptr;
    QLineEdit *towersExisting = nullptr;
    QWidget *towersGroupRow = nullptr;
    void syncTowersForm();
    QString towersGroupName() const;
    QString towersScript(bool detach);
    bool confirmTowersDeployment(bool detach);

    UpdateSecurityConfig updateConfig;
    UpdateSecurityConfig testingUpdateConfig;

    QNetworkAccessManager *versionCheckManager;
    QNetworkAccessManager *downloadManager;

    QPushButton *btnUpdateApp = nullptr;
    const QString CURRENT_VERSION = "2.5.14";
    void checkForUpdates(bool interactive = false, bool testingChannel = false, bool autoInstall = false);
    QString installedVersionLabel() const;

    QNetworkReply *downloadReply = nullptr;
    QFile *downloadFile = nullptr;
    QString updateZipPath;
    QString updateBatchPath;
    QString updateExtractPath;
    QString resolvedUpdateVersion;
    QUrl resolvedUpdatePackageUrl;
    QString resolvedUpdateSha256;
    QStringList resolvedUpdateAllowedHosts;
    QString resolvedUpdateChannelLabel;
    bool resolvedUpdateIsTesting = false;
    bool quietUpdateInstall = false;
    QProgressDialog *updateProgressDialog = nullptr;
    bool autoUpdateNoticeCancelled = false;
    qint64 updateDownloadedBytes = 0;
    qint64 updateTotalBytes = 0;
    void reportUpdateProblem(const QString &title, const QString &message, bool critical = true);

    QString buildConfigScript();
    QString buildCiscoConfigScript();
    QString buildPreviewList();
    QString buildCiscoPreview() const;
    QStringList getSelectedGroups();
    QStringList getCiscoWynnApGroups() const;
    QStringList getCiscoWynnMiscGroups() const;

    bool isTrustedUpdateUrl(const UpdateSecurityConfig &config, const QUrl &url,
                            const QStringList &extraAllowedHosts = {}) const;
    void cleanupUpdateArtifacts();
    QString apGroupsConfigPath() const;
    bool resolveUpdateMetadataFromObject(const UpdateSecurityConfig &config,
                                         const QJsonObject &releaseObject, QString *latestVersion,
                                         QUrl *packageUrl, QString *expectedSha256,
                                         QStringList *allowedHosts) const;
    bool resolveUpdateMetadata(const UpdateSecurityConfig &config, const QByteArray &metadataBytes,
                               QString *latestVersion, QUrl *packageUrl, QString *expectedSha256,
                               QStringList *allowedHosts) const;
    QUrl githubReleasesMetadataUrl() const;
    QList<UpdateReleaseOption> buildReleaseOptions(const QByteArray &metadataBytes) const;
    bool promptForReleaseSelection(const QList<UpdateReleaseOption> &releases,
                                   const QString &installedVersion, bool preferTestingChannel);
    int compareVersionStrings(const QString &left, const QString &right) const;
    QString currentArubaControllerIp() const;
    QString currentArubaConfigPath() const;
    void syncArubaTargetFields();
    void dropStaleArubaSession();
    void syncModeUi();
    void loadApGroupsFromJson();
    void executeSearch(QTreeWidget *tree, const QString &text);
    void applyWorkspaceTheme();
    void saveSessionSettings() const;
    void restoreSessionSettings();
    void updateCiscoConnectionUi();
    enum class OutputKind { Preview, Generated, Removal, Deployment, WlanIds };
    void setOutputText(const QString &text, OutputKind kind);
    void appendOutputText(const QString &text, const QString &title = "Generated script");
    void updateApGroupSelectionSummary();
    void updateBuyoutOptionsUi();
    void showApGroupSelectorDialog(const QString &title, QTreeWidget *sourceTree);
    QString resolveMRemotePath();
    QString mRemoteExecutablePath;

    void applyFieldValidity(QLineEdit *field, bool ok, const QString &hint);
    void setupInlineValidation();
    void revalidateInlineFields();
    void clearInlineValidationState();
    void validateNumericField(QLineEdit *field, int minimum, int maximum, bool required,
                              const QString &label);
    void validatePskField(QLineEdit *field, bool required);
    void validateRemovalDateField();

    void showRemovalDatePicker();
    QToolButton *ciscoRemovalDateButton = nullptr;

    void setupKeyboardShortcuts();
    void focusActiveApGroupSearch();
};
