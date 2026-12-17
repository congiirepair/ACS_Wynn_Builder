#include "ReportWindow.h"
#include "ui/PasswordField.h"

namespace AirWave {

ReportWindow::ReportWindow(QWidget *parent) : QDialog{parent} {
    setObjectName("stationsReports");
    setWindowTitle("Stations Casinos | AirWave Reports");
    setWindowFlag(Qt::WindowMaximizeButtonHint);
    resize(QSize(1120, 740).boundedTo(screen()->availableGeometry().size() - QSize(40, 80)));
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    auto *bar = new QHBoxLayout;
    bar->setContentsMargins(12, 9, 12, 9);
    root->addLayout(bar);
    auto button = [this, bar](const QString &caption) {
        auto *b = new QPushButton(caption, this);
        b->setAutoDefault(false);
        bar->addWidget(b);
        return b;
    };
    auto *site = new QLabel("AirWave Reports");
    site->setToolTip(stationsHost);
    site->setObjectName("panelTitle");
    bar->addWidget(site);
    status = new QLabel("Opening AirWave…");
    status->setTextFormat(Qt::PlainText);
    status->setObjectName("reportStatus");
    status->setTextInteractionFlags(Qt::TextSelectableByMouse);
    status->setWordWrap(true);
    status->setAlignment(Qt::AlignCenter);
    bar->addWidget(status, 1);
    retry = button("Retry");
    retry->setObjectName("airWaveRetry");
    retry->hide();
    // Always start again at the sign-in page. Never replay a report submission.
    connect(retry, &QPushButton::clicked, this, [this] {
        if (!browser)
            return;
        retry->hide();
        clearSessionDecisions();
    });
    recheck = button("Check again");
    recheck->setObjectName("airWaveRecheck");
    recheck->setToolTip("Look up this report again without submitting another definition.");
    connect(recheck, &QPushButton::clicked, this, [this] {
        if (mode == Mode::Idle && !blocked && !tracking.isEmpty())
            trackReport(true);
    });
    generated = button("Generated reports");
    generated->setObjectName("browseReports");
    connect(generated, &QPushButton::clicked, this, [this] {
        browseReports();
    });
    prepare = button("New report");
    prepare->setObjectName("airWavePrepare");
    connect(prepare, &QPushButton::clicked, this, [this] {
        if (catalog->isVisible())
            return beginReport();
        newReport = true;
        openHome();
    });
    pdfWindow = new QDialog(this);
    pdfWindow->setObjectName("airWavePdfWindow");
    pdfWindow->setWindowTitle("AirWave Report | PDF");
    pdfWindow->setWindowFlag(Qt::WindowMaximizeButtonHint);
    pdfWindow->setWindowModality(Qt::WindowModal);
    pdfWindow->resize(size());
    auto *pdfLayout = new QVBoxLayout(pdfWindow);
    auto *pdfBar = new QHBoxLayout;
    pdfLayout->addLayout(pdfBar);
    pdfStatus = new QLabel;
    pdfStatus->setObjectName("pdfStatus");
    pdfStatus->setTextFormat(Qt::PlainText);
    pdfStatus->setWordWrap(true);
    pdfBar->addWidget(pdfStatus, 1);
    save = new QPushButton("Save PDF");
    save->setAutoDefault(false);
    pdfBar->addWidget(save);
    save->setObjectName("airWaveSave");
    connect(save, &QPushButton::clicked, this, [this] {
        savePdf();
    });
    auto *closePdf = new QPushButton("Close PDF");
    closePdf->setObjectName("closePdf");
    closePdf->setAutoDefault(false);
    pdfBar->addWidget(closePdf);
    connect(closePdf, &QPushButton::clicked, pdfWindow, &QDialog::reject);
    connect(pdfWindow, &QDialog::finished, this, [this] {
        if (mode != Mode::Preview || !isVisible())
            return;
        if (pdfController)
            pdfController->Close();
        pdfController.Reset();
        pdfHost->hide();
        preview.clear();
        browseReports();
    });
    resetActions();
    auto *closeReports = button("Close");
    closeReports->setObjectName("closeReports");
    connect(closeReports, &QPushButton::clicked, this, &QDialog::reject);
    catalog = new ReportCatalog(this);
    catalog->hide();
    root->addWidget(catalog, 1);
    connect(catalog->refresh, &QPushButton::clicked, this, [this] {
        browseReports();
    });
    connect(catalog->remove, &QPushButton::clicked, this, [this] {
        if (mode != Mode::Idle || !catalog->isVisible())
            return;
        const auto items = catalog->checked();
        if (!items.isEmpty())
            browseReports(items);
    });
    connect(catalog->open, &QPushButton::clicked, this, [this] {
        if (mode != Mode::Idle || !catalog->isVisible())
            return;
        draft = catalog->selected();
        if (draft.isEmpty())
            return;
        draft["browsed"] = true;
        draft["existing"] = true;
        trackReport();
    });
    login = new QWidget;
    login->setFixedWidth(340);
    auto *fields = new QVBoxLayout(login);
    fields->setSpacing(10);
    auto *heading = new QLabel("Sign in to AirWave");
    heading->setObjectName("panelTitle");
    heading->setAlignment(Qt::AlignCenter);
    fields->addWidget(heading);
    fields->addWidget(new QLabel(stationsHost), 0, Qt::AlignCenter);
    fields->addSpacing(8);
    fields->addWidget(new QLabel("Username"));
    username = new QLineEdit;
    username->setObjectName("airWaveUser");
    fields->addWidget(username);
    fields->addWidget(new QLabel("Password"));
    password = new QLineEdit;
    password->setObjectName("airWaveSecret");
    configurePasswordField(password, PasswordKind::Controller);
    fields->addWidget(password);
    fields->addSpacing(8);
    auto *signin = new QPushButton("Sign in");
    signin->setObjectName("airWaveSignIn");
    signin->setAutoDefault(false);
    fields->addWidget(signin);
    root->addWidget(login, 1, Qt::AlignCenter);
    login->hide();
    connect(username, &QLineEdit::returnPressed, password, [this] {
        password->setFocus();
    });
    connect(password, &QLineEdit::returnPressed, signin, &QPushButton::click);
    connect(signin, &QPushButton::clicked, this, [this] {
        if (mode != Mode::SignIn || !login->isVisible() || !browser || blocked)
            return;
        if (username->text().trimmed().isEmpty() || password->text().isEmpty()) {
            status->setText("Enter your AirWave username and password.");
            return;
        }
        signIn();
    });
    pdfHost = new QWidget(pdfWindow);
    pdfHost->setObjectName("reportPreview");
    pdfHost->setAttribute(Qt::WA_NativeWindow);
    pdfHost->installEventFilter(this);
    pdfLayout->addWidget(pdfHost, 1);
    pdfHost->hide();
    host = new QWidget(this);
    host->setAttribute(Qt::WA_NativeWindow);
    host->installEventFilter(this);
    root->addWidget(host, 1);
    host->hide();
    progress = new QWidget(this);
    auto *center = new QVBoxLayout(progress);
    center->addStretch();
    phase = new QLabel;
    phase->setObjectName("panelTitle");
    center->addWidget(phase, 0, Qt::AlignCenter);
    auto *barProgress = new QProgressBar;
    barProgress->setTextVisible(false);
    barProgress->setRange(0, 0);
    barProgress->setFixedSize(240, 4);
    center->addWidget(barProgress, 0, Qt::AlignCenter);
    center->addStretch();
    root->addWidget(progress, 1);
    progress->hide();
    QTimer::singleShot(0, this, [this] {
        initialized = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
        if (initialized)
            start();
        else
            unavailable();
    });
}
ReportWindow::~ReportWindow() {
    if (browser) {
        auto done =
            Microsoft::WRL::Callback<ICoreWebView2ClearServerCertificateErrorActionsCompletedHandler>(
                [](HRESULT) -> HRESULT {
                    return S_OK;
                });
        browser->ClearServerCertificateErrorActions(done.Get());
    }
    if (download)
        download->Cancel();
    if (pdfController)
        pdfController->Close();
    pdfController.Reset();
    if (controller)
        controller->Close();
    browser.Reset();
    controller.Reset();
    if (initialized)
        CoUninitialize();
}

void chooseController(QWidget *parent) {
    QDialog picker(parent);
    picker.setObjectName("airWavePicker");
    picker.setWindowTitle("AirWave Reports");
    auto *layout = new QVBoxLayout(&picker);
    layout->setContentsMargins(24, 20, 24, 24);
    layout->setSpacing(12);
    auto *heading = new QLabel("Choose an AirWave controller");
    heading->setObjectName("panelTitle");
    heading->setAlignment(Qt::AlignCenter);
    layout->addWidget(heading);
    auto *stations = new QPushButton("Stations Casinos");
    stations->setObjectName("reportsStations");
    stations->setMinimumSize(300, 42);
    layout->addWidget(stations);
    auto *wynn = new QPushButton("Wynn && Encore  ·  Unavailable");
    wynn->setObjectName("reportsWynn");
    wynn->setMinimumHeight(42);
    wynn->setEnabled(false);
    layout->addWidget(wynn);
    QObject::connect(stations, &QPushButton::clicked, &picker, &QDialog::accept);
    if (picker.exec() != QDialog::Accepted)
        return;
    ReportWindow dialog(parent);
    dialog.exec();
}
}
