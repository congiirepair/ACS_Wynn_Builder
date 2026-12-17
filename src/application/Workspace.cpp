#include "controllers/aruba/Profiles.h"
#ifdef ACS_ROOM_PROVISIONING
#include "provisioning/rooms/SuitePanel.h"
#endif
#include "application/ACS_Wynn_Builder.h"
#include "controllers/Sites.h"
#include "controllers/aruba/ArubaConfig.h"
#include "networking/HostKeyVerifier.h"
#include "statistics/ControllerReader.h"
#include "statistics/ControllerStatistics.h"
#include "ui/HostTrustDialog.h"
#include "ui/MidnightWorkspace.h"
#include "ui/Widgets.h"
#include "ui/chomp/TechChomp.h"
#ifdef ACS_AIRWAVE
#include "reporting/AirWaveReports.h"
#endif
#include <QButtonGroup>
#include <QMessageBox>
#include <QTimer>
#include <QIcon>
#include <QThread>
#include <QCryptographicHash>
#include <QSplitter>
#include <QProgressBar>
#include <algorithm>

ACS_Wynn_Builder::ACS_Wynn_Builder(QWidget *parent)
    : QMainWindow(parent), ui(new Ui::ACS_Wynn_BuilderClass) {
    loadWorkspaceFonts();
    ui->setupUi(this);
    setWindowIcon(QIcon(":/logo.png"));
    setWindowTitle("ACS Hotel WiFi Builder");
    const QRect available = screen() ? screen()->availableGeometry() : QRect(0, 0, 1280, 720);
    const int targetWidth = qBound(860, available.width() - 28, 1220);
    const int targetHeight = qBound(560, available.height() - 46, 740);
    resize(targetWidth, targetHeight);
    setMinimumSize(860, 560);
    setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
    applyWorkspaceTheme();

    this->setWindowFlags(Qt::Window | Qt::WindowSystemMenuHint | Qt::WindowMinimizeButtonHint |
                         Qt::WindowMaximizeButtonHint | Qt::WindowCloseButtonHint);

    if (ui->titleBar)
        ui->titleBar->hide();
    if (ui->btn_close)
        connect(ui->btn_close, &QPushButton::clicked, this, &QWidget::close);
    if (ui->btn_minimize)
        connect(ui->btn_minimize, &QPushButton::clicked, this, &QWidget::showMinimized);

    if (ui->mainLayout) {
        ui->mainLayout->setContentsMargins(0, 0, 0, 0);
        ui->mainLayout->setSpacing(0);
    }

    ui->text_output->setLineWrapMode(QPlainTextEdit::NoWrap);
    ui->text_output->setAccessibleName("Configuration preview and output");
    ui->text_output->document()->setDocumentMargin(0);
    ui->btn_open_mremote->hide();
    ui->btn_wizard->hide();

    // Script creation stays with the form. Copy and deploy act on the editor.
    auto *actionPanelFrame = new QFrame(this);
    actionPanelFrame->setObjectName("formFooter");
    auto *actions = new QHBoxLayout(actionPanelFrame);
    actions->setContentsMargins(22, 4, 22, 8);
    actions->setSpacing(8);
    actions->addWidget(ui->btn_reset);
    actions->addStretch();
    actions->addWidget(ui->btn_remove);
    actions->addWidget(ui->btn_generate);
    actions->addWidget(ui->btn_generate_cisco);

    auto *outputPanel = new QFrame(this);
    outputPanel->setObjectName("outputPanel");
    auto *outputPanelLayout = new QVBoxLayout(outputPanel);
    outputPanelLayout->setContentsMargins(14, 9, 14, 4);
    outputPanelLayout->setSpacing(12);
    auto *outputHeader = new QHBoxLayout;
    outputTitleLabel = new QLabel("Live preview", outputPanel);
    outputTitleLabel->setWordWrap(true);
    outputTitleLabel->setObjectName("panelTitle");
    outputHeader->addWidget(outputTitleLabel);
    outputHeader->addStretch();
    ui->btn_copy->setIcon(QIcon(":/copy.svg"));
    outputHeader->addWidget(ui->btn_copy);
    outputPanelLayout->addLayout(outputHeader);
    outputPanelLayout->addWidget(sectionRule());

    deployProgressBar = new QProgressBar(outputPanel);
    deployProgressBar->setObjectName("deployProgressBar");
    deployProgressBar->setRange(0, 100);
    deployProgressBar->setValue(0);
    deployProgressBar->setTextVisible(true);
    deployProgressBar->setFormat("Deploying  %v / %m commands");
    deployProgressBar->setMaximumHeight(16);
    deployProgressBar->hide();
    outputPanelLayout->addWidget(deployProgressBar);

    if (ui->text_output)
        ui->mainLayout->removeWidget(ui->text_output);
    outputPanelLayout->addWidget(ui->text_output, 1);
    // The controller connection and editor independently enable deployment.
    // Keep a preview, validation error or log out of the deployment path.
    auto *deployRow = new QWidget(outputPanel);
    auto *outputActions = new QHBoxLayout(deployRow);
    outputActions->setContentsMargins(0, 0, 0, 0);
    outputActions->addStretch();
    outputActions->addWidget(ui->btn_deploy);
    ui->btn_deploy->setAccessibleName("Deploy");
    outputPanelLayout->addWidget(sectionRule());
    outputPanelLayout->addWidget(deployRow);
    connect(ui->text_output, &QPlainTextEdit::textChanged, deployRow, [this, deployRow]() {
        const auto *document = ui->text_output->document();
        const auto firstLine = document->firstBlock().text();
        const bool pasted =
            document->isModified() && !firstLine.contains('\t') &&
            (firstLine.startsWith("!") || firstLine.startsWith("cd ") ||
             firstLine.startsWith("change-config-node ") || firstLine.startsWith("config "));
        const bool script = !document->isEmpty() && !firstLine.startsWith("! ERROR:") &&
                            (document->property("script").toBool() || pasted);
#ifdef ACS_QA_BUILD
        Q_UNUSED(script);
        deployRow->setEnabled(false);
#else
        const bool cisco = modeTabs && modeTabs->currentIndex()==1;
        const bool validMode = cisco
            ? !ui->text_output->toPlainText().contains("! TARGET SITE:", Qt::CaseInsensitive)
            : ui->siteTabs->currentIndex()!=WynnTowers
                || (document->property("script").toBool()
                    && document->property("generatedHash").toByteArray()==QCryptographicHash::hash(
                        ui->text_output->toPlainText().toUtf8(),QCryptographicHash::Sha256));
        deployRow->setEnabled(script && validMode);
#endif
    });

    versionCheckManager = new QNetworkAccessManager(this);
    downloadManager = new QNetworkAccessManager(this);
    connect(versionCheckManager, &QNetworkAccessManager::finished, this,
            &ACS_Wynn_Builder::onVersionCheckComplete);

    setupArubaForm();
    modeTabs = new QTabBar(this);
    modeTabs->setObjectName("modeSwitcher");
    modeTabs->addTab("Aruba");
    modeTabs->addTab("Cisco");
    modeTabs->setTabToolTip(0, "Aruba controller mode (HPE Aruba WLAN configuration).");
    modeTabs->setTabToolTip(1, "Cisco controller mode (Cisco WLC WLAN configuration).");
    modeTabs->setExpanding(false);
    modeTabs->setDocumentMode(true);
    modeTabs->setDrawBase(false);
    modeTabs->setUsesScrollButtons(false);
    connect(modeTabs, &QTabBar::currentChanged, this, &ACS_Wynn_Builder::switchControllerMode);

    auto *workspace = new MidnightWorkspace(ui->centralWidget);
    auto *toolbar = workspace->header;
    auto *nav = workspace->navigation;
    auto *vendorSwitch = new QFrame(toolbar);
    vendorSwitch->setObjectName("vendorSwitch");
    auto *vendorLayout = new QHBoxLayout(vendorSwitch);
    vendorLayout->setContentsMargins(2, 2, 2, 2);
    vendorLayout->addWidget(modeTabs);
    nav->addWidget(vendorSwitch, 0, Qt::AlignHCenter);
    nav->addSpacing(6);
    // Keep the existing site model and its target/session handlers authoritative.
    ui->mainLayout->removeWidget(ui->siteTabs);
    ui->siteTabs->hide();
    auto *sites = new QWidget;
    auto *links = new QVBoxLayout(sites);
    links->setContentsMargins(0, 0, 0, 0);
    links->setSpacing(5);
    auto *siteButtons = new QButtonGroup(sites);
    for (int i = 0; i < ui->siteTabs->count(); ++i) {
        auto *button = new QPushButton(siteDisplayName(i).replace("&", "&&"));
        button->setObjectName("siteLink");
        button->setCheckable(true);
        button->setEnabled(ui->siteTabs->isTabEnabled(i));
        button->setToolTip(ui->siteTabs->tabToolTip(i));
        links->addWidget(button);
        siteButtons->addButton(button, i);
    }
    connect(siteButtons, &QButtonGroup::idClicked, ui->siteTabs, &QTabWidget::setCurrentIndex);
    nav->addWidget(sites);
    nav->addStretch();
    auto *importOrder = new QAction("Import order", this);
    importOrder->setObjectName("importOrder");
    importOrder->setShortcut(QKeySequence("Ctrl+I"));
    addAction(importOrder);
    auto *statistics = new QPushButton("Statistics", sites);
    statistics->setObjectName("statistics");
    links->addWidget(statistics);
    connect(statistics, &QPushButton::clicked, this, [this] {
        if (controllerDeploying || controllerTrustThread || pendingPersistentDeploy ||
            ui->btn_deploy->text() == "Deploying...") {
            statusBar()->showMessage("Wait for the active deployment to finish.", 5000);
            return;
        }
        auto targets = statisticsTargets(apData);
        auto &stations = targets[Stations];
        if (modeTabs->currentIndex() == 0 && ui->siteTabs->currentIndex() == Stations) {
            stations.suggestedUser = ui->entry_user->text().trimmed();
            if (!ciscoSessionUser.isEmpty() &&
                (stations.suggestedUser.isEmpty() || stations.suggestedUser == ciscoSessionUser) &&
                hasActiveControllerSession(false, stations.ip, ciscoSessionUser))
                stations.activeUser = ciscoSessionUser;
        }
        auto trust = [](QWidget *parent, const Statistics::Target &target, const QString &user,
                        QString *error) {
#if defined(ACS_QA_BUILD) || defined(ACS_FORM_CHECKS)
            Q_UNUSED(parent)
            Q_UNUSED(target)
            Q_UNUSED(user)
            *error = "Offline checks cannot connect to controllers.";
            return false;
#else
            DeploymentOptions options;
            options.useCiscoShellLogin=target.cisco;
            return ensureTrustedHost(parent,target.ip,user,options,error);
#endif
        };
        // Only the Stations reader lives across refreshes. Use the existing
        // SSH thread to serialize access to a borrowed transport. The modal
        // panel joins its request thread before the reader is released.
        auto *stationsReader = new ControllerSessionManager();
        stationsReader->moveToThread(persistentSessionThread);
        auto read = [stationsReader, deployment = persistentSessionManager](
                        const Statistics::Target &target, const QString &user, const QString &pass,
                        Statistics::SignIn signIn) {
            auto *request = QThread::currentThread();
            if (!target.stations) {
                ControllerSessionManager reader;
                return reader.readStatistics(target, user, pass, signIn, request);
            }
            Statistics::Snapshot result;
            if (!QMetaObject::invokeMethod(
                    stationsReader,
                    [&] {
                        if (!request->isInterruptionRequested())
                            result = stationsReader->readStatistics(target, user, pass, signIn, request,
                                                                    deployment);
                    },
                    Qt::BlockingQueuedConnection))
                result.error = "The Stations session is unavailable.";
            return result;
        };
        Statistics::show(this, targets, modeTabs->currentIndex() == 1 ? 3 : ui->siteTabs->currentIndex(),
                         trust, read, [stationsReader] {
                             QMetaObject::invokeMethod(stationsReader,
                                                       &ControllerSessionManager::disconnectPersistent,
                                                       Qt::QueuedConnection);
                         });
        stationsReader->deleteLater();
    });
#ifdef ACS_AIRWAVE
    auto *reports = new QPushButton("AirWave Reports", sites);
    reports->setObjectName("airWaveReports");
    // This is an action, not a fourth deployment target.
    links->addWidget(reports);
    connect(reports, &QPushButton::clicked, this, [this] {
        if (modeTabs->currentIndex() != 0)
            return;
        if (controllerTrustThread || pendingPersistentDeploy || ui->btn_deploy->text() == "Deploying...") {
            statusBar()->showMessage("Wait for the active deployment to finish.", 5000);
            return;
        }
        AirWave::chooseController(this);
    });
#endif
#ifdef ACS_ROOM_PROVISIONING
    auto *roomButton = new QPushButton("Room WiFi", toolbar);
    roomButton->setObjectName("roomWifiButton");
    roomButton->setToolTip("Look up rooms, review WLANs and move or restore checked access points.");
    workspace->setHeaderAction(roomButton, Qt::AlignLeft);
    auto roomVisibility = [this, roomButton] {
        roomButton->setVisible(modeTabs->currentIndex() == 0 && ui->siteTabs->currentIndex() == WynnTowers);
    };
    connect(modeTabs, &QTabBar::currentChanged, this, roomVisibility);
    connect(ui->siteTabs, &QTabWidget::currentChanged, this, roomVisibility);
    roomVisibility();
    connect(roomButton, &QPushButton::clicked, this, [this] {
        if (controllerTrustThread || pendingPersistentDeploy || ui->btn_deploy->text() == "Deploying...") {
            statusBar()->showMessage("Wait for the active deployment to finish.", 5000);
            return;
        }
        showRoomSuite(this, apData.towers.ip, apData.towers.path);
        updateLivePreview();
    });
#endif
    setupOrderImport(importOrder);
    auto *version = new QLabel("v" + installedVersionLabel(), toolbar);
    version->setObjectName("secondary");
    version->setAlignment(Qt::AlignCenter);
    version->setWordWrap(true);
    btnUpdateApp = new QPushButton("Update app", toolbar);
    btnUpdateApp->setObjectName("btn_update_app");
    btnUpdateApp->setToolTip("Choose a release to install in this folder.");
#ifdef ACS_QA_BUILD
    version->setText(version->text() + "    QA / read only");
    btnUpdateApp->hide();
    ui->btn_deploy->setToolTip("Controller changes are disabled in this QA build.");
#else
    nav->addWidget(btnUpdateApp);
#endif
    nav->addWidget(version);
    connect(btnUpdateApp, &QPushButton::clicked, this, &ACS_Wynn_Builder::openUpdateMenu);

    setupGroupControls();
    setupCiscoForm();
    setupGroupTrees();
    connectPreviewSignals();

    startControllerSession();

    // Keep both action rows in reach when a short window needs to scroll.
    auto *workspaceSplitter = new QSplitter(Qt::Horizontal, this);
    workspaceSplitter->setObjectName("workspaceSplitter");
    workspaceSplitter->setChildrenCollapsible(false);
    workspaceSplitter->setHandleWidth(1);

    auto *configurationPane = new QWidget(workspaceSplitter);
    auto *paneLayout = new QVBoxLayout(configurationPane);
    paneLayout->setContentsMargins(0, 0, 0, 0);
    paneLayout->setSpacing(0);
    auto *scroll = new QScrollArea(configurationPane);
    scroll->setObjectName("workspaceScrollArea");
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto *form = workspaceForm = new QWidget;
    auto *formLayout = new QVBoxLayout(form);
    formLayout->setContentsMargins(14, 11, 14, 4);
    formLayout->setSpacing(8);
    for (QWidget *section : QList<QWidget *>{ui->card4, ciscoLoginFrame, ui->card1, ciscoFrame,
                                             apGroupSelectorFrame, buyoutOptionsFrame}) {
        formLayout->addWidget(section);
    }
    formLayout->addWidget(towersGroupRow);

    formLayout->addStretch();
    scroll->setWidget(form);
    form->setAutoFillBackground(false);
    scroll->viewport()->setAutoFillBackground(false);
    paneLayout->addWidget(scroll, 1);
    paneLayout->addWidget(actionPanelFrame);
    workspaceSplitter->addWidget(outputPanel);
    ui->mainLayout->addWidget(workspace, 1);
    workspace->content->addWidget(workspaceSplitter, 1);
    auto syncHeading = [this, workspace, siteButtons] {
        const bool aruba = modeTabs->currentIndex() == 0;
        const int site = ui->siteTabs->currentIndex();
        for (auto *button : siteButtons->buttons())
            button->setVisible(aruba);
        if (auto *button = siteButtons->button(site))
            button->setChecked(true);
        workspace->title->setText(aruba ? siteDisplayName(site) : QStringLiteral("Cisco"));
    };
    connect(modeTabs, &QTabBar::currentChanged, this, syncHeading);
#ifdef ACS_AIRWAVE
    connect(modeTabs, &QTabBar::currentChanged, reports, [reports](int index) {
        reports->setVisible(index == 0);
    });
#endif
    connect(ui->siteTabs, &QTabWidget::currentChanged, this, syncHeading);
    syncHeading();
    const auto showWorkspace = [this, importOrder] {
        const bool aruba = modeTabs->currentIndex() == 0;
        statusBar()->clearMessage();
        importOrder->setEnabled(!aruba || ui->siteTabs->currentIndex() != WynnTowers ||
                                towersAction->currentIndex() == NewWlan);
        syncTowersForm();
    };

    connect(towersAction, &QComboBox::currentIndexChanged, this, showWorkspace);

    connect(modeTabs, &QTabBar::currentChanged, this, showWorkspace);
    connect(ui->siteTabs, &QTabWidget::currentChanged, this, showWorkspace);
    showWorkspace();

    configurationPane->setMinimumWidth(437);
    outputPanel->setMinimumWidth(242);
    workspaceSplitter->setSizes({604, 426});

    const QList<QWidget *> tabOrder{modeTabs,
                                    siteButtons->button(WynnEncore),
                                    siteButtons->button(Stations),
                                    siteButtons->button(WynnTowers),
                                    statistics,
#ifdef ACS_AIRWAVE
                                    reports,
#endif
                                    btnUpdateApp,
                                    ui->entry_ip,
                                    ui->entry_user,
                                    ui->entry_ssh_pass,
                                    ciscoControllerIpField,
                                    ciscoControllerUserField,
                                    ciscoControllerPassField,
                                    ui->btn_test_ssh,
                                    btnCheckWlanIds,
                                    ui->entry_essid,
                                    ui->entry_vlan,
                                    ui->combo_auth,
                                    ui->entry_psk,
                                    ui->entry_path,
                                    ui->entry_role,
                                    stationsRole,
                                    towersRole,
                                    chkHideSsid,
                                    chkArubaNoPassword,
                                    chkArubaSplashPage,
                                    ciscoCompanyName,
                                    ciscoRemovalDate,
                                    ciscoRemovalDateButton,
                                    ciscoSsid,
                                    ciscoWlanId,
                                    ciscoPassword,
                                    ciscoMaxClients,
                                    ciscoVlan,
                                    chkCiscoNoPassword,
                                    chkCiscoSplashPage,
                                    btnSelectApGroups,
                                    ui->chk_wynn_legacy,
                                    ui->chk_encore_conv,
                                    ui->chk_wynn_exp,
                                    ui->chk_s_redrock,
                                    ui->chk_s_gvr,
                                    ui->chk_s_durango,
                                    chk_cisco_legacy,
                                    chk_cisco_encore,
                                    chk_cisco_expansion,
                                    ui->btn_reset,
                                    ui->btn_remove,
                                    ui->btn_generate,
                                    ui->btn_generate_cisco,
                                    ui->btn_copy,
                                    ui->text_output,
                                    ui->btn_deploy};
    for (int i = 1; i < tabOrder.size(); ++i)
        QWidget::setTabOrder(tabOrder[i - 1], tabOrder[i]);
    setTabOrder(ui->entry_ssh_pass, towersAction);
    setTabOrder(towersAction, towersExisting);
    setTabOrder(towersExisting, ui->entry_essid);
    setTabOrder(btnSelectApGroups, towersGroup);

    setupInlineValidation();
    setupKeyboardShortcuts();

    on_btn_reset_clicked();
    syncModeUi();
    on_siteTabs_currentChanged(ui->siteTabs->currentIndex());

    if (ui->card4) {
        ui->card4->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
        ui->card4->setMaximumHeight(ui->card4->sizeHint().height() + 12);
        if (ui->card4->layout())
            ui->card4->layout()->setSizeConstraint(QLayout::SetMinimumSize);
    }
    if (ciscoFrame)
        ciscoFrame->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
    if (ciscoLoginFrame)
        ciscoLoginFrame->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
    updateApGroupSelectionSummary();

    restoreSessionSettings();
    statusBar()->clearMessage();
    new TechChomp(workspace, version,
                  [this] {
                      return controllerDeploying || pendingPersistentDeploy || controllerTrustThread;
                  },
                  {ui->entry_user, ui->entry_ssh_pass, ui->entry_psk, ciscoControllerUserField,
                   ciscoControllerPassField, ciscoPassword, ui->btn_test_ssh, ui->btn_deploy,
                   btnUpdateApp});

    // Defer the startup update check until the workspace is visible.
#if !defined(ACS_QA_BUILD) && !defined(ACS_FORM_CHECKS) &&                                                 \
    (!defined(ACS_ROOM_PROVISIONING) || defined(ACS_STABLE_RELEASE))
    QTimer::singleShot(1200, this, [this]() {
        checkForUpdates(false, false, true);
    });
#endif
}

ACS_Wynn_Builder::~ACS_Wynn_Builder() {
    if (controllerTrustThread) {
        controllerTrustThread->quit();
        controllerTrustThread->wait();
    }
    if (persistentSessionManager)
        QMetaObject::invokeMethod(persistentSessionManager, "disconnectPersistent",
                                  Qt::BlockingQueuedConnection);
    if (persistentSessionThread) {
        persistentSessionThread->quit();
        persistentSessionThread->wait();
    }
    delete ui;
}
