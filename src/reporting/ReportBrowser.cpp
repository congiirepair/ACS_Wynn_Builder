#include "ReportWindow.h"
#ifdef ACS_FORM_CHECKS
#include "tests/AirWavePages.h"
#endif
#include <shlwapi.h>
#include <QBuffer>
#include <QPdfWriter>
#include <QPainter>

namespace AirWave {
using Microsoft::WRL::Callback;
// SHA-256 of the exact DER leaf supplied for Stations. This does not confer
// trust on its public key, issuer, or any other certificates it signs.
constexpr char stationsFingerprint[] = "5264cd89a468e1309f3b6a325f6681c845bc605ac1af2aaa3884ec2a1b228be2";

QByteArray leafFingerprint(QByteArray pem) {
    pem = pem.trimmed();
    const QByteArray begin = "-----BEGIN CERTIFICATE-----";
    const QByteArray end = "-----END CERTIFICATE-----";
    if (!pem.startsWith(begin) || !pem.endsWith(end))
        return {};
    pem = pem.mid(begin.size(), pem.size() - begin.size() - end.size());
    pem.replace("\r", "").replace("\n", "");
    const auto der = QByteArray::fromBase64(pem, QByteArray::AbortOnBase64DecodingErrors);
    if (der.isEmpty())
        return {};
    return QCryptographicHash::hash(der, QCryptographicHash::Sha256).toHex();
}

bool matchesStations(const QUrl &url, COREWEBVIEW2_WEB_ERROR_STATUS reason, const QByteArray &fingerprint,
                     qint64 now) {
    // This particular self-signed certificate lacks a DNS subjectAltName.
    // Its fixed validity interval is bound to the digest, independent of the
    // first error returned by WebView2.
    return allowed(url) &&
           (reason == COREWEBVIEW2_WEB_ERROR_STATUS_CERTIFICATE_IS_INVALID ||
            reason == COREWEBVIEW2_WEB_ERROR_STATUS_CERTIFICATE_COMMON_NAME_IS_INCORRECT) &&
           fingerprint == stationsFingerprint &&
           now >= QDateTime::fromString("2023-10-25T18:50:13Z", Qt::ISODate).toSecsSinceEpoch() &&
           now < QDateTime::fromString("2028-10-25T18:50:13Z", Qt::ISODate).toSecsSinceEpoch();
}

bool verifiedException(ICoreWebView2ServerCertificateErrorDetectedEventArgs *args, const QUrl &url,
                       COREWEBVIEW2_WEB_ERROR_STATUS reason) {
    ComPtr<ICoreWebView2Certificate> leaf;
    LPWSTR pem = nullptr;
    if (FAILED(args->get_ServerCertificate(&leaf)) || !leaf || FAILED(leaf->ToPemEncoding(&pem)))
        return false;
    const auto hash = leafFingerprint(QString::fromWCharArray(pem).toLatin1());
    CoTaskMemFree(pem);
    return matchesStations(url, reason, hash, QDateTime::currentSecsSinceEpoch());
}

// Keep the WebView2 status available even when the native error page is off.
// Status 5 covers several validation failures, including untrusted issuers.
QString certificateProblem(COREWEBVIEW2_WEB_ERROR_STATUS code) {
    switch (code) {
        case COREWEBVIEW2_WEB_ERROR_STATUS_CERTIFICATE_COMMON_NAME_IS_INCORRECT:
            return "The certificate name doesn’t match the Stations address.";
        case COREWEBVIEW2_WEB_ERROR_STATUS_CERTIFICATE_EXPIRED:
            return "The certificate has expired. Check the laptop date and time.";
        case COREWEBVIEW2_WEB_ERROR_STATUS_CLIENT_CERTIFICATE_CONTAINS_ERRORS:
            return "The client certificate on this device could not be validated.";
        case COREWEBVIEW2_WEB_ERROR_STATUS_CERTIFICATE_REVOKED:
            return "The server certificate has been revoked.";
        case COREWEBVIEW2_WEB_ERROR_STATUS_CERTIFICATE_IS_INVALID:
            return "WebView2 could not validate the server certificate.";
        default:
            return {};
    }
}

bool ReportWindow::eventFilter(QObject *obj, QEvent *event) {
    if (obj == pdfHost &&
        (event->type() == QEvent::Resize || event->type() == QEvent::DevicePixelRatioChange))
        fitPdf();
    if (obj == host && (event->type() == QEvent::Resize || event->type() == QEvent::DevicePixelRatioChange))
        fit();
    return QDialog::eventFilter(obj, event);
}
void ReportWindow::unavailable() {
#if defined(ACS_FORM_CHECKS)
    qWarning("Offline WebView2 initialization failed at %s", !controller ? "startup" : "attach");
#endif
    status->setText(
        "AirWave needs a working Microsoft Edge WebView2 Runtime. Close this window and check with IT.");
}
void ReportWindow::start() {
    const auto path = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (path.isEmpty())
        return unavailable();
    const auto folder = QDir::toNativeSeparators(path + "/AirWave/Stations").toStdWString();
    auto ready = Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
        [self = QPointer<ReportWindow>(this)](HRESULT hr, ICoreWebView2Environment *env) -> HRESULT {
            if (self && (FAILED(hr) || !env || !self->createController(env)))
                self->unavailable();
            return S_OK;
        });
    if (FAILED(CreateCoreWebView2EnvironmentWithOptions(nullptr, folder.c_str(), nullptr, ready.Get())))
        unavailable();
}
bool ReportWindow::createController(ICoreWebView2Environment *env, bool pdf) {
    ComPtr<ICoreWebView2Environment10> current;
    ComPtr<ICoreWebView2ControllerOptions> options;
    if (FAILED(env->QueryInterface(IID_PPV_ARGS(&current))) ||
        FAILED(current->CreateCoreWebView2ControllerOptions(&options)) ||
        FAILED(options->put_IsInPrivateModeEnabled(TRUE)))
        return false;
    auto ready = Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
        [self = QPointer<ReportWindow>(this), pdf,
         id = reportRun](HRESULT hr, ICoreWebView2Controller *view) -> HRESULT {
            if (!self || (pdf && (self->mode != Mode::Preview || self->reportRun != id ||
                                  self->pdfWindow->isVisible()))) {
                if (view)
                    view->Close();
                return S_OK;
            }
            if (pdf) {
                if (FAILED(hr) || !view || !self->attachPdf(view))
                    self->showPreview(false);
            } else if (FAILED(hr) || !view || !self->attach(view))
                self->unavailable();
            return S_OK;
        });
    return SUCCEEDED(current->CreateCoreWebView2ControllerWithOptions(
        reinterpret_cast<HWND>((pdf ? pdfHost : host)->winId()), options.Get(), ready.Get()));
}
void ReportWindow::outsideSite() {
    resetActions();
    hidePages();
    mode = Mode::Idle;
    blocked = true;
    status->setText("Navigation stopped. Only the Stations AirWave site is enabled.");
    retry->show();
}
void ReportWindow::openHome([[maybe_unused]] bool fixtureSignedIn) {
    resetActions();
    certificateBlocked = false;
    exporting = false;
    tracking = {};
    hidePages();
    mode = Mode::SignIn;
    steps = 0;
    previous.clear();
    reportTitle.clear();
    draft = {};
    retry->hide();
    status->setText("Stations Casinos");
    busy("Connecting to AirWave…");
#ifdef ACS_FORM_CHECKS
    QFile fixture(":/airwave/AirWaveFixture.html");
    if (!fixture.open(QIODevice::ReadOnly))
        return unavailable();
    QFile script(":/airwave/AirWaveForm.js");
    if (!script.open(QIODevice::ReadOnly))
        return unavailable();
    QByteArray pdfData;
    QBuffer buffer(&pdfData);
    buffer.open(QIODevice::WriteOnly);
    {
        QPdfWriter writer(&buffer);
        QPainter painter(&writer);
        painter.drawText(100, 500, "Offline report");
    }
    const auto html =
        QString::fromUtf8(
            fixture.readAll()
                .replace("/*FORM_SCRIPT*/", script.readAll())
                .replace("/*SIGNED_IN*/false", fixtureSignedIn ? "true" : "false")
                .replace("/*SINGLE_REPORT*/false",
                         QCoreApplication::arguments().contains("--single-report") ? "true" : "false")
                .replace("/*PDF_DATA*/", pdfData.toBase64()))
            .toStdWString();
    const HRESULT result = browser->NavigateToString(html.c_str());
#elif defined(ACS_QA_BUILD)
    const HRESULT result = browser->NavigateToString(L"<title>Offline</title><p>Offline browser check</p>");
#else
    const QUrl home = stationsHome();
    const HRESULT result = browser->Navigate(home.toString().toStdWString().c_str());
#endif
    if (FAILED(result))
        connectionError();
}
void ReportWindow::connectionError() {
    const bool pending = mode == Mode::Track;
    mode = Mode::Idle;
    hidePages();
    status->setText(
        pending ? QString("Connection lost. Check Generated for “%1” before trying again.").arg(reportTitle)
                : "Can’t reach Stations AirWave. Connect to the company VPN and retry.");
    retry->show();
}
void ReportWindow::certificateError(COREWEBVIEW2_WEB_ERROR_STATUS reason) {
    resetActions();
    blocked = certificateBlocked = true;
    mode = Mode::Idle;
    hidePages();
    draft = {};
    controller->put_IsVisible(FALSE);
    status->setText(QString("%1 Share WebView2 code %2 and the site name with IT. Retry after correction.")
                        .arg(certificateProblem(reason))
                        .arg(int(reason)));
    retry->show();
}
void ReportWindow::clearSessionDecisions() {
    const QPointer<ReportWindow> self(this);
    auto cleared = Callback<ICoreWebView2ClearServerCertificateErrorActionsCompletedHandler>(
        [self](HRESULT hr) -> HRESULT {
            if (!self)
                return S_OK;
            if (FAILED(hr))
                self->unavailable();
            else
                self->openHome();
            return S_OK;
        });
    if (FAILED(browser->ClearServerCertificateErrorActions(cleared.Get())))
        unavailable();
}
bool ReportWindow::attach(ICoreWebView2Controller *view) {
    controller = view;
    ComPtr<ICoreWebView2> core;
    ComPtr<ICoreWebView2Settings> settings;
    ComPtr<ICoreWebView2Settings4> privacy;
    if (FAILED(view->get_CoreWebView2(&core)) || FAILED(core.As(&browser)) ||
        FAILED(browser->get_Settings(&settings)) || FAILED(settings.As(&privacy)) ||
        FAILED(privacy->put_IsPasswordAutosaveEnabled(FALSE)) ||
        FAILED(privacy->put_IsGeneralAutofillEnabled(FALSE)) ||
        FAILED(settings->put_AreHostObjectsAllowed(FALSE)) ||
        FAILED(settings->put_IsWebMessageEnabled(FALSE)) ||
        FAILED(settings->put_AreDevToolsEnabled(FALSE)) ||
        FAILED(settings->put_AreDefaultScriptDialogsEnabled(FALSE)) ||
        FAILED(settings->put_IsBuiltInErrorPageEnabled(FALSE)))
        return false;

    const QPointer<ReportWindow> self(this);
    EventRegistrationToken token{};
    // Cancellation can surface as a generic network failure. Handle the
    // certificate here regardless of NavigationCompleted event order.
    // Only the exact, in-date Stations leaf qualifies for a session exception.
    auto certificate = Callback<ICoreWebView2ServerCertificateErrorDetectedEventHandler>(
        [self](ICoreWebView2 *, ICoreWebView2ServerCertificateErrorDetectedEventArgs *args) -> HRESULT {
            COREWEBVIEW2_WEB_ERROR_STATUS reason = COREWEBVIEW2_WEB_ERROR_STATUS_UNKNOWN;
            LPWSTR raw = nullptr;
            if (!self || FAILED(args->get_ErrorStatus(&reason)) || FAILED(args->get_RequestUri(&raw)))
                return args->put_Action(COREWEBVIEW2_SERVER_CERTIFICATE_ERROR_ACTION_CANCEL);
            const QUrl url(QString::fromWCharArray(raw), QUrl::StrictMode);
            CoTaskMemFree(raw);
            const bool match = allowed(url) && verifiedException(args, url, reason);
            if (!match || self->certificateBlocked) {
                const HRESULT denied =
                    args->put_Action(COREWEBVIEW2_SERVER_CERTIFICATE_ERROR_ACTION_CANCEL);
                if (allowed(url) && url.matches(self->navigation, QUrl::RemoveFragment)) {
                    self->certificateError(reason);
                }
                return denied;
            }
            return args->put_Action(COREWEBVIEW2_SERVER_CERTIFICATE_ERROR_ACTION_ALWAYS_ALLOW);
        });
    auto downloading = Callback<ICoreWebView2DownloadStartingEventHandler>(
        [self](ICoreWebView2 *, ICoreWebView2DownloadStartingEventArgs *args) -> HRESULT {
            ComPtr<ICoreWebView2DownloadOperation> operation;
            LPWSTR raw = nullptr;
            if (!self || self->mode != Mode::Track || !self->exporting || self->blocked || self->download ||
                !self->files.isValid() || FAILED(args->get_DownloadOperation(&operation)) || !operation ||
                FAILED(operation->get_Uri(&raw)))
                return args->put_Cancel(TRUE);
            const QUrl uri(QString::fromWCharArray(raw), QUrl::StrictMode);
            CoTaskMemFree(raw);
            bool accept = allowed(uri);
#ifdef ACS_FORM_CHECKS
            accept = (!AirWavePages::enabled() && uri.scheme() == "blob") || AirWavePages::accepts(uri);
#endif
            if (self->tracking.contains("blob"))
                accept = uri == QUrl(self->tracking["blob"].toString(), QUrl::StrictMode);
            const auto path = self->files.filePath("report-" + QString::number(self->generation) + ".pdf");
            if (!accept || FAILED(args->put_Handled(TRUE)) ||
                FAILED(args->put_ResultFilePath(QDir::toNativeSeparators(path).toStdWString().c_str())))
                return args->put_Cancel(TRUE);
            self->download = operation;
            self->pdfPath = path;
            ++self->generation;
            self->busy("Opening PDF…");
            QTimer::singleShot(200, self, [self] {
                self->checkDownload();
            });
            return S_OK;
        });
    // WebView2 releases these handlers on controller Close().
    auto starting = Callback<ICoreWebView2NavigationStartingEventHandler>(
        [self](ICoreWebView2 *, ICoreWebView2NavigationStartingEventArgs *args) -> HRESULT {
            const QUrl url = requestUrl(args);
            bool allow = allowed(url);
#if defined(ACS_FORM_CHECKS) || defined(ACS_QA_BUILD)
            allow = url == QUrl("about:blank") || url.scheme() == "data";
#ifdef ACS_FORM_CHECKS
            allow = allow || AirWavePages::accepts(url) ||
                    (self && self->mode == Mode::SigningIn &&
                     (url == QUrl("https://stations.invalid/LOGIN") ||
                      url == QUrl("https://stations.invalid/index.html")));
#endif
#endif
            if (self && self->mode == Mode::Preview) {
                return args->put_Cancel(TRUE);
            }
            if (!self || self->certificateBlocked || !allow) {
                args->put_Cancel(TRUE);
                if (self && !self->certificateBlocked)
                    self->outsideSite();
                return S_OK;
            }
            self->blocked = false;
            self->navigation = url;
            self->resetActions();
            if (self->mode == Mode::Catalog || self->mode == Mode::Delete)
                return S_OK;
            if (self->mode == Mode::Track && !self->exporting && !self->tracking.contains("completed") &&
                url.path() == "/reports_list") {
                return S_OK;
            }
            if (self->mode == Mode::Fill)
                self->mode = Mode::Idle;
            self->draft = {};
            self->retry->hide();
            self->status->setText("Loading AirWave…");
            self->busy("Loading…");
            return S_OK;
        });
    auto popup = Callback<ICoreWebView2NewWindowRequestedEventHandler>(
        [self](ICoreWebView2 *, ICoreWebView2NewWindowRequestedEventArgs *args) -> HRESULT {
            args->put_Handled(TRUE);
            if (!self || self->certificateBlocked || self->mode == Mode::Preview)
                return S_OK;
            const QUrl url = requestUrl(args);
            if (!allowed(url))
                self->outsideSite();
            else
                QTimer::singleShot(0, self, [self, url] {
                    self->browser->Navigate(url.toString(QUrl::FullyEncoded).toStdWString().c_str());
                });
            return S_OK;
        });
    auto completed = Callback<ICoreWebView2NavigationCompletedEventHandler>(
        [self](ICoreWebView2 *, ICoreWebView2NavigationCompletedEventArgs *args) -> HRESULT {
            if (!self || self->blocked || self->download)
                return S_OK;
            BOOL ok = FALSE;
            args->get_IsSuccess(&ok);
            if (self->mode == Mode::Delete) {
                self->confirmPrompt = false;
                if (ok && !self->applyingRemoval)
                    self->later("checkDelete", 100);
                else {
                    if (!ok)
                        self->deleteQueue = {};
                    const int current = self->generation;
                    QTimer::singleShot(500, self, [self, current] {
                        if (self && self->generation == current)
                            self->verifyRemoval();
                    });
                }
                return S_OK;
            }
            if (self->mode == Mode::Preview)
                return S_OK;
            // WebView2 can mark an HTTP denial as an unsuccessful navigation.
            if (self->mode == Mode::SigningIn) {
                ComPtr<ICoreWebView2NavigationCompletedEventArgs2> response;
                int code = 0;
                if (SUCCEEDED(args->QueryInterface(IID_PPV_ARGS(&response))) &&
                    SUCCEEDED(response->get_HttpStatusCode(&code)) && code >= 400) {
                    self->manual(code == 401 || code == 403 ? "access" : "server");
                    self->status->setText(self->status->text() + QString(" (HTTP %1)").arg(code));
                    return S_OK;
                }
#ifdef ACS_FORM_CHECKS
                qInfo("Offline landing status %d, completed %d", code, int(ok));
                if (!AirWavePages::enabled() &&
                    self->navigation == QUrl("https://stations.invalid/index.html") && code == 200) {
                    QTimer::singleShot(0, self, [self] {
                        self->openHome(true);
                    });
                    return S_OK;
                }
#endif
            }
            if (ok) {
                self->run(self->mode == Mode::Track     ? "watch"
                          : self->mode == Mode::Catalog ? "catalog"
                          : self->mode == Mode::Prepare ? "prepare"
                                                        : "inspect");
            } else {
                COREWEBVIEW2_WEB_ERROR_STATUS reason = COREWEBVIEW2_WEB_ERROR_STATUS_UNKNOWN;
                args->get_WebErrorStatus(&reason);
                if (reason == COREWEBVIEW2_WEB_ERROR_STATUS_OPERATION_CANCELED) {
                    if (self->mode != Mode::Track)
                        self->connectionError();
                } else if (!certificateProblem(reason).isEmpty()) {
                    self->certificateError(reason);
                } else
                    self->connectionError();
            }
            return S_OK;
        });
    // Only answer the expected page prompt during the corresponding
    // Delete or Apply click for the checked Generated report IDs.
    auto prompt = Callback<
        ICoreWebView2ScriptDialogOpeningEventHandler>([self](ICoreWebView2 *,
                                                             ICoreWebView2ScriptDialogOpeningEventArgs
                                                                 *args) -> HRESULT {
        if (!self || self->mode != Mode::Delete || !self->confirmPrompt)
            return S_OK;
        self->confirmPrompt = false;
        const auto url = requestUrl(args);
        COREWEBVIEW2_SCRIPT_DIALOG_KIND kind{};
        LPWSTR raw = nullptr;
        if (url != self->navigation || (!self->applyingRemoval && url.path() != "/reports_list") ||
            FAILED(args->get_Kind(&kind)) || kind != COREWEBVIEW2_SCRIPT_DIALOG_KIND_CONFIRM ||
            FAILED(args->get_Message(&raw)))
            return S_OK;
        const auto message = QString::fromWCharArray(raw).simplified();
        CoTaskMemFree(raw);
        static const QRegularExpression confirmDelete(
            R"(^(?:are you sure you (?:want|wish) to )?delete (?:the |these |this )?(?:selected )?(?:generated )?reports?\s*\??$)",
            QRegularExpression::CaseInsensitiveOption);
        static const QRegularExpression confirmApply(
            R"(^(?:are you sure you (?:want|wish) to )?apply (?:the |these )?changes(?: now)?\s*\??$)",
            QRegularExpression::CaseInsensitiveOption);
        const auto &expected = self->applyingRemoval ? confirmApply : confirmDelete;
        return expected.match(message).hasMatch() ? args->Accept() : S_OK;
    });
    if (FAILED(browser->add_ScriptDialogOpening(prompt.Get(), &token)) ||
        FAILED(browser->add_DownloadStarting(downloading.Get(), &token)) ||
        FAILED(browser->add_ServerCertificateErrorDetected(certificate.Get(), &token)) ||
        FAILED(browser->add_NavigationStarting(starting.Get(), &token)) ||
        FAILED(browser->add_NewWindowRequested(popup.Get(), &token)) ||
        FAILED(browser->add_NavigationCompleted(completed.Get(), &token)))
        return false;
    fit();
    controller->put_IsVisible(FALSE);
#ifdef ACS_FORM_CHECKS
    // Serve only synthetic responses in memory. The first click gets a
    // denial, the second follows a redirect to a simulated landing page.
    auto fixtureResponse = Callback<ICoreWebView2WebResourceRequestedEventHandler>(
        [attempts = 0, pages = AirWavePages{}](
            ICoreWebView2 *web, ICoreWebView2WebResourceRequestedEventArgs *args) mutable -> HRESULT {
            ComPtr<ICoreWebView2Environment> env;
            ComPtr<ICoreWebView2WebResourceRequest> req;
            ComPtr<ICoreWebView2WebResourceResponse> res;
            LPWSTR raw = nullptr;
            ComPtr<ICoreWebView2_2> current;
            if (FAILED(web->QueryInterface(IID_PPV_ARGS(&current))) ||
                FAILED(current->get_Environment(&env)) || FAILED(args->get_Request(&req)) ||
                FAILED(req->get_Method(&raw)))
                return E_FAIL;
            const QString method = QString::fromWCharArray(raw);
            CoTaskMemFree(raw);
            const QUrl url = requestUrl(req.Get());
            const bool post = url.path() == "/LOGIN" && method == "POST";
            const bool landed = url.path() == "/index.html" && method == "GET" && attempts == 2;
            if (post)
                ++attempts;
            int code = landed ? 200 : post && attempts == 1 ? 403 : post && attempts == 2 ? 303 : 400;
            QByteArray html = "<html><body>Offline response</body></html>";
            QString headers =
                code == 303 ? "Location: https://stations.invalid/index.html" : "Content-Type: text/html";
            if (!post && attempts == 2 && AirWavePages::accepts(url))
                pages.serve(method, url, code, html, headers);
            ComPtr<IStream> payload;
            payload.Attach(
                SHCreateMemStream(reinterpret_cast<const BYTE *>(html.constData()), UINT(html.size())));
            if (FAILED(env->CreateWebResourceResponse(payload.Get(), code, L"Fixture",
                                                      headers.toStdWString().c_str(), &res)))
                return E_FAIL;
            return args->put_Response(res.Get());
        });
    if (FAILED(browser->AddWebResourceRequestedFilter(L"https://stations.invalid/*",
                                                      COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL)) ||
        FAILED(browser->add_WebResourceRequested(fixtureResponse.Get(), &token)))
        return false;
    const QUrl stations("https://airwave.coxhn.net/");
    const auto invalid = COREWEBVIEW2_WEB_ERROR_STATUS_CERTIFICATE_IS_INVALID;
    const auto mismatch = COREWEBVIEW2_WEB_ERROR_STATUS_CERTIFICATE_COMMON_NAME_IS_INCORRECT;
    const auto during = QDateTime::fromString("2026-12-16T00:00:00Z", Qt::ISODate).toSecsSinceEpoch();
    // Independently computed from the original Stations DER certificate.
    // Testing against the production constant itself missed a transposed digit.
    const auto pin = QByteArray::fromBase64("UmTNiaRo4TCfO2oyX2aByEW8YFrBryqqOITsKhsii+I=").toHex();
    if (!matchesStations(stations, invalid, pin, during) ||
        !matchesStations(stations, mismatch, pin, during) || matchesStations(stations, invalid, pin, 0) ||
        matchesStations(stations, invalid, pin, 1893456000) ||
        matchesStations(stations, invalid, QByteArray(64, '0'), during) ||
        matchesStations(stations, invalid,
                        "5264cd89a468e1309f3b6a325f6681c845bc605a1caf2aaa3884ec2a1b228be2", during) ||
        matchesStations(stations, invalid, {}, during) ||
        matchesStations(QUrl("https://example.org/"), invalid, pin, during) ||
        matchesStations(QUrl("https://airwave.coxhn.net:444/"), invalid, pin, during) ||
        matchesStations(QUrl("http://airwave.coxhn.net/"), invalid, pin, during) ||
        !leafFingerprint("-----BEGIN CERTIFICATE-----\n?\n-----END CERTIFICATE-----").isEmpty())
        return false;
    // Exercise each blocked state locally before the offline report fixture.
    for (const auto failure : {COREWEBVIEW2_WEB_ERROR_STATUS_CERTIFICATE_COMMON_NAME_IS_INCORRECT,
                               COREWEBVIEW2_WEB_ERROR_STATUS_CERTIFICATE_EXPIRED,
                               COREWEBVIEW2_WEB_ERROR_STATUS_CLIENT_CERTIFICATE_CONTAINS_ERRORS,
                               COREWEBVIEW2_WEB_ERROR_STATUS_CERTIFICATE_REVOKED,
                               COREWEBVIEW2_WEB_ERROR_STATUS_CERTIFICATE_IS_INVALID}) {
        certificateError(failure);
        if (matchesStations(stations, failure, pin, during) != (failure == invalid || failure == mismatch))
            return false;
        if (!certificateBlocked || !retry->isVisible() || prepare->isVisible() || save->isVisible() ||
            certificateProblem(failure).isEmpty() ||
            !status->text().contains(QString("code %1 ").arg(int(failure))))
            return false;
    }
    certificateBlocked = blocked = false;
    connectionError();
#else
    clearSessionDecisions();
#endif
    return true;
}

}
