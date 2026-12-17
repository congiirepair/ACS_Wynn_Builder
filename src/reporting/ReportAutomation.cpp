#include "ReportWindow.h"
#ifdef ACS_FORM_CHECKS
#include "tests/AirWavePages.h"
#endif
#include <shlwapi.h>

namespace AirWave {
using Microsoft::WRL::Callback;

void ReportWindow::signIn() {
    LPWSTR raw = nullptr;
    if (FAILED(browser->get_Source(&raw)))
        return manual("signin");
    const QUrl source(QString::fromWCharArray(raw), QUrl::StrictMode);
    CoTaskMemFree(raw);
#if defined(ACS_FORM_CHECKS) || defined(ACS_QA_BUILD)
    const QUrl endpoint("https://stations.invalid/LOGIN");
    if (source != QUrl("about:blank"))
        return manual("signin");
#else
    const auto endpoint = stationsHome().resolved(QUrl("/LOGIN"));
    if (!allowed(source) || !allowed(endpoint) || certificateBlocked)
        return manual("signin");
#endif
    ComPtr<ICoreWebView2Environment> environment;
    ComPtr<ICoreWebView2Environment2> requests;
    if (FAILED(browser->get_Environment(&environment)) || FAILED(environment.As(&requests)))
        return manual("signin");
    QByteArray body = "destination=%2Findex.html&credential_0=";
    body += QUrl::toPercentEncoding(username->text().trimmed());
    body += "&credential_1=";
    body += QUrl::toPercentEncoding(password->text());
    password->clear();
    ComPtr<IStream> stream;
    stream.Attach(SHCreateMemStream(reinterpret_cast<const BYTE *>(body.constData()), UINT(body.size())));
    SecureZeroMemory(body.data(), size_t(body.size()));
    ComPtr<ICoreWebView2WebResourceRequest> request;
    if (!stream ||
        FAILED(requests->CreateWebResourceRequest(
            endpoint.toString(QUrl::FullyEncoded).toStdWString().c_str(), L"POST", stream.Get(),
            L"Content-Type: application/x-www-form-urlencoded\r\nCache-Control: no-store", &request)))
        return manual("signin");
    mode = Mode::SigningIn;
    steps = 0;
    elapsed.start();
    busy("Signing in…");
#ifdef ACS_FORM_CHECKS
    // Only the synthetic request can reach the in-memory test handler.
    ComPtr<IStream> posted;
    char bytes[256]{};
    ULONG count = 0;
    if (FAILED(request->get_Content(&posted)) || !posted ||
        FAILED(posted->Read(bytes, sizeof bytes, &count)) ||
        QByteArray(bytes, count) !=
            "destination=%2Findex.html&credential_0=operator%2B1&credential_1=offline%20%26%2B%3D%2F%25%C3%A9")
        return manual("signin");
    if (FAILED(posted->Seek({}, STREAM_SEEK_SET, nullptr)) ||
        FAILED(browser->NavigateWithWebResourceRequest(request.Get())))
        manual("signin");
#elif defined(ACS_QA_BUILD)
    manual("signin");
#else
    if (FAILED(browser->NavigateWithWebResourceRequest(request.Get())))
        manual("signin");
#endif
}
void ReportWindow::run(const QString &command) {
    if (!browser || blocked)
        return;
    LPWSTR raw = nullptr;
    if (FAILED(browser->get_Source(&raw)))
        return;
    const QUrl url(QString::fromWCharArray(raw), QUrl::StrictMode);
    CoTaskMemFree(raw);
#if defined(ACS_FORM_CHECKS) || defined(ACS_QA_BUILD)
    const bool offline = url == QUrl("about:blank");
#ifdef ACS_FORM_CHECKS
    if (!offline && !AirWavePages::accepts(url))
        return;
#else
    if (!offline)
        return;
#endif
#else
    const bool offline = false;
    if (!allowed(url))
        return;
#endif
    QFile source(":/airwave/AirWaveForm.js");
    if (!source.open(QIODevice::ReadOnly))
        return manual({});
    QJsonObject input = mode == Mode::Track ? tracking : draft;
    input["command"] = command;
    input["previous"] = previous;
    auto script = source.readAll();
#ifdef ACS_FORM_CHECKS
    if (!offline)
        script.replace("https://airwave.coxhn.net", "https://stations.invalid");
#endif
    const auto js = "(" + script + "\n)(" + QJsonDocument(input).toJson(QJsonDocument::Compact) +
                    (offline ? ",true)" : ",false)");
    const int current = ++generation;
    const auto callback = Callback<ICoreWebView2ExecuteScriptCompletedHandler>(
        [self = QPointer<ReportWindow>(this), current](HRESULT hr, LPCWSTR data) -> HRESULT {
            if (!self || self->generation != current)
                return S_OK;
            const auto result =
                SUCCEEDED(hr) && data
                    ? QJsonDocument::fromJson(QString::fromWCharArray(data).toUtf8()).object()
                    : QJsonObject{};
            // Return to Qt before opening any modal UI on the WebView thread.
            QTimer::singleShot(0, self, [self, current, result] {
                if (self->generation == current)
                    self->handleResult(result);
            });
            return S_OK;
        });
    if (FAILED(browser->ExecuteScript(QString::fromUtf8(js).toStdWString().c_str(), callback.Get())))
        manual({});
}

}
