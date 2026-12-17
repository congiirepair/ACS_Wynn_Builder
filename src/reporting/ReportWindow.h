#pragma once
#include "AirWaveReports.h"
#include "AirWaveCatalog.h"
#include <QTemporaryDir>
#include <QElapsedTimer>
#include <QJsonDocument>
#include <QCryptographicHash>
#include <qt_windows.h>
#include <wrl.h>
#include <WebView2.h>

namespace AirWave {
using Microsoft::WRL::ComPtr;

inline QUrl stationsHome() {
    return QUrl("https://" + QString::fromLatin1(stationsHost) + "/");
}

template <class Request> QUrl requestUrl(Request *request) {
    LPWSTR raw = nullptr;
    if (FAILED(request->get_Uri(&raw)))
        return {};
    const QUrl url(QString::fromWCharArray(raw), QUrl::StrictMode);
    CoTaskMemFree(raw);
    return url;
}

// The private browser stays hidden for all server pages. Only the locally
// downloaded PDF can be shown in the child dialog.
class ReportWindow final : public QDialog {
    QWidget *host, *pdfHost;
    QDialog *pdfWindow;
    QLabel *status, *pdfStatus;
    QPushButton *retry, *prepare, *save, *recheck, *generated;
    ReportCatalog *catalog;
    bool newReport = false;
    QSet<QByteArray> catalogPages;
    int pageRequest = 0;
    QWidget *login, *progress;
    QLabel *phase;
    QLineEdit *username, *password;
    QTemporaryDir files;
    QString pdfPath;
    QUrl preview;
    ComPtr<ICoreWebView2DownloadOperation> download;
    ComPtr<ICoreWebView2Controller> controller;
    ComPtr<ICoreWebView2Controller> pdfController;
    ComPtr<ICoreWebView2_16> browser;
    bool blocked = false;
    bool certificateBlocked = false;
    bool exporting = false;
    QUrl navigation;
    bool initialized = false;
    int generation = 0;
    int reportRun = 0;
    int missedChecks = 0;
    bool choosingRun = false;
    QJsonArray deleteQueue, sentRuns;
    bool confirmPrompt = false;
    bool applyingRemoval = false;
    int reviewPolls = 0;
    int readRetries = 0;
    QString reportPhase;
    int steps = 0;
    enum class Mode { SignIn, SigningIn, Catalog, Delete, Prepare, Fill, Track, Preview, Idle };
    Mode mode = Mode::SignIn;
    QElapsedTimer elapsed;
    QString previous, reportTitle;
    QJsonObject draft, tracking;
    void hidePages();
    void busy(const QString &label);
    void beginReport();
    bool navigateList();
    void finishCatalog(bool complete);
    void startPageTimeout();
    void browseReports(QJsonArray queue = {}, QJsonArray sent = {}, bool verify = false);
    void verifyRemoval();
    bool removeOnPage(const QJsonArray &rows);
    void readPage(const QJsonObject &result);
    void later(const QString &command, int ms);
    void trackReport(bool checkAgain = false);
    void resetActions();
    void manual(const QString &reason, const QJsonArray &issues = {});
    void dragWidget(QPointF from, QPointF to, int tick, int current);
    void handleResult(const QJsonObject &result);
    void signIn();
    void run(const QString &command);
    void checkDownload();
    bool attachPdf(ICoreWebView2Controller *view);
    void showPreview(bool ok);
    void savePdf();
    void fit();
    void fitPdf();
    bool eventFilter(QObject *obj, QEvent *event) override;
    void unavailable();
    void start();
    bool createController(ICoreWebView2Environment *env, bool pdf = false);
    void outsideSite();
    void openHome([[maybe_unused]] bool fixtureSignedIn = false);
    void connectionError();
    void certificateError(COREWEBVIEW2_WEB_ERROR_STATUS reason);
    void clearSessionDecisions();
    bool attach(ICoreWebView2Controller *view);

public:
    explicit ReportWindow(QWidget *parent);
    ~ReportWindow() override;
};
}
