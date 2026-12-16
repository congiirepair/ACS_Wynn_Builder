#include "AirWaveReports.h"
#include <QCryptographicHash>
#include <QDialog>
#include <QDateTimeEdit>
#include <QDialogButtonBox>
#include <QFile>
#include <QFormLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QListWidget>
#include <QTimeZone>
#include <QDir>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QScreen>
#include <QStandardPaths>
#include <QTimer>
#include <QVBoxLayout>
#include <qt_windows.h>
#include <wrl.h>
#include <WebView2.h>

namespace AirWave {
namespace {
using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;

// SHA-256 of the exact DER leaf supplied for Stations. This does not confer
// trust on its public key, issuer, or any other certificates it signs.
constexpr char stationsFingerprint[] =
    "5264cd89a468e1309f3b6a325f6681c845bc605ac1af2aaa3884ec2a1b228be2";

QByteArray leafFingerprint(QByteArray pem) {
    pem = pem.trimmed();
    const QByteArray begin = "-----BEGIN CERTIFICATE-----";
    const QByteArray end = "-----END CERTIFICATE-----";
    if (!pem.startsWith(begin) || !pem.endsWith(end)) return {};
    pem = pem.mid(begin.size(),pem.size()-begin.size()-end.size());
    pem.replace("\r","").replace("\n","");
    const auto der = QByteArray::fromBase64(pem,QByteArray::AbortOnBase64DecodingErrors);
    if (der.isEmpty()) return {};
    return QCryptographicHash::hash(der,QCryptographicHash::Sha256).toHex();
}

bool matchesStations(const QUrl &url, COREWEBVIEW2_WEB_ERROR_STATUS reason,
                     const QByteArray &fingerprint, qint64 now) {
    // This particular self-signed certificate lacks a DNS subjectAltName.
    // Its fixed validity interval is bound to the digest, independent of the
    // first error returned by WebView2.
    return allowed(url) && (reason == COREWEBVIEW2_WEB_ERROR_STATUS_CERTIFICATE_IS_INVALID ||
                            reason == COREWEBVIEW2_WEB_ERROR_STATUS_CERTIFICATE_COMMON_NAME_IS_INCORRECT)
        && fingerprint == stationsFingerprint
        && now >= QDateTime::fromString("2023-10-25T18:50:13Z",Qt::ISODate).toSecsSinceEpoch()
        && now < QDateTime::fromString("2028-10-25T18:50:13Z",Qt::ISODate).toSecsSinceEpoch();
}

bool verifiedException(ICoreWebView2ServerCertificateErrorDetectedEventArgs *args,
                       const QUrl &url, COREWEBVIEW2_WEB_ERROR_STATUS reason) {
    ComPtr<ICoreWebView2Certificate> leaf;
    LPWSTR pem = nullptr;
    if (FAILED(args->get_ServerCertificate(&leaf)) || !leaf || FAILED(leaf->ToPemEncoding(&pem)))
        return false;
    const auto hash = leafFingerprint(QString::fromWCharArray(pem).toLatin1());
    CoTaskMemFree(pem);
    return matchesStations(url,reason,hash,QDateTime::currentSecsSinceEpoch());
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

template<class Request>
QUrl requestUrl(Request *request) {
    LPWSTR raw = nullptr;
    if (FAILED(request->get_Uri(&raw))) return {};
    const QUrl url(QString::fromWCharArray(raw),QUrl::StrictMode);
    CoTaskMemFree(raw);
    return url;
}

// Only the report title, Pacific wall times and checked SSIDs go back to AirWave.
QJsonObject chooseReport(QWidget *parent, const QJsonObject &choices) {
    QDialog dialog(parent);
    dialog.setObjectName("airWaveSelection");
    dialog.setWindowTitle("Stations Casinos | Custom report");
    dialog.resize(500,540);
    auto *layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(20,16,20,16);
    layout->setSpacing(9);
    auto *heading = new QLabel("Client Count and Usage by SSID");
    heading->setObjectName("panelTitle");
    layout->addWidget(heading);
    auto *form = new QFormLayout;
    auto *title = new QLineEdit;
    title->setObjectName("reportTitle");
    form->addRow("Report title",title);
    auto *start = new QDateTimeEdit;
    auto *end = new QDateTimeEdit;
    const QTimeZone pacific("America/Los_Angeles");
    const auto today = QDateTime::currentDateTimeUtc().toTimeZone(pacific).date();
    for (auto *field : {start,end}) {
        field->setTimeZone(pacific);
        field->setCalendarPopup(true);
        field->setDisplayFormat("MMM d, yyyy   h:mm AP");
        field->setDateTime(QDateTime(field==start ? today.addDays(-1) : today,QTime(0,0),pacific));
    }
    form->addRow("Start (Pacific)",start);
    form->addRow("End (Pacific)",end);
    layout->addLayout(form);
    auto *search = new QLineEdit;
    search->setPlaceholderText("Search SSIDs");
    search->setClearButtonEnabled(true);
    layout->addWidget(search);
    auto *list = new QListWidget;
    list->setObjectName("reportSsids");
    list->setSelectionMode(QAbstractItemView::NoSelection);
    list->setStyleSheet("QListWidget { background:#101929; border:1px solid #34455e; }"
                        "QListWidget::item { padding:5px; }");
    const auto checked = choices.value("checked").toArray();
    for (const auto &ssid : choices.value("ssids").toArray()) {
        auto *item = new QListWidgetItem(ssid.toString(),list);
        item->setCheckState(checked.contains(ssid) ? Qt::Checked : Qt::Unchecked);
    }
    layout->addWidget(list,1);
    auto *feedback = new QLabel;
    feedback->setWordWrap(true);
    feedback->setTextFormat(Qt::PlainText);
    layout->addWidget(feedback);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    auto *fill = buttons->addButton("Fill for review",QDialogButtonBox::AcceptRole);
    fill->setObjectName("fillReport");
    layout->addWidget(buttons);
    QJsonArray selected;
    auto validate = [&] {
        selected = {};
        for (int i=0;i<list->count();++i)
            if (list->item(i)->checkState()==Qt::Checked) selected.append(list->item(i)->text());
        const bool valid = pacific.isValid() && start->dateTime() < end->dateTime();
        feedback->setText(!valid ? "Choose an end time after the start." :
            QString("%1 selected for one report").arg(selected.size()));
        fill->setEnabled(valid && !title->text().trimmed().isEmpty() && !selected.isEmpty());
    };
    QObject::connect(search,&QLineEdit::textChanged,&dialog,[list](const QString &query) {
        for (int i=0;i<list->count();++i)
            list->item(i)->setHidden(!list->item(i)->text().contains(query,Qt::CaseInsensitive));
    });
    QObject::connect(title,&QLineEdit::textChanged,&dialog,validate);
    QObject::connect(list,&QListWidget::itemChanged,&dialog,validate);
    for (auto *field : {start,end})
        QObject::connect(field,&QDateTimeEdit::dateTimeChanged,&dialog,validate);
    QObject::connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
    QObject::connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    validate();
    if (dialog.exec()!=QDialog::Accepted || !fill->isEnabled()) return {};
    return {{"title",title->text().trimmed()},{"ssids",selected},
            {"start",start->dateTime().toString("MM/dd/yyyy HH:mm")},
            {"end",end->dateTime().toString("MM/dd/yyyy HH:mm")}};
}

// The only input is the window owner. AirWave handles the sign-in directly.
// Keep the browser alive only while this modal window exists.
class ReportWindow final : public QDialog {
    QWidget *host;
    QLabel *status;
    QPushButton *back, *print, *retry, *proceed;
    ComPtr<ICoreWebView2Controller> controller;
    ComPtr<ICoreWebView2_16> browser;
    bool blocked = false;
    bool certificateBlocked = false;
    bool confirmed = false;
    bool pinMatched = false;
    QUrl navigation;
    bool initialized = false;
    QPushButton *prepare, *pdf;
    int generation = 0;
    int steps = 0;
    bool guiding = false;
    QString previous, reportTitle;
    QJsonObject draft;

    void resetActions() {
        ++generation;
        proceed->hide();
        pinMatched=false;
        prepare->hide();
        print->hide();
        pdf->hide();
        print->setEnabled(false);
    }
    void manual(const QString &reason) {
        guiding = false;
        draft = {};
        prepare->show();
        static const QMap<QString,QString> hints{
            {"widgets","Drag Client Count and Usage by SSID into Selected Options, then try again."},
            {"custom","Choose Custom in a new Report Definition, then try again."},
            {"existing","Use a blank report definition. Your current title was left intact."},
            {"filter","Set the SSID filter to Selected, then try again."},
            {"ssids","Select the SSIDs manually in AirWave. The checklist could not be verified."},
            {"changed","Verify the SSIDs and dates in AirWave before submitting. No report was sent."},
            {"detail","Open a completed report to use its print or PDF link."}
        };
        status->setText(hints.value(reason,"Open Reports → Definitions → Add, or complete the form in AirWave."));
    }
    void handleResult(const QJsonObject &result) {
        const auto page = result["page"].toString();
        if (page=="advance" && guiding && ++steps<=9) {
            previous = result["step"].toString();
            const int current = generation;
            QTimer::singleShot(650,this,[this,current]{
                if (generation==current && guiding)
                    run(previous=="verify" ? "verify" : "prepare");
            });
            return;
        }
        guiding = false;
        if (page=="choose") {
            const int current = generation;
            draft = chooseReport(this,result);
            if (current!=generation) { draft={}; return; }
            if (!draft.isEmpty()) {
                guiding = true;
                run("fill");
                return;
            }
            status->setText("Finish the Custom report in AirWave or prepare it again.");
        } else if (page=="review") {
            reportTitle = draft["title"].toString();
            status->setText(QString("Check %1 SSID(s) and dates, then select Add and Run.")
                            .arg(draft["ssids"].toArray().size()));
            draft = {};
            return;
        } else if (page=="detail") {
            status->setText("Verify the SSIDs and dates before printing.");
            print->setEnabled(true);
            print->show();
            pdf->show();
            return;
        } else if (page=="login") {
            status->setText("Sign in to AirWave.");
            return;
        } else if (page=="generated" || page=="pending") {
            status->setText(page=="pending" ? "Report pending. Open its title when complete." :
                             "Open the completed report for your SSIDs and dates.");
        } else if (page=="home" || page=="definitions" || page=="form") {
            status->setText("Custom report · Client Count and Usage by SSID");
        } else {
            manual(result["reason"].toString());
            return;
        }
        prepare->show();
    }
    void run(const QString &command) {
        if (!browser || blocked) return;
        LPWSTR raw=nullptr;
        if (FAILED(browser->get_Source(&raw))) return;
        const QUrl url(QString::fromWCharArray(raw),QUrl::StrictMode);
        CoTaskMemFree(raw);
#if defined(ACS_FORM_CHECKS) || defined(ACS_QA_BUILD)
        const bool offline = true;
        if (url!=QUrl("about:blank")) return;
#else
        const bool offline = false;
        if (!allowed(url)) return;
#endif
        QFile source(":/airwave/AirWaveForm.js");
        if (!source.open(QIODevice::ReadOnly)) return manual({});
        QJsonObject input = draft;
        input["command"] = command;
        input["previous"] = previous;
        if (command=="inspect") input["title"] = reportTitle;
        const auto js = "(" + source.readAll() + "\n)(" + QJsonDocument(input).toJson(QJsonDocument::Compact)
            + (offline ? ",true)" : ",false)");
        const int current = ++generation;
        const auto callback = Callback<ICoreWebView2ExecuteScriptCompletedHandler>(
            [self=QPointer<ReportWindow>(this),current](HRESULT hr,LPCWSTR data) -> HRESULT {
                if (!self || self->generation!=current) return S_OK;
                const auto result = SUCCEEDED(hr) && data ?
                    QJsonDocument::fromJson(QString::fromWCharArray(data).toUtf8()).object() : QJsonObject{};
                // Return to Qt before opening any modal UI on the WebView thread.
                QTimer::singleShot(0,self,[self,current,result]{
                    if (self->generation==current) self->handleResult(result);
                });
                return S_OK;
            });
        if (FAILED(browser->ExecuteScript(QString::fromUtf8(js).toStdWString().c_str(),callback.Get())))
            manual({});
    }


    void fit() {
        if (!controller) return;
        RECT bounds{};
        if (GetClientRect(reinterpret_cast<HWND>(host->winId()),&bounds))
            controller->put_Bounds(bounds);
    }
    bool eventFilter(QObject *obj,QEvent *event) override {
        if (obj == host && (event->type()==QEvent::Resize || event->type()==QEvent::DevicePixelRatioChange))
            fit();
        return QDialog::eventFilter(obj,event);
    }
    void unavailable() {
#if defined(ACS_FORM_CHECKS)
        qWarning("Offline WebView2 initialization failed at %s", !controller ? "startup" : "attach");
#endif
        status->setText("AirWave needs a working Microsoft Edge WebView2 Runtime. Close this window and check with IT.");
        print->setEnabled(false);
        back->setEnabled(false);
    }
    void start() {
        const auto path = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
        if (path.isEmpty()) return unavailable();
        const auto folder = QDir::toNativeSeparators(path + "/AirWave/Stations").toStdWString();
        auto ready = Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
            [self=QPointer<ReportWindow>(this)](HRESULT hr,ICoreWebView2Environment *env) -> HRESULT {
                if (self && (FAILED(hr) || !env || !self->createController(env))) self->unavailable();
                return S_OK;
            });
        if (FAILED(CreateCoreWebView2EnvironmentWithOptions(nullptr,folder.c_str(),nullptr,ready.Get())))
            unavailable();
    }
    bool createController(ICoreWebView2Environment *env) {
        ComPtr<ICoreWebView2Environment10> current;
        ComPtr<ICoreWebView2ControllerOptions> options;
        if (FAILED(env->QueryInterface(IID_PPV_ARGS(&current))) ||
            FAILED(current->CreateCoreWebView2ControllerOptions(&options)) ||
            FAILED(options->put_IsInPrivateModeEnabled(TRUE))) return false;
        auto ready = Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
            [self=QPointer<ReportWindow>(this)](HRESULT hr,ICoreWebView2Controller *view) -> HRESULT {
                if (!self) {
                    if (view) view->Close();
                    return S_OK;
                }
                if (FAILED(hr) || !view || !self->attach(view)) self->unavailable();
                return S_OK;
            });
        return SUCCEEDED(current->CreateCoreWebView2ControllerWithOptions(
            reinterpret_cast<HWND>(host->winId()),options.Get(),ready.Get()));
    }
    void outsideSite() {
        resetActions();
        guiding=false;
        blocked = true;
        status->setText("Navigation stopped. Only the Stations AirWave site is enabled.");
        retry->show();
    }
    void openHome() {
        resetActions();
        certificateBlocked=false;
        guiding=false;
        draft={};
        retry->hide();
        print->setEnabled(false);
        status->setText("Opening AirWave…");
#ifdef ACS_FORM_CHECKS
        QFile fixture(":/airwave/AirWaveFixture.html");
        if (!fixture.open(QIODevice::ReadOnly)) return unavailable();
        QFile script(":/airwave/AirWaveForm.js");
        if (!script.open(QIODevice::ReadOnly)) return unavailable();
        const auto html=QString::fromUtf8(fixture.readAll().replace("/*FORM_SCRIPT*/",script.readAll())).toStdWString();
        const HRESULT result=browser->NavigateToString(html.c_str());
#elif defined(ACS_QA_BUILD)
        const HRESULT result = browser->NavigateToString(L"<title>Offline</title><p>Offline browser check</p>");
#else
        const QUrl home("https://" + QString::fromLatin1(stationsHost) + "/");
        const HRESULT result = browser->Navigate(home.toString().toStdWString().c_str());
#endif
        if (FAILED(result)) connectionError();
    }
    void connectionError() {
        status->setText("Can’t reach Stations AirWave. Connect to the company VPN and retry.");
        print->setEnabled(false);
        retry->show();
    }
    void certificateError(COREWEBVIEW2_WEB_ERROR_STATUS reason) {
        resetActions();
        blocked = certificateBlocked = true;
        guiding = false;
        draft = {};
        controller->put_IsVisible(FALSE);
        back->setEnabled(false);
        status->setText(QString("%1 Share WebView2 code %2 and the site name with IT. Retry after correction.")
            .arg(certificateProblem(reason)).arg(int(reason)));
        retry->show();
    }
    void offerContinue() {
        pinMatched=true;
        retry->hide();
        status->setText("Self-signed certificate matches the Stations fingerprint. Continue for this window?");
        proceed->show();
    }
    void clearSessionDecisions() {
        const QPointer<ReportWindow> self(this);
        auto cleared=Callback<ICoreWebView2ClearServerCertificateErrorActionsCompletedHandler>(
            [self](HRESULT hr) -> HRESULT {
                if (!self) return S_OK;
                if (FAILED(hr)) self->unavailable();
                else self->openHome();
                return S_OK;
            });
        if (FAILED(browser->ClearServerCertificateErrorActions(cleared.Get()))) unavailable();
    }
    bool attach(ICoreWebView2Controller *view) {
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
            FAILED(settings->put_IsBuiltInErrorPageEnabled(FALSE))) return false;

        const QPointer<ReportWindow> self(this);
        EventRegistrationToken token{};
        // Cancellation can surface as a generic network failure. Handle the
        // certificate here regardless of NavigationCompleted event order.
        // Continue starts a fresh GET and checks the leaf again.
        auto certificate = Callback<ICoreWebView2ServerCertificateErrorDetectedEventHandler>(
            [self](ICoreWebView2*,ICoreWebView2ServerCertificateErrorDetectedEventArgs *args) -> HRESULT {
                COREWEBVIEW2_WEB_ERROR_STATUS reason = COREWEBVIEW2_WEB_ERROR_STATUS_UNKNOWN;
                LPWSTR raw = nullptr;
                if (!self || FAILED(args->get_ErrorStatus(&reason)) || FAILED(args->get_RequestUri(&raw)))
                    return args->put_Action(COREWEBVIEW2_SERVER_CERTIFICATE_ERROR_ACTION_CANCEL);
                const QUrl url(QString::fromWCharArray(raw),QUrl::StrictMode);
                CoTaskMemFree(raw);
                const bool match = allowed(url) && verifiedException(args,url,reason);
                if (!match || !self->confirmed) {
                    const HRESULT denied = args->put_Action(COREWEBVIEW2_SERVER_CERTIFICATE_ERROR_ACTION_CANCEL);
                    if (allowed(url) && url.matches(self->navigation,QUrl::RemoveFragment)) {
                        self->certificateError(reason);
                        if (match && SUCCEEDED(denied)) self->offerContinue();
                    }
                    return denied;
                }
                const HRESULT accepted = args->put_Action(COREWEBVIEW2_SERVER_CERTIFICATE_ERROR_ACTION_ALWAYS_ALLOW);
                if (SUCCEEDED(accepted) && self->certificateBlocked) {
                    self->blocked = self->certificateBlocked = false;
                    self->retry->hide();
                    self->status->setText("Opening AirWave…");
                    self->controller->put_IsVisible(TRUE);
                }
                return accepted;
            });
        // WebView2 releases these handlers on controller Close().
        auto starting = Callback<ICoreWebView2NavigationStartingEventHandler>(
            [self](ICoreWebView2*,ICoreWebView2NavigationStartingEventArgs *args) -> HRESULT {
                const QUrl url = requestUrl(args);
                bool allow = allowed(url);
#if defined(ACS_FORM_CHECKS) || defined(ACS_QA_BUILD)
                allow = url == QUrl("about:blank") || url.scheme() == "data";
#endif
                if (!self || self->certificateBlocked || !allow) {
                    args->put_Cancel(TRUE);
                    if (self && !self->certificateBlocked) self->outsideSite();
                    return S_OK;
                }
                self->blocked = false;
                self->navigation = url;
                self->resetActions();
                if (!self->draft.isEmpty()) {
                    self->guiding=false;
                    self->draft={};
                }
                self->retry->hide();
                self->status->setText("Loading AirWave…");
                self->print->setEnabled(false);
                return S_OK;
            });
        auto popup = Callback<ICoreWebView2NewWindowRequestedEventHandler>(
            [self](ICoreWebView2*,ICoreWebView2NewWindowRequestedEventArgs *args) -> HRESULT {
                args->put_Handled(TRUE);
                if (!self || self->certificateBlocked) return S_OK;
                const QUrl url = requestUrl(args);
                if (!allowed(url)) self->outsideSite();
                else QTimer::singleShot(0,self,[self,url]{
                    self->browser->Navigate(url.toString(QUrl::FullyEncoded).toStdWString().c_str());
                });
                return S_OK;
            });
        auto completed = Callback<ICoreWebView2NavigationCompletedEventHandler>(
            [self](ICoreWebView2 *web,ICoreWebView2NavigationCompletedEventArgs *args) -> HRESULT {
                if (!self) return S_OK;
                BOOL ok = FALSE, history = FALSE;
                args->get_IsSuccess(&ok);
                web->get_CanGoBack(&history);
                if (self->blocked) return S_OK;
                self->back->setEnabled(history);
                if (ok) {
                    self->controller->put_IsVisible(TRUE);
                    self->run(self->guiding ? "prepare" : "inspect");
                } else {
                    COREWEBVIEW2_WEB_ERROR_STATUS reason = COREWEBVIEW2_WEB_ERROR_STATUS_UNKNOWN;
                    args->get_WebErrorStatus(&reason);
                    if (reason == COREWEBVIEW2_WEB_ERROR_STATUS_OPERATION_CANCELED) {
                        self->status->setText("Navigation canceled. Check for an AirWave download.");
                        self->guiding=false;
                        self->run("inspect");
                    } else if (!certificateProblem(reason).isEmpty()) {
                        self->certificateError(reason);
                    } else self->connectionError();
                }
                return S_OK;
            });
        if (FAILED(browser->add_ServerCertificateErrorDetected(certificate.Get(),&token)) ||
            FAILED(browser->add_NavigationStarting(starting.Get(),&token)) ||
            FAILED(browser->add_NewWindowRequested(popup.Get(),&token)) ||
            FAILED(browser->add_NavigationCompleted(completed.Get(),&token))) return false;
        fit();
        controller->put_IsVisible(TRUE);
#ifdef ACS_FORM_CHECKS
        const QUrl stations("https://airwave.coxhn.net/");
        const auto invalid=COREWEBVIEW2_WEB_ERROR_STATUS_CERTIFICATE_IS_INVALID;
        const auto mismatch=COREWEBVIEW2_WEB_ERROR_STATUS_CERTIFICATE_COMMON_NAME_IS_INCORRECT;
        const auto during=QDateTime::fromString("2026-12-16T00:00:00Z",Qt::ISODate).toSecsSinceEpoch();
        // Independently computed from the original Stations DER certificate.
        // Testing against the production constant itself missed a transposed digit.
        const auto pin=QByteArray::fromBase64("UmTNiaRo4TCfO2oyX2aByEW8YFrBryqqOITsKhsii+I=").toHex();
        if (!matchesStations(stations,invalid,pin,during) ||
            !matchesStations(stations,mismatch,pin,during) ||
            matchesStations(stations,invalid,pin,0) ||
            matchesStations(stations,invalid,pin,1893456000) ||
            matchesStations(stations,invalid,QByteArray(64,'0'),during) ||
            matchesStations(stations,invalid,"5264cd89a468e1309f3b6a325f6681c845bc605a1caf2aaa3884ec2a1b228be2",during) ||
            matchesStations(stations,invalid,{},during) ||
            matchesStations(QUrl("https://example.org/"),invalid,pin,during) ||
            matchesStations(QUrl("https://airwave.coxhn.net:444/"),invalid,pin,during) ||
            matchesStations(QUrl("http://airwave.coxhn.net/"),invalid,pin,during) ||
            !leafFingerprint("-----BEGIN CERTIFICATE-----\n?\n-----END CERTIFICATE-----").isEmpty())
            return false;
        // Exercise each blocked state locally before the offline report fixture.
        for (const auto failure : {COREWEBVIEW2_WEB_ERROR_STATUS_CERTIFICATE_COMMON_NAME_IS_INCORRECT,
            COREWEBVIEW2_WEB_ERROR_STATUS_CERTIFICATE_EXPIRED,
            COREWEBVIEW2_WEB_ERROR_STATUS_CLIENT_CERTIFICATE_CONTAINS_ERRORS,
            COREWEBVIEW2_WEB_ERROR_STATUS_CERTIFICATE_REVOKED,
            COREWEBVIEW2_WEB_ERROR_STATUS_CERTIFICATE_IS_INVALID}) {
            certificateError(failure);
            if (matchesStations(stations,failure,pin,during) != (failure==invalid || failure==mismatch))
                return false;
            if (!certificateBlocked || !retry->isVisible() || prepare->isVisible() ||
                proceed->isVisible() || pdf->isVisible() || print->isVisible() || certificateProblem(failure).isEmpty() ||
                !status->text().contains(QString("code %1 ").arg(int(failure)))) return false;
        }
        certificateBlocked = blocked = false;
        connectionError();
#else
        clearSessionDecisions();
#endif
        return true;
    }
public:
    explicit ReportWindow(QWidget *parent) : QDialog(parent) {
        setObjectName("stationsReports");
        setWindowTitle("Stations Casinos | AirWave Reports");
        setWindowFlag(Qt::WindowMaximizeButtonHint);
        resize(QSize(1220,820).boundedTo(screen()->availableGeometry().size()-QSize(40,80)));
        auto *root = new QVBoxLayout(this);
        root->setContentsMargins(0,0,0,0);
        root->setSpacing(0);
        auto *bar = new QHBoxLayout;
        bar->setContentsMargins(12,9,12,9);
        root->addLayout(bar);
        auto button = [this,bar](const QString &caption) {
            auto *b = new QPushButton(caption,this);
            b->setAutoDefault(false);
            bar->addWidget(b);
            return b;
        };
        back = button("Back");
        back->setEnabled(false);
        auto *site = new QLabel(stationsHost);
        site->setObjectName("panelTitle");
        bar->addWidget(site);
        status = new QLabel("Opening AirWave…");
        status->setObjectName("reportStatus");
        status->setTextInteractionFlags(Qt::TextSelectableByMouse);
        status->setWordWrap(true);
        status->setAlignment(Qt::AlignCenter);
        bar->addWidget(status,1);
        retry = button("Retry");
        retry->setObjectName("airWaveRetry");
        retry->hide();
        // Always start again at the sign-in page. Never replay a report submission.
        connect(retry,&QPushButton::clicked,this,[this] {
            if (!browser) return;
            confirmed=false;
            retry->hide();
            clearSessionDecisions();
        });
        proceed = button("Continue");
        proceed->setObjectName("airWaveContinue");
        proceed->setToolTip("Stations certificate SHA-256\n" +
            QString::fromLatin1(QByteArray::fromHex(stationsFingerprint).toHex(':').toUpper()));
        connect(proceed,&QPushButton::clicked,this,[this] {
            if (!browser || !certificateBlocked || !pinMatched) return;
            confirmed=true;
            openHome();
        });
        prepare = button("Prepare report");
        prepare->setObjectName("airWavePrepare");
        connect(prepare,&QPushButton::clicked,this,[this] {
            resetActions();
            status->setText("Preparing Custom report…");
            guiding=true;
            steps=0;
            previous.clear();
            draft={};
            run("prepare");
        });
        pdf = button("PDF export");
        pdf->setObjectName("airWavePdf");
        print = button("Print report");
        print->setObjectName("airWavePrint");
        resetActions();
        connect(button("Close"),&QPushButton::clicked,this,&QDialog::reject);
        connect(back,&QPushButton::clicked,this,[this] {
            guiding=false;
            draft={};
            if (browser) browser->GoBack();
        });
        connect(pdf,&QPushButton::clicked,this,[this] { run("pdf"); });
        connect(print,&QPushButton::clicked,this,[this] { run("print"); });
        host = new QWidget(this);
        host->setAttribute(Qt::WA_NativeWindow);
        host->installEventFilter(this);
        root->addWidget(host,1);
        QTimer::singleShot(0,this,[this] {
            initialized = SUCCEEDED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED));
            if (initialized) start(); else unavailable();
        });
    }
    ~ReportWindow() override {
        if (browser && confirmed) {
            auto done=Callback<ICoreWebView2ClearServerCertificateErrorActionsCompletedHandler>(
                [](HRESULT) -> HRESULT { return S_OK; });
            browser->ClearServerCertificateErrorActions(done.Get());
        }
        if (controller) controller->Close();
        browser.Reset();
        controller.Reset();
        if (initialized) CoUninitialize();
    }
};
}

void openStations(QWidget *parent) {
    ReportWindow dialog(parent);
    dialog.exec();
}
}
