#include "AirWaveReports.h"
#include "AirWaveCatalog.h"
#include "PasswordField.h"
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
#include <QProgressBar>
#include <QFileDialog>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QRegularExpression>
#ifdef ACS_FORM_CHECKS
#include <QPdfWriter>
#include <QPainter>
#include <QBuffer>
#include <QCoreApplication>
#include "tests/AirWavePages.h"
#endif
#include <QElapsedTimer>
#include <QPushButton>
#include <QScreen>
#include <QStandardPaths>
#include <QTimer>
#include <QVBoxLayout>
#include <qt_windows.h>
#include <shlwapi.h>
#include <wrl.h>
#include <WebView2.h>

namespace AirWave {
namespace {
using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;

QUrl stationsHome() {
    return QUrl("https://" + QString::fromLatin1(stationsHost) + "/");
}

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

// AirWave treats both dates as Pacific midnight boundaries.
QJsonObject chooseReport(QWidget *parent, const QJsonObject &choices) {
    QDialog dialog(parent);
    dialog.setObjectName("airWaveSelection");
    dialog.setWindowTitle("Stations Casinos | Generate Report");
    dialog.resize(QSize(540,590).boundedTo(parent->screen()->availableGeometry().size()-QSize(32,76)));
    auto *layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(20,16,20,16);
    layout->setSpacing(9);
    auto *heading = new QLabel("Client Count and Usage by SSID");
    heading->setObjectName("panelTitle");
    layout->addWidget(heading);
    auto *form = new QFormLayout;
    auto *start = new QDateEdit;
    auto *end = new QDateEdit;
    start->setObjectName("reportStart");
    end->setObjectName("reportEnd");
    const QTimeZone pacific("America/Los_Angeles");
    const auto today = QDateTime::currentDateTimeUtc().toTimeZone(pacific).date();
    for (auto *field : {start,end}) {
        field->setCalendarPopup(true);
        field->setDisplayFormat("MMM d, yyyy");
        field->setDate(field==start ? today.addDays(-1) : today);
    }
    form->addRow("Start date",start);
    form->addRow("End date",end);
    form->addRow("",new QLabel("Midnight to midnight · Pacific time"));
    layout->addLayout(form);
    auto *ranges = new QHBoxLayout;
    for (const int days : {1,7,30}) {
        auto *range = new QPushButton(days==1 ? "Yesterday" : QString("Last %1 days").arg(days));
        range->setAutoDefault(false);
        ranges->addWidget(range);
        QObject::connect(range,&QPushButton::clicked,&dialog,[=] {
            start->setDate(today.addDays(-days));
            end->setDate(today);
        });
    }
    layout->addLayout(ranges);
    auto *search = new QLineEdit;
    search->setPlaceholderText("Search SSIDs");
    search->setClearButtonEnabled(true);
    layout->addWidget(search);
    auto *list = new QListWidget;
    list->setObjectName("reportSsids");
    list->setSelectionMode(QAbstractItemView::NoSelection);
    list->setStyleSheet("QListWidget { background:#101929; border:1px solid #34455e; }"
                        "QListWidget::item { padding:5px; }");
    for (const auto &ssid : choices.value("ssids").toArray()) {
        auto *item = new QListWidgetItem(ssid.toString(),list);
        item->setCheckState(Qt::Unchecked);
    }
    layout->addWidget(list,1);
    auto *feedback = new QLabel;
    feedback->setMaximumHeight(60);
    feedback->setWordWrap(true);
    feedback->setTextFormat(Qt::PlainText);
    layout->addWidget(feedback);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    auto *open = buttons->addButton("Open existing",QDialogButtonBox::ActionRole);
    open->setToolTip("Open the latest matching report for these SSIDs and dates without running another report.");
    open->setObjectName("openExistingReport");
    open->setAutoDefault(false);
    bool existing=false;
    QObject::connect(open,&QPushButton::clicked,&dialog,[&] { existing=true; dialog.accept(); });
    auto *fill = buttons->addButton("Generate Report",QDialogButtonBox::AcceptRole);
    fill->setAutoDefault(false);
    fill->setDefault(false);
    fill->setObjectName("fillReport");
    layout->addWidget(buttons);
    QJsonArray selected;
    QString title;
    auto validate = [&] {
        selected = {};
        for (int i=0;i<list->count();++i)
            if (list->item(i)->checkState()==Qt::Checked) selected.append(list->item(i)->text());
        const bool valid = pacific.isValid() && start->date() < end->date();
        QStringList names;
        for (const auto &ssid : selected) names.append(ssid.toString());
        title=names.join(", ");
        feedback->setToolTip(title.toHtmlEscaped());
        feedback->setText(!valid ? "Choose an end date after the start date." :
            names.isEmpty() ? "Select at least one SSID." :
            QString("%1 selected · %2").arg(names.size()).arg(feedback->fontMetrics().elidedText(
                title, Qt::ElideRight, dialog.width()-145)));
        fill->setEnabled(valid && !title.trimmed().isEmpty() && !selected.isEmpty());
        open->setEnabled(fill->isEnabled());
    };
    QObject::connect(search,&QLineEdit::textChanged,&dialog,[list](const QString &query) {
        for (int i=0;i<list->count();++i)
            list->item(i)->setHidden(!list->item(i)->text().contains(query,Qt::CaseInsensitive));
    });
    QObject::connect(list,&QListWidget::itemChanged,&dialog,validate);
    for (auto *field : {start,end})
        QObject::connect(field,&QDateTimeEdit::dateTimeChanged,&dialog,validate);
    QObject::connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
    QObject::connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    validate();
    if (dialog.exec()!=QDialog::Accepted || !fill->isEnabled()) return {};
    return {{"title",title},{"ssids",selected},{"existing",existing},
            {"start",start->date().toString("MM/dd/yyyy")+" 00:00"},
            {"end",end->date().toString("MM/dd/yyyy")+" 00:00"}};
}

// The private browser stays hidden for all server pages. Only the locally
// downloaded PDF can be shown in the child dialog.
class ReportWindow final : public QDialog {
    QWidget *host, *pdfHost;
    QDialog *pdfWindow;
    QLabel *status, *pdfStatus;
    QPushButton *retry, *prepare, *save, *recheck, *generated;
    ReportCatalog *catalog;
    bool newReport=false;
    QSet<QByteArray> catalogPages;
    int pageRequest=0;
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
    bool confirmPrompt=false;
    bool applyingRemoval=false;
    int reviewPolls=0;
    int readRetries = 0;
    QString reportPhase;
    int steps = 0;
    enum class Mode { SignIn, SigningIn, Catalog, Delete, Prepare, Fill, Track, Preview, Idle };
    Mode mode = Mode::SignIn;
    QElapsedTimer elapsed;
    QString previous, reportTitle;
    QJsonObject draft, tracking;

    void hidePages() {
        catalog->hide();
        if (controller) controller->put_IsVisible(FALSE);
        host->hide();
        progress->hide();
        login->hide();
        password->clear();
    }

    void busy(const QString &label) {
        hidePages();
        phase->setText(label);
        progress->show();
        prepare->hide();
    }
    void beginReport() {
        resetActions();
        mode=Mode::Prepare;
        steps=0;
        previous.clear();
        draft={};
        reportTitle.clear();
        elapsed.start();
        status->setText("Stations Casinos");
        busy("Loading report options…");
        run("prepare");
    }
    bool navigateList() {
        auto list=stationsHome().resolved(QUrl("/reports_list"));
#ifdef ACS_FORM_CHECKS
        if (!AirWavePages::enabled()) return false;
        list=QUrl("https://stations.invalid/reports_list");
#elif defined(ACS_QA_BUILD)
        return false;
#endif
        list.setQuery("_="+QString::number(QDateTime::currentMSecsSinceEpoch()));
        return SUCCEEDED(browser->Navigate(list.toString().toStdWString().c_str()));
    }
    void finishCatalog(bool complete) {
        mode=Mode::Idle;
        ++generation;
        prepare->show();
        const bool all=catalog->finish(complete);
        if (!sentRuns.isEmpty() || !deleteQueue.isEmpty()) {
            bool verified=all && !sentRuns.isEmpty();
            for (const auto &run:sentRuns)
                if (catalog->containsId(run.toObject()["id"].toString())) verified=false;
            if (verified && !deleteQueue.isEmpty()) return browseReports(deleteQueue,sentRuns,false);
            status->setText(verified ? QString("Removed from Generated reports · %1").arg(sentRuns.size()) :
                "Deletion unverified. Refresh and check the selected IDs before trying again.");
            deleteQueue={};
            sentRuns={};
            catalog->show();
            progress->hide();
            return;
        }
        status->setText(!complete || !all ? "Some reports couldn’t load. Refresh to try again." :
            choosingRun ? "Select a finished run or refresh to check for updates." : "");
    }
    void startPageTimeout() {
        QTimer::singleShot(45000,this,[this,id=++pageRequest] {
            if (mode==Mode::Catalog && id==pageRequest) finishCatalog(false);
        });
    }
    void browseReports(QJsonArray queue={},QJsonArray sent={},bool verify=false) {
        confirmPrompt=false;
        deleteQueue=queue;
        sentRuns=sent;
        choosingRun=mode==Mode::Track && !tracking["browsed"].toBool();
        resetActions();
        hidePages();
        newReport=false;
        tracking={};
        draft={};
        exporting=false;
        mode=Mode::Catalog;
        catalogPages.clear();
        catalog->clearRows();
        if (choosingRun) catalog->searchTitle(reportTitle);
        if (!queue.isEmpty() || !sent.isEmpty()) {
            busy(verify ? "Checking deleted reports…" : "Checking selected reports…");
            draft["verify"]=verify;
        } else catalog->show();
        readRetries=0;
        status->setText("Loading generated reports…");
        startPageTimeout();
        if (!navigateList()) finishCatalog(false);
    }
    void verifyRemoval() {
        if (mode!=Mode::Delete) return;
        confirmPrompt=false;
        browseReports(deleteQueue,sentRuns,true);
    }
    bool removeOnPage(const QJsonArray &rows) {
        if (deleteQueue.isEmpty() || draft["verify"].toBool()) return false;
        QJsonArray batch,remaining;
        QSet<QString> ids;
        for (const auto &row:rows) ids.insert(row.toObject()["id"].toString());
        for (const auto &run:deleteQueue) {
            if (ids.contains(run.toObject()["id"].toString())) batch.append(run);
            else remaining.append(run);
        }
        if (batch.isEmpty()) return false;
        // Consume a page once, before clicking. Never replay a destructive
        // action after a missing callback, a redirect or a server refusal.
        deleteQueue=remaining;
        for (const auto &run:batch) sentRuns.append(run);
        mode=Mode::Delete;
        applyingRemoval=false;
        reviewPolls=0;
        draft={{"runs",batch}};
        confirmPrompt=true;
        busy("Checking deletion with AirWave…");
        run("deleteRuns");
        const int request=++pageRequest;
        QTimer::singleShot(30000,this,[this,request]{
            if (mode==Mode::Delete && pageRequest==request) {
                deleteQueue={};
                verifyRemoval();
            }
        });
        return true;
    }
    void readPage(const QJsonObject &result) {
        const auto page=result["page"].toString();
        if (page=="turning") return later("catalog",350);
        if (page=="catalog") {
            const auto rows=result["rows"].toArray();
            const auto hash=QCryptographicHash::hash(QJsonDocument(rows).toJson(QJsonDocument::Compact),
                QCryptographicHash::Sha256);
            const int current=result["current"].toInt();
            if ((!current || current==catalogPages.size()+1) && !catalogPages.contains(hash)) {
                readRetries=0;
                catalogPages.insert(hash);
                if (removeOnPage(rows)) return;
                catalog->append(rows,result["total"].toInt());
                if (!result["more"].toBool()) {
                    if (!deleteQueue.isEmpty() && !draft["verify"].toBool()) return finishCatalog(false);
                    return finishCatalog(true);
                }
                if (catalogPages.size()>=500) return finishCatalog(false);
                startPageTimeout();
                return later("nextPage",200);
            }
        }
        if (result["reason"].toString()=="pager" || ++readRetries>12) return finishCatalog(false);
        later("catalog",500);
    }
    void later(const QString &command,int ms) {
        const int current=generation;
        QTimer::singleShot(ms,this,[this,current,command]{
            if (current==generation) run(command);
        });
    }

    void trackReport(bool checkAgain=false) {
        if (!checkAgain) {
            reportTitle=draft["title"].toString();
            tracking=draft;
            tracking["since"]=QDateTime::currentMSecsSinceEpoch()/60000*60000;
        }
        resetActions();
        readRetries=0;
        reportPhase="searching";
        missedChecks=0;
        tracking.remove("blob");
        mode=Mode::Track;
        exporting=false;
        elapsed.start();
        QTimer::singleShot(300000,this,[this,id=++reportRun] {
            if (mode==Mode::Track && id==reportRun) manual("timeout");
        });
        if (tracking["browsed"].toBool()) {
            const QUrl link(tracking["href"].toString(),QUrl::StrictMode);
            bool valid=allowed(link);
#ifdef ACS_FORM_CHECKS
            valid=AirWavePages::accepts(link);
#elif defined(ACS_QA_BUILD)
            valid=false;
#endif
            if (!valid || link.path()=="/reports_list" || link.path()=="/LOGIN") return manual("site");
            draft={};
            reportPhase="detailLink";
            busy("Opening report…");
            if (FAILED(browser->Navigate(link.toString(QUrl::FullyEncoded).toStdWString().c_str())))
                manual("detailLink");
            return;
        }
        if (checkAgain || tracking["existing"].toBool()) {
            draft={};
            busy("Finding existing report…");
            if (!navigateList()) manual("list");
            return;
        }
        busy("Submitting report…");
        run("submit");
        draft={};
    }

    void resetActions() {
        ++generation;
        generated->hide();
        recheck->hide();
        prepare->hide();
        save->hide();
    }
    void manual(const QString &reason,const QJsonArray &issues={}) {
        const bool pending=mode==Mode::Track;
        const bool preparing=mode==Mode::Prepare || mode==Mode::Fill;
        mode=Mode::Idle;
        resetActions();
        draft={};
        hidePages();
        static const QMap<QString,QString> hints{
            {"widgetHeadings","W1 · AirWave’s Available or Selected Options heading was missing or ambiguous."},
            {"widgetPanes","W2 · Couldn’t identify both Custom Options lists."},
            {"widgetCategory","W3 · Couldn’t locate Network Usage in Available Options."},
            {"widgetClients","W4 · Client Count wasn’t visible under Network Usage."},
            {"widgetUsage","W5 · Usage by SSID wasn’t visible under Network Usage."},
            {"widgetDuplicate","W6 · More than one available widget matched."},
            {"widgetTarget","W7 · The report widget or drop area was obscured."},
            {"widgetInput","W8 · WebView2 couldn’t complete the widget drag."},
            {"dropClients","W9 · AirWave didn’t add Client Count to Selected Options."},
            {"dropUsage","W10 · AirWave didn’t add Usage by SSID to Selected Options."},
            {"widgetContents","W11 · Selected Options has unexpected or duplicate entries."},
            {"widgetChanged","W12 · The selected report widgets changed. Nothing was submitted."},
            {"custom","Couldn’t open a blank Custom report."},
            {"existing","AirWave returned a saved definition. It was left unchanged."},
            {"filterSection","F1 · Couldn’t find Report Restrictions."},
            {"filterOption","F2 · Couldn’t find Use selected SSIDs in Report Restrictions."},
            {"filterAmbiguous","F3 · Found multiple SSID filters in Report Restrictions."},
            {"filterDisabled","F4 · Use selected SSIDs is unavailable for this report."},
            {"filterChanged","F5 · The SSID filter changed. Nothing was submitted."},
            {"ssidBoundary","S1 · Couldn’t locate the Usage by SSID fields below the networks."},
            {"ssidEmpty","S2 · No individual SSID checkboxes appeared."},
            {"ssidCaption","S3 · A network checkbox had no readable name."},
            {"ssidDuplicate","S4 · Multiple network checkboxes have the same name."},
            {"ssidHidden","S5 · A hidden selection could include another SSID. Nothing was submitted."},
            {"ssidBulk","S6 · Couldn’t verify Select All against the individual networks."},
            {"ssidDisabled","S7 · A network checkbox is disabled."},
            {"ssidScope","S8 · A checkbox belongs to another form."},
            {"ssidMismatch","S9 · AirWave changed the selected networks. Nothing was submitted."},
            {"changed","The selection or dates changed. Nothing was submitted."},
            {"delivery","Couldn’t verify scheduling, email and export were off. Nothing was submitted."},
            {"dates","Couldn’t verify the report dates."},
            {"signin","Couldn’t start the Stations sign-in request."},
            {"challenge","AirWave requires an additional sign-in step that the app can’t complete."},
            {"access","AirWave denied sign-in or access. Check your account before trying again."},
            {"server","The Stations sign-in service is unavailable."},
            {"landing","AirWave didn’t open the Reports menu after sign-in."}
        };
        if (pending) {
            static const QMap<QString,QString> reports{
                {"columns","R1 · AirWave’s Generated list is missing required columns."},
                {"operator","R2 · Couldn’t verify the signed-in report owner."},
                {"list","R3 · No matching report found on the loaded page."},
                {"different","R4 · Choose the exact run in Generated reports."},
                {"pending","R5 · AirWave still shows this report as pending."},
                {"link","R6 · The matching report title has no usable link."},
                {"time","R7 · Couldn’t match the report ID or generation time."},
                {"detailLink","R8 · The report link didn’t open its details."},
                {"detailTitle","R9 · The report title didn’t match."},
                {"detailDates","R10 · The report dates didn’t match."},
                {"detailTime","R11 · The generation time differed from the report list."},
                {"session","R12 · AirWave requires sign-in again."},
                {"unsure","R13 · AirWave stayed on the definition form. Check Generated before running again."},
                {"pdfLink","P1 · Couldn’t identify one PDF export link."},
                {"pdfHttp","P2 · AirWave rejected the PDF request."},
                {"pdfInvalid","P3 · AirWave didn’t return a complete PDF."},
                {"pdfFetch","P4 · The PDF transfer failed."},
                {"pdfLost","P5 · The export page changed during download."},
                {"pdf","P6 · WebView2 couldn’t save the PDF."},
                {"site","P7 · The export left the allowed site."}
            };
            if (download) { download->Cancel(); download.Reset(); }
            const auto problem=reason=="timeout" ? reportPhase : reason;
            status->setText(reports.value(problem,"R0 · Couldn’t read the AirWave report page."));
            recheck->setVisible(problem!="session" && problem!="site" && !tracking.isEmpty());
            if (problem=="session") retry->show();
            else generated->show();
            prepare->show();
        } else {
            if (preparing) generated->show();
            // Keep the selectable summary limited to known checks. No values,
            // site text, SSIDs or credentials are included.
            static const QMap<QString,QString> fields{
                {"start","Report Start"},{"end","Report End"},{"title","Title"},
                {"schedule","Schedule"},{"email","Email Report"},{"export","Export Report"}
            };
            QStringList failures;
            for (const auto &item : issues) {
                const auto key=item.toString();
                const auto label=fields.value(key);
                if (!label.isEmpty()) failures.append(label);
                else if (key!=reason && key.startsWith("ssid") && hints.contains(key))
                    failures.append(hints.value(key).section(' ',0,0));
            }
            failures.removeDuplicates();
            auto message=hints.value(reason,"Couldn’t verify the AirWave report page.");
            if (!failures.isEmpty()) message+="\nCheck "+failures.join(", ")+".";
            status->setText(message);
            retry->show();
        }
    }
    // Send input only to the embedded report view. No system cursor, window
    // activation or remote debugging port. Abort on navigation or cancellation.
    void dragWidget(QPointF from,QPointF to,int tick,int current) {
        if (mode!=Mode::Prepare || generation!=current || blocked || !browser) return;
        // Keep the native host hidden, but allow the renderer to process
        // pointer input. A suspended renderer may never acknowledge a move.
        if (tick==0 && (!host->isHidden() || FAILED(controller->put_IsVisible(TRUE))))
            return manual("widgetInput");
        constexpr int moves=12;
        const bool press=tick==1, release=tick==moves+2;
        const auto pos=from+(to-from)*(qBound(0,tick-1,moves)/double(moves));
        const QJsonObject event{
            {"type",press ? "mousePressed" : release ? "mouseReleased" : "mouseMoved"},
            {"x",pos.x()},{"y",pos.y()},{"button",tick==0 ? "none" : "left"},
            {"buttons",tick==0 || release ? 0 : 1},{"clickCount",press || release ? 1 : 0}
        };
        const auto params=QString::fromUtf8(QJsonDocument(event).toJson(QJsonDocument::Compact)).toStdWString();
        auto sent=Callback<ICoreWebView2CallDevToolsProtocolMethodCompletedHandler>(
            [self=QPointer<ReportWindow>(this),from,to,tick,current,release,press](HRESULT hr,LPCWSTR) -> HRESULT {
                if (!self || self->generation!=current || self->mode!=Mode::Prepare) return S_OK;
                if (release) self->controller->put_IsVisible(FALSE);
                if (FAILED(hr)) self->manual("widgetInput");
                else if (release) self->later("prepare",850);
                else QTimer::singleShot(press ? 175 : 25,self,[self,from,to,tick,current]{
                    self->dragWidget(from,to,tick+1,current);
                });
                return S_OK;
            });
        if (FAILED(browser->CallDevToolsProtocolMethod(L"Input.dispatchMouseEvent",params.c_str(),sent.Get())))
            manual("widgetInput");
    }
    void handleResult(const QJsonObject &result) {
        const auto page = result["page"].toString();
        const auto reason = result["reason"].toString();
        const auto issues = result["issues"].toArray();
        if (mode==Mode::Delete) {
            confirmPrompt=false;
            if (page=="deleteSent") {
                later("checkDelete",200);
            } else if (!applyingRemoval && page=="awaitReview") {
                // Older pages can complete immediately. Only re-read the
                // page while waiting for a delayed confirmation panel.
                if (++reviewPolls<=12) later("checkDelete",400);
                else verifyRemoval();
            } else if (!applyingRemoval && page=="applyReady") {
                applyingRemoval=true;
                confirmPrompt=true;
                busy("Applying report deletion…");
                run("applyDelete");
            } else if (applyingRemoval && page=="applySent") {
                const int current=generation;
                QTimer::singleShot(1500,this,[this,current]{ if (current==generation) verifyRemoval(); });
            } else {
                deleteQueue={};
                sentRuns={};
                mode=Mode::Idle;
                hidePages();
                status->setText(reason=="deleteConflict" ?
                    "AirWave listed a conflicting report ID or title. Apply was not clicked." :
                    reason=="deleteReview" ?
                    "Couldn’t identify a single report deletion action. Apply was not clicked." :
                    reason=="deleteControl" ?
                    "AirWave’s Delete control was unavailable. Check Generated reports." :
                    "Couldn’t verify the selected runs. Check Generated reports.");
                generated->show();
            }
            return;
        }
        if (page=="login") {
            if (mode==Mode::Track) return manual("session");
            const bool failed=mode==Mode::SigningIn;
            if (failed && elapsed.elapsed()<2500) return later("inspect",500);
            mode=Mode::SignIn;
            catalog->clearRows(true);
            draft={};
            hidePages();
            login->show();
            status->setText(failed ? "AirWave returned to sign-in. Check your account before trying again." : "Stations Casinos");
            (username->text().isEmpty() ? username : password)->setFocus();
            return;
        }
        if (mode==Mode::Catalog) return readPage(result);
        if (mode==Mode::Track) {
            const bool locating=!exporting && !tracking.contains("completed");
            if (page=="reloadList" && locating) {
                if (!navigateList()) manual("list");
                return;
            }
            if (page=="manual") {
                if (result["beforeSubmit"].toBool()) {
                    mode=Mode::Idle;
                    return manual(reason,issues);
                }
                // A page can finish navigating before its table or export links render.
                if (!exporting && (reason=="columns" || reason=="operator" || reason=="pdfLink" ||
                    reason=="detailLink" || reason=="detailTitle" || reason=="detailTime" ||
                    reason=="detailDates") && ++readRetries<=6) return later("watch",500);
                if (locating && (reason=="different" || reason=="columns" || reason=="operator"))
                    return browseReports();
                return manual(reason);
            }
            readRetries=0;
            if (!result["pendingId"].toString().isEmpty()) tracking["pendingId"]=result["pendingId"];
            if (page=="ready" && !tracking.contains("completed") && result["completed"].isObject()) {
                generated->hide();
                missedChecks=0;
                tracking["completed"]=result["completed"];
                reportPhase="detailLink";
                busy("Opening report…");
                run("watch");
                return;
            }
            if (page=="matched" && !exporting) {
                generated->hide();
                exporting=true;
                reportPhase="pdfFetch";
                busy("Requesting PDF…");
                run("export");
                return;
            }
            if (exporting && page=="fetching") return later("pdfStatus",300);
            if (exporting && page=="pdfReady") {
                const auto blob=result["url"].toString();
                auto origin=stationsHome();
#ifdef ACS_FORM_CHECKS
                if (AirWavePages::enabled()) origin=QUrl("https://stations.invalid/");
#endif
                if (!blob.startsWith("blob:"+origin.toString()) || blob.size()>160) return manual("site");
                tracking["blob"]=blob;
                reportPhase="pdf";
                run("saveExport");
                return;
            }
            if (page=="exporting") { reportPhase="pdf"; busy("Opening PDF…"); return; }
            if ((page!="waiting" && page!="opening") || elapsed.elapsed()>=300000)
                return manual("timeout");
            const auto progressKey=result["progress"].toString();
            if (!exporting && !tracking.contains("completed") && !progressKey.isEmpty())
                reportPhase=progressKey=="searching" || progressKey=="missing" ? "list" : progressKey;
            // Only a confirmed pending row warrants a long wait. Never relax
            // the identity checks just because a similar title is visible.
            if (locating && progressKey=="pending") missedChecks=0;
            else if (locating && progressKey!="submitted" && ++missedChecks>=3)
                return browseReports();
            if (page=="opening") busy("Opening report…");
            else if (progressKey=="pending") busy(QString("AirWave pending · %1 s").arg(elapsed.elapsed()/1000));
            else if (progressKey=="link") busy("Waiting for the report link…");
            else if (progressKey=="time") busy("Checking report generation time…");
            else if (progressKey=="submitted") busy("Waiting for AirWave…");
            else if (locating) busy(QString("Checking Generated reports · %1 of 3").arg(missedChecks));
            else busy("Opening report…");
            status->setText(reportTitle);
            generated->setVisible(locating && progressKey!="submitted");
            if (!locating) {
                if (++missedChecks>=9) return manual("detailLink");
                return later("watch",1000);
            }
            later("refresh",progressKey=="pending" && elapsed.elapsed()>15000 ? 5000 : 2000);
            return;
        }
        if (mode==Mode::SignIn || mode==Mode::SigningIn) {
            // A successful gateway response can be empty instead of redirecting.
            // Only follow it with a single GET in the same private session.
            if (mode==Mode::SigningIn && page=="loading" && navigation.path()=="/LOGIN" && steps==0) {
                ++steps;
                const auto dest=stationsHome().resolved(QUrl("/index.html")).toString().toStdWString();
                if (FAILED(browser->Navigate(dest.c_str()))) manual("landing");
                return;
            }
            if (page=="loading" && ++steps<=30) return later("inspect",500);
            if (page=="loading") return manual("landing");
            if (page=="home" || page=="definitions" || page=="form" || page=="generated") {
#ifdef ACS_FORM_CHECKS
                if (!AirWavePages::enabled()) return beginReport();
#endif
                if (newReport) return beginReport();
                return browseReports();
            }
        }
        if (mode==Mode::Prepare) {
#ifdef ACS_FORM_CHECKS
            qInfo()<<"Report setup"<<page<<reason<<result["step"].toString();
#endif
            if (++steps>45 || elapsed.elapsed()>30000) return manual(reason,issues);
            if (page=="drag") {
                const auto step=result["step"].toString();
                if (step!="move:Client Count" && step!="move:Usage by SSID") return manual("widgetTarget");
                const QPointF from(result["x"].toDouble(-1),result["y"].toDouble(-1));
                const QPointF to(result["tx"].toDouble(-1),result["ty"].toDouble(-1));
                const QRectF viewport(0,0,4096,4096);
                if (!viewport.contains(from) || !viewport.contains(to) || from.x()>=to.x())
                    return manual("widgetTarget");
                previous=step;
                const int current=generation;
                QTimer::singleShot(5000,this,[this,current] {
                    if (generation==current && mode==Mode::Prepare) manual("widgetInput");
                });
                return dragWidget(from,to,0,current);
            }
            if (page=="advance") {
                previous=result["step"].toString();
                if (previous=="filter") busy("Loading SSIDs…");
                else if (previous=="Client Count" || previous=="Usage by SSID" || previous.startsWith("drop:")) {
                    busy("Selecting "+previous.section(':',-1)+"…");
                    return later("prepare",1250);
                }
                return later("prepare",500);
            }
            if (page=="loading" || (page=="manual" &&
                (reason=="custom" || reason.startsWith("filter") || reason.startsWith("ssid") ||
                 reason=="dates" || reason=="delivery" ||
                 reason.startsWith("widget") || reason.startsWith("drop")))) {
                if (elapsed.elapsed()<18000) return later("prepare",500);
            }
            if (page=="choose") {
                progress->hide();
                const int current=generation;
                draft=chooseReport(this,result);
                if (current!=generation) { draft={}; return; }
                if (draft.isEmpty()) {
                    mode=Mode::Idle;
                    hidePages();
                    prepare->show();
                    status->setText("Report canceled");
                    generated->show();
                    return;
                }
                if (draft["existing"].toBool()) return trackReport();
                mode=Mode::Fill;
                busy("Checking SSIDs and dates…");
                run("fill");
                return;
            }
        }
        if (mode==Mode::Fill && page=="advance" && result["step"].toString()=="verify") {
            const int current=generation;
            QTimer::singleShot(650,this,[this,current] {
                if (current!=generation || mode!=Mode::Fill || draft.isEmpty()) return;
                // Switch to read-only tracking before the click can navigate.
                trackReport();
            });
            return;
        }
        manual(reason,issues);
    }
    // Use the AirWave 8.2.15.2 authentication gateway. No credentials enter
    // the script, URL, report draft, settings, logs or a retry callback.
    void signIn() {
        LPWSTR raw=nullptr;
        if (FAILED(browser->get_Source(&raw))) return manual("signin");
        const QUrl source(QString::fromWCharArray(raw),QUrl::StrictMode);
        CoTaskMemFree(raw);
#if defined(ACS_FORM_CHECKS) || defined(ACS_QA_BUILD)
        const QUrl endpoint("https://stations.invalid/LOGIN");
        if (source!=QUrl("about:blank")) return manual("signin");
#else
        const auto endpoint=stationsHome().resolved(QUrl("/LOGIN"));
        if (!allowed(source) || !allowed(endpoint) || certificateBlocked) return manual("signin");
#endif
        ComPtr<ICoreWebView2Environment> environment;
        ComPtr<ICoreWebView2Environment2> requests;
        if (FAILED(browser->get_Environment(&environment)) || FAILED(environment.As(&requests)))
            return manual("signin");
        QByteArray body="destination=%2Findex.html&credential_0=";
        body+=QUrl::toPercentEncoding(username->text().trimmed());
        body+="&credential_1=";
        body+=QUrl::toPercentEncoding(password->text());
        password->clear();
        ComPtr<IStream> stream;
        stream.Attach(SHCreateMemStream(reinterpret_cast<const BYTE*>(body.constData()),UINT(body.size())));
        SecureZeroMemory(body.data(),size_t(body.size()));
        ComPtr<ICoreWebView2WebResourceRequest> request;
        if (!stream || FAILED(requests->CreateWebResourceRequest(
            endpoint.toString(QUrl::FullyEncoded).toStdWString().c_str(),L"POST",stream.Get(),
            L"Content-Type: application/x-www-form-urlencoded\r\nCache-Control: no-store",&request)))
            return manual("signin");
        mode=Mode::SigningIn;
        steps=0;
        elapsed.start();
        busy("Signing in…");
#ifdef ACS_FORM_CHECKS
        // Only the synthetic request can reach the in-memory test handler.
        ComPtr<IStream> posted;
        char bytes[256]{};
        ULONG count=0;
        if (FAILED(request->get_Content(&posted)) || !posted ||
            FAILED(posted->Read(bytes,sizeof bytes,&count)) ||
            QByteArray(bytes,count)!="destination=%2Findex.html&credential_0=operator%2B1&credential_1=offline%20%26%2B%3D%2F%25%C3%A9")
            return manual("signin");
        if (FAILED(posted->Seek({},STREAM_SEEK_SET,nullptr)) ||
            FAILED(browser->NavigateWithWebResourceRequest(request.Get()))) manual("signin");
#elif defined(ACS_QA_BUILD)
        manual("signin");
#else
        if (FAILED(browser->NavigateWithWebResourceRequest(request.Get()))) manual("signin");
#endif
    }
    void run(const QString &command) {
        if (!browser || blocked) return;
        LPWSTR raw=nullptr;
        if (FAILED(browser->get_Source(&raw))) return;
        const QUrl url(QString::fromWCharArray(raw),QUrl::StrictMode);
        CoTaskMemFree(raw);
#if defined(ACS_FORM_CHECKS) || defined(ACS_QA_BUILD)
        const bool offline = url==QUrl("about:blank");
#ifdef ACS_FORM_CHECKS
        if (!offline && !AirWavePages::accepts(url)) return;
#else
        if (!offline) return;
#endif
#else
        const bool offline = false;
        if (!allowed(url)) return;
#endif
        QFile source(":/airwave/AirWaveForm.js");
        if (!source.open(QIODevice::ReadOnly)) return manual({});
        QJsonObject input = mode==Mode::Track ? tracking : draft;
        input["command"] = command;
        input["previous"] = previous;
        auto script=source.readAll();
#ifdef ACS_FORM_CHECKS
        if (!offline) script.replace("https://airwave.coxhn.net","https://stations.invalid");
#endif
        const auto js = "(" + script + "\n)(" + QJsonDocument(input).toJson(QJsonDocument::Compact)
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


    void checkDownload() {
        if (!download || mode!=Mode::Track) return;
        COREWEBVIEW2_DOWNLOAD_STATE state{};
        if (FAILED(download->get_State(&state)) || state==COREWEBVIEW2_DOWNLOAD_STATE_INTERRUPTED)
            return manual("pdf");
        if (state==COREWEBVIEW2_DOWNLOAD_STATE_IN_PROGRESS) {
            QTimer::singleShot(200,this,[this]{ checkDownload(); });
            return;
        }
        download.Reset();
        QFile file(pdfPath);
        if (!file.open(QIODevice::ReadOnly) || !file.read(5).startsWith("%PDF-") ||
            !file.seek(qMax<qint64>(0,file.size()-2048)) || !file.readAll().contains("%%EOF"))
            return manual("pdfInvalid");
        file.close();
        preview=QUrl::fromLocalFile(pdfPath);
        mode=Mode::Preview;
        resetActions();
        // Give each preview its own native browser surface. Closing its HWND
        // must not tear down the authenticated report automation controller.
        ComPtr<ICoreWebView2Environment> env;
        if (FAILED(browser->get_Environment(&env)) || !createController(env.Get(),true))
            showPreview(false);
        QTimer::singleShot(20000,this,[this,id=reportRun] {
            if (id==reportRun && mode==Mode::Preview && !pdfWindow->isVisible()) showPreview(false);
        });
    }
    bool attachPdf(ICoreWebView2Controller *view) {
        pdfController=view;
        ComPtr<ICoreWebView2> pdf;
        ComPtr<ICoreWebView2Settings> settings;
        if (FAILED(view->put_IsVisible(FALSE)) || FAILED(view->get_CoreWebView2(&pdf)) ||
            FAILED(pdf->get_Settings(&settings)) || FAILED(settings->put_AreDevToolsEnabled(FALSE)) ||
            FAILED(settings->put_AreHostObjectsAllowed(FALSE)) || FAILED(settings->put_IsWebMessageEnabled(FALSE)) ||
            FAILED(settings->put_IsBuiltInErrorPageEnabled(FALSE))) return false;
        auto starting=Callback<ICoreWebView2NavigationStartingEventHandler>(
            [file=preview](ICoreWebView2*,ICoreWebView2NavigationStartingEventArgs *args)->HRESULT {
                return requestUrl(args)==file ? S_OK : args->put_Cancel(TRUE);
            });
        auto popup=Callback<ICoreWebView2NewWindowRequestedEventHandler>(
            [](ICoreWebView2*,ICoreWebView2NewWindowRequestedEventArgs *args)->HRESULT {
                return args->put_Handled(TRUE);
            });
        auto done=Callback<ICoreWebView2NavigationCompletedEventHandler>(
            [self=QPointer<ReportWindow>(this),file=preview](ICoreWebView2 *viewer,ICoreWebView2NavigationCompletedEventArgs *args)->HRESULT {
                BOOL ok=FALSE;
                LPWSTR raw=nullptr;
                const bool local=SUCCEEDED(viewer->get_Source(&raw)) && QUrl(QString::fromWCharArray(raw))==file;
                CoTaskMemFree(raw);
                if (self && local && file==self->preview) {
                    args->get_IsSuccess(&ok);
                    QTimer::singleShot(0,self,[self,file,ok]{ if (file==self->preview) self->showPreview(ok); });
                }
                return S_OK;
            });
        EventRegistrationToken token{};
        return SUCCEEDED(pdf->add_NavigationStarting(starting.Get(),&token)) &&
            SUCCEEDED(pdf->add_NewWindowRequested(popup.Get(),&token)) &&
            SUCCEEDED(pdf->add_NavigationCompleted(done.Get(),&token)) &&
            SUCCEEDED(pdf->Navigate(preview.toString(QUrl::FullyEncoded).toStdWString().c_str()));
    }
    void showPreview(bool ok) {
        if (mode!=Mode::Preview || pdfWindow->isVisible()) return;
        hidePages();
        catalog->show();
        status->setText("Stations Casinos");
        QString caption=reportTitle;
        if (tracking["browsed"].toBool()) {
            caption+=" · "+tracking["time"].toString();
            if (!tracking["id"].toString().isEmpty()) caption+=" · ID "+tracking["id"].toString();
        }
        pdfStatus->setText(ok ? caption : "Preview unavailable. Save the PDF to open it.");
        save->show();
        pdfHost->setVisible(ok);
        pdfWindow->show();
        if (ok) {
            fitPdf();
            pdfController->put_IsVisible(TRUE);
        }
    }
    void savePdf() {
        QString name=reportTitle;
        if (tracking["browsed"].toBool()) {
            name=name.left(120)+" - "+tracking["time"].toString();
            if (!tracking["id"].toString().isEmpty()) name+=" - "+tracking["id"].toString();
        }
        name.replace(QRegularExpression(R"([<>:"/\\|?*\x00-\x1f])"),"_");
        QFileDialog chooser(pdfWindow,"Save report",QString(),"PDF (*.pdf)");
        chooser.setAcceptMode(QFileDialog::AcceptSave);
        chooser.setDefaultSuffix("pdf");
        chooser.selectFile(name+".pdf");
        if (chooser.exec()!=QDialog::Accepted || chooser.selectedFiles().isEmpty()) return;
        const auto path=chooser.selectedFiles().first();
        if (!path.endsWith(".pdf",Qt::CaseInsensitive)) {
            pdfStatus->setText("Choose a filename ending in .pdf.");
            return;
        }
        QFile src(pdfPath);
        QSaveFile dest(path);
        bool ok=src.open(QIODevice::ReadOnly) && dest.open(QIODevice::WriteOnly);
        while (ok && !src.atEnd()) {
            const auto part=src.read(65536);
            ok=!part.isEmpty() && dest.write(part)==part.size();
        }
        pdfStatus->setText(ok && dest.commit() ? "PDF saved" : "Couldn’t save the PDF. Choose another location.");
    }
    void fit() {
        if (!controller) return;
        RECT bounds{};
        if (host->isHidden()) bounds={0,0,1280,800};
        else if (!GetClientRect(reinterpret_cast<HWND>(host->winId()),&bounds)) return;
        controller->put_Bounds(bounds);
    }
    void fitPdf() {
        RECT bounds{};
        if (pdfController && GetClientRect(reinterpret_cast<HWND>(pdfHost->winId()),&bounds))
            pdfController->put_Bounds(bounds);
    }
    bool eventFilter(QObject *obj,QEvent *event) override {
        if (obj == pdfHost && (event->type()==QEvent::Resize || event->type()==QEvent::DevicePixelRatioChange))
            fitPdf();
        if (obj == host && (event->type()==QEvent::Resize || event->type()==QEvent::DevicePixelRatioChange))
            fit();
        return QDialog::eventFilter(obj,event);
    }
    void unavailable() {
#if defined(ACS_FORM_CHECKS)
        qWarning("Offline WebView2 initialization failed at %s", !controller ? "startup" : "attach");
#endif
        status->setText("AirWave needs a working Microsoft Edge WebView2 Runtime. Close this window and check with IT.");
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
    bool createController(ICoreWebView2Environment *env,bool pdf=false) {
        ComPtr<ICoreWebView2Environment10> current;
        ComPtr<ICoreWebView2ControllerOptions> options;
        if (FAILED(env->QueryInterface(IID_PPV_ARGS(&current))) ||
            FAILED(current->CreateCoreWebView2ControllerOptions(&options)) ||
            FAILED(options->put_IsInPrivateModeEnabled(TRUE))) return false;
        auto ready = Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
            [self=QPointer<ReportWindow>(this),pdf,id=reportRun](HRESULT hr,ICoreWebView2Controller *view) -> HRESULT {
                if (!self || (pdf && (self->mode!=Mode::Preview || self->reportRun!=id || self->pdfWindow->isVisible()))) {
                    if (view) view->Close();
                    return S_OK;
                }
                if (pdf) {
                    if (FAILED(hr) || !view || !self->attachPdf(view)) self->showPreview(false);
                } else if (FAILED(hr) || !view || !self->attach(view)) self->unavailable();
                return S_OK;
            });
        return SUCCEEDED(current->CreateCoreWebView2ControllerWithOptions(
            reinterpret_cast<HWND>((pdf ? pdfHost : host)->winId()),options.Get(),ready.Get()));
    }
    void outsideSite() {
        resetActions();
        hidePages();
        mode=Mode::Idle;
        blocked = true;
        status->setText("Navigation stopped. Only the Stations AirWave site is enabled.");
        retry->show();
    }
    void openHome([[maybe_unused]] bool fixtureSignedIn=false) {
        resetActions();
        certificateBlocked=false;
        exporting=false;
        tracking={};
        hidePages();
        mode=Mode::SignIn;
        steps=0;
        previous.clear();
        reportTitle.clear();
        draft={};
        retry->hide();
        status->setText("Stations Casinos");
        busy("Connecting to AirWave…");
#ifdef ACS_FORM_CHECKS
        QFile fixture(":/airwave/AirWaveFixture.html");
        if (!fixture.open(QIODevice::ReadOnly)) return unavailable();
        QFile script(":/airwave/AirWaveForm.js");
        if (!script.open(QIODevice::ReadOnly)) return unavailable();
        QByteArray pdfData;
        QBuffer buffer(&pdfData);
        buffer.open(QIODevice::WriteOnly);
        {
            QPdfWriter writer(&buffer);
            QPainter painter(&writer);
            painter.drawText(100,500,"Offline report");
        }
        const auto html=QString::fromUtf8(fixture.readAll().replace("/*FORM_SCRIPT*/",script.readAll())
            .replace("/*SIGNED_IN*/false",fixtureSignedIn ? "true" : "false")
            .replace("/*SINGLE_REPORT*/false",QCoreApplication::arguments().contains("--single-report") ? "true" : "false")
            .replace("/*PDF_DATA*/",pdfData.toBase64())).toStdWString();
        const HRESULT result=browser->NavigateToString(html.c_str());
#elif defined(ACS_QA_BUILD)
        const HRESULT result = browser->NavigateToString(L"<title>Offline</title><p>Offline browser check</p>");
#else
        const QUrl home=stationsHome();
        const HRESULT result = browser->Navigate(home.toString().toStdWString().c_str());
#endif
        if (FAILED(result)) connectionError();
    }
    void connectionError() {
        const bool pending=mode==Mode::Track;
        mode=Mode::Idle;
        hidePages();
        status->setText(pending ? QString("Connection lost. Check Generated for “%1” before trying again.").arg(reportTitle)
            : "Can’t reach Stations AirWave. Connect to the company VPN and retry.");
        retry->show();
    }
    void certificateError(COREWEBVIEW2_WEB_ERROR_STATUS reason) {
        resetActions();
        blocked = certificateBlocked = true;
        mode=Mode::Idle;
        hidePages();
        draft = {};
        controller->put_IsVisible(FALSE);
        status->setText(QString("%1 Share WebView2 code %2 and the site name with IT. Retry after correction.")
            .arg(certificateProblem(reason)).arg(int(reason)));
        retry->show();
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
            FAILED(settings->put_AreDefaultScriptDialogsEnabled(FALSE)) ||
            FAILED(settings->put_IsBuiltInErrorPageEnabled(FALSE))) return false;

        const QPointer<ReportWindow> self(this);
        EventRegistrationToken token{};
        // Cancellation can surface as a generic network failure. Handle the
        // certificate here regardless of NavigationCompleted event order.
        // Only the exact, in-date Stations leaf qualifies for a session exception.
        auto certificate = Callback<ICoreWebView2ServerCertificateErrorDetectedEventHandler>(
            [self](ICoreWebView2*,ICoreWebView2ServerCertificateErrorDetectedEventArgs *args) -> HRESULT {
                COREWEBVIEW2_WEB_ERROR_STATUS reason = COREWEBVIEW2_WEB_ERROR_STATUS_UNKNOWN;
                LPWSTR raw = nullptr;
                if (!self || FAILED(args->get_ErrorStatus(&reason)) || FAILED(args->get_RequestUri(&raw)))
                    return args->put_Action(COREWEBVIEW2_SERVER_CERTIFICATE_ERROR_ACTION_CANCEL);
                const QUrl url(QString::fromWCharArray(raw),QUrl::StrictMode);
                CoTaskMemFree(raw);
                const bool match = allowed(url) && verifiedException(args,url,reason);
                if (!match || self->certificateBlocked) {
                    const HRESULT denied = args->put_Action(COREWEBVIEW2_SERVER_CERTIFICATE_ERROR_ACTION_CANCEL);
                    if (allowed(url) && url.matches(self->navigation,QUrl::RemoveFragment)) {
                        self->certificateError(reason);
                    }
                    return denied;
                }
                return args->put_Action(COREWEBVIEW2_SERVER_CERTIFICATE_ERROR_ACTION_ALWAYS_ALLOW);
            });
        auto downloading=Callback<ICoreWebView2DownloadStartingEventHandler>(
            [self](ICoreWebView2*,ICoreWebView2DownloadStartingEventArgs *args)->HRESULT {
                ComPtr<ICoreWebView2DownloadOperation> operation;
                LPWSTR raw=nullptr;
                if (!self || self->mode!=Mode::Track || !self->exporting || self->blocked || self->download ||
                    !self->files.isValid() || FAILED(args->get_DownloadOperation(&operation)) ||
                    !operation || FAILED(operation->get_Uri(&raw))) return args->put_Cancel(TRUE);
                const QUrl uri(QString::fromWCharArray(raw),QUrl::StrictMode);
                CoTaskMemFree(raw);
                bool accept=allowed(uri);
#ifdef ACS_FORM_CHECKS
                accept=(!AirWavePages::enabled() && uri.scheme()=="blob") || AirWavePages::accepts(uri);
#endif
                if (self->tracking.contains("blob"))
                    accept=uri==QUrl(self->tracking["blob"].toString(),QUrl::StrictMode);
                const auto path=self->files.filePath("report-"+QString::number(self->generation)+".pdf");
                if (!accept || FAILED(args->put_Handled(TRUE)) ||
                    FAILED(args->put_ResultFilePath(QDir::toNativeSeparators(path).toStdWString().c_str())))
                    return args->put_Cancel(TRUE);
                self->download=operation;
                self->pdfPath=path;
                ++self->generation;
                self->busy("Opening PDF…");
                QTimer::singleShot(200,self,[self]{ self->checkDownload(); });
                return S_OK;
            });
        // WebView2 releases these handlers on controller Close().
        auto starting = Callback<ICoreWebView2NavigationStartingEventHandler>(
            [self](ICoreWebView2*,ICoreWebView2NavigationStartingEventArgs *args) -> HRESULT {
                const QUrl url = requestUrl(args);
                bool allow = allowed(url);
#if defined(ACS_FORM_CHECKS) || defined(ACS_QA_BUILD)
                allow = url == QUrl("about:blank") || url.scheme() == "data";
#ifdef ACS_FORM_CHECKS
                allow = allow || AirWavePages::accepts(url) || (self && self->mode==Mode::SigningIn &&
                    (url==QUrl("https://stations.invalid/LOGIN") || url==QUrl("https://stations.invalid/index.html")));
#endif
#endif
                if (self && self->mode==Mode::Preview) {
                    return args->put_Cancel(TRUE);
                }
                if (!self || self->certificateBlocked || !allow) {
                    args->put_Cancel(TRUE);
                    if (self && !self->certificateBlocked) self->outsideSite();
                    return S_OK;
                }
                self->blocked = false;
                self->navigation = url;
                self->resetActions();
                if (self->mode==Mode::Catalog || self->mode==Mode::Delete) return S_OK;
                if (self->mode==Mode::Track && !self->exporting && !self->tracking.contains("completed")
                    && url.path()=="/reports_list") {
                    return S_OK;
                }
                if (self->mode==Mode::Fill) self->mode=Mode::Idle;
                self->draft={};
                self->retry->hide();
                self->status->setText("Loading AirWave…");
                self->busy("Loading…");
                return S_OK;
            });
        auto popup = Callback<ICoreWebView2NewWindowRequestedEventHandler>(
            [self](ICoreWebView2*,ICoreWebView2NewWindowRequestedEventArgs *args) -> HRESULT {
                args->put_Handled(TRUE);
                if (!self || self->certificateBlocked || self->mode==Mode::Preview) return S_OK;
                const QUrl url = requestUrl(args);
                if (!allowed(url)) self->outsideSite();
                else QTimer::singleShot(0,self,[self,url]{
                    self->browser->Navigate(url.toString(QUrl::FullyEncoded).toStdWString().c_str());
                });
                return S_OK;
            });
        auto completed = Callback<ICoreWebView2NavigationCompletedEventHandler>(
            [self](ICoreWebView2*,ICoreWebView2NavigationCompletedEventArgs *args) -> HRESULT {
                if (!self || self->blocked || self->download) return S_OK;
                BOOL ok = FALSE;
                args->get_IsSuccess(&ok);
                if (self->mode==Mode::Delete) {
                    self->confirmPrompt=false;
                    if (ok && !self->applyingRemoval) self->later("checkDelete",100);
                    else {
                        if (!ok) self->deleteQueue={};
                        const int current=self->generation;
                        QTimer::singleShot(500,self,[self,current]{
                            if (self && self->generation==current) self->verifyRemoval();
                        });
                    }
                    return S_OK;
                }
                if (self->mode==Mode::Preview) return S_OK;
                // WebView2 can mark an HTTP denial as an unsuccessful navigation.
                if (self->mode==Mode::SigningIn) {
                    ComPtr<ICoreWebView2NavigationCompletedEventArgs2> response;
                    int code=0;
                    if (SUCCEEDED(args->QueryInterface(IID_PPV_ARGS(&response))) &&
                        SUCCEEDED(response->get_HttpStatusCode(&code)) && code>=400) {
                        self->manual(code==401 || code==403 ? "access" : "server");
                        self->status->setText(self->status->text()+QString(" (HTTP %1)").arg(code));
                        return S_OK;
                    }
#ifdef ACS_FORM_CHECKS
                    qInfo("Offline landing status %d, completed %d",code,int(ok));
                    if (!AirWavePages::enabled() && self->navigation==QUrl("https://stations.invalid/index.html") && code==200) {
                        QTimer::singleShot(0,self,[self]{ self->openHome(true); });
                        return S_OK;
                    }
#endif
                }
                if (ok) {
                    self->run(self->mode==Mode::Track ? "watch" :
                              self->mode==Mode::Catalog ? "catalog" :
                              self->mode==Mode::Prepare ? "prepare" : "inspect");
                } else {
                    COREWEBVIEW2_WEB_ERROR_STATUS reason = COREWEBVIEW2_WEB_ERROR_STATUS_UNKNOWN;
                    args->get_WebErrorStatus(&reason);
                    if (reason == COREWEBVIEW2_WEB_ERROR_STATUS_OPERATION_CANCELED) {
                        if (self->mode!=Mode::Track) self->connectionError();
                    } else if (!certificateProblem(reason).isEmpty()) {
                        self->certificateError(reason);
                    } else self->connectionError();
                }
                return S_OK;
            });
        // Only answer the expected page prompt during the corresponding
        // Delete or Apply click for the checked Generated report IDs.
        auto prompt=Callback<ICoreWebView2ScriptDialogOpeningEventHandler>(
            [self](ICoreWebView2*,ICoreWebView2ScriptDialogOpeningEventArgs *args)->HRESULT {
                if (!self || self->mode!=Mode::Delete || !self->confirmPrompt) return S_OK;
                self->confirmPrompt=false;
                const auto url=requestUrl(args);
                COREWEBVIEW2_SCRIPT_DIALOG_KIND kind{};
                LPWSTR raw=nullptr;
                if (url!=self->navigation || (!self->applyingRemoval && url.path()!="/reports_list") ||
                    FAILED(args->get_Kind(&kind)) || kind!=COREWEBVIEW2_SCRIPT_DIALOG_KIND_CONFIRM ||
                    FAILED(args->get_Message(&raw))) return S_OK;
                const auto message=QString::fromWCharArray(raw).simplified();
                CoTaskMemFree(raw);
                static const QRegularExpression confirmDelete(
                    R"(^(?:are you sure you (?:want|wish) to )?delete (?:the |these |this )?(?:selected )?(?:generated )?reports?\s*\??$)",
                    QRegularExpression::CaseInsensitiveOption);
                static const QRegularExpression confirmApply(
                    R"(^(?:are you sure you (?:want|wish) to )?apply (?:the |these )?changes(?: now)?\s*\??$)",
                    QRegularExpression::CaseInsensitiveOption);
                const auto &expected=self->applyingRemoval ? confirmApply : confirmDelete;
                return expected.match(message).hasMatch() ? args->Accept() : S_OK;
            });
        if (FAILED(browser->add_ScriptDialogOpening(prompt.Get(),&token)) ||
            FAILED(browser->add_DownloadStarting(downloading.Get(),&token)) ||
            FAILED(browser->add_ServerCertificateErrorDetected(certificate.Get(),&token)) ||
            FAILED(browser->add_NavigationStarting(starting.Get(),&token)) ||
            FAILED(browser->add_NewWindowRequested(popup.Get(),&token)) ||
            FAILED(browser->add_NavigationCompleted(completed.Get(),&token))) return false;
        fit();
        controller->put_IsVisible(FALSE);
#ifdef ACS_FORM_CHECKS
        // Serve only synthetic responses in memory. The first click gets a
        // denial, the second follows a redirect to a simulated landing page.
        auto fixtureResponse=Callback<ICoreWebView2WebResourceRequestedEventHandler>(
            [attempts=0,pages=AirWavePages{}](ICoreWebView2 *web,ICoreWebView2WebResourceRequestedEventArgs *args) mutable -> HRESULT {
                ComPtr<ICoreWebView2Environment> env;
                ComPtr<ICoreWebView2WebResourceRequest> req;
                ComPtr<ICoreWebView2WebResourceResponse> res;
                LPWSTR raw=nullptr;
                ComPtr<ICoreWebView2_2> current;
                if (FAILED(web->QueryInterface(IID_PPV_ARGS(&current))) || FAILED(current->get_Environment(&env)) ||
                    FAILED(args->get_Request(&req)) || FAILED(req->get_Method(&raw))) return E_FAIL;
                const QString method=QString::fromWCharArray(raw);
                CoTaskMemFree(raw);
                const QUrl url=requestUrl(req.Get());
                const bool post=url.path()=="/LOGIN" && method=="POST";
                const bool landed=url.path()=="/index.html" && method=="GET" && attempts==2;
                if (post) ++attempts;
                int code=landed ? 200 : post && attempts==1 ? 403 : post && attempts==2 ? 303 : 400;
                QByteArray html="<html><body>Offline response</body></html>";
                QString headers=code==303 ? "Location: https://stations.invalid/index.html" : "Content-Type: text/html";
                if (!post && attempts==2 && AirWavePages::accepts(url))
                    pages.serve(method,url,code,html,headers);
                ComPtr<IStream> payload;
                payload.Attach(SHCreateMemStream(reinterpret_cast<const BYTE*>(html.constData()),UINT(html.size())));
                if (FAILED(env->CreateWebResourceResponse(payload.Get(),code,L"Fixture",headers.toStdWString().c_str(),&res))) return E_FAIL;
                return args->put_Response(res.Get());
            });
        if (FAILED(browser->AddWebResourceRequestedFilter(L"https://stations.invalid/*",COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL)) ||
            FAILED(browser->add_WebResourceRequested(fixtureResponse.Get(),&token))) return false;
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
                save->isVisible() || certificateProblem(failure).isEmpty() ||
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
        resize(QSize(1120,740).boundedTo(screen()->availableGeometry().size()-QSize(40,80)));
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
        bar->addWidget(status,1);
        retry = button("Retry");
        retry->setObjectName("airWaveRetry");
        retry->hide();
        // Always start again at the sign-in page. Never replay a report submission.
        connect(retry,&QPushButton::clicked,this,[this] {
            if (!browser) return;
            retry->hide();
            clearSessionDecisions();
        });
        recheck=button("Check again");
        recheck->setObjectName("airWaveRecheck");
        recheck->setToolTip("Look up this report again without submitting another definition.");
        connect(recheck,&QPushButton::clicked,this,[this] {
            if (mode==Mode::Idle && !blocked && !tracking.isEmpty()) trackReport(true);
        });
        generated=button("Generated reports");
        generated->setObjectName("browseReports");
        connect(generated,&QPushButton::clicked,this,[this]{ browseReports(); });
        prepare = button("New report");
        prepare->setObjectName("airWavePrepare");
        connect(prepare,&QPushButton::clicked,this,[this] {
            if (catalog->isVisible()) return beginReport();
            newReport=true;
            openHome();
        });
        pdfWindow=new QDialog(this);
        pdfWindow->setObjectName("airWavePdfWindow");
        pdfWindow->setWindowTitle("AirWave Report | PDF");
        pdfWindow->setWindowFlag(Qt::WindowMaximizeButtonHint);
        pdfWindow->setWindowModality(Qt::WindowModal);
        pdfWindow->resize(size());
        auto *pdfLayout=new QVBoxLayout(pdfWindow);
        auto *pdfBar=new QHBoxLayout;
        pdfLayout->addLayout(pdfBar);
        pdfStatus=new QLabel;
        pdfStatus->setObjectName("pdfStatus");
        pdfStatus->setTextFormat(Qt::PlainText);
        pdfStatus->setWordWrap(true);
        pdfBar->addWidget(pdfStatus,1);
        save=new QPushButton("Save PDF");
        save->setAutoDefault(false);
        pdfBar->addWidget(save);
        save->setObjectName("airWaveSave");
        connect(save,&QPushButton::clicked,this,[this] { savePdf(); });
        auto *closePdf=new QPushButton("Close PDF");
        closePdf->setObjectName("closePdf");
        closePdf->setAutoDefault(false);
        pdfBar->addWidget(closePdf);
        connect(closePdf,&QPushButton::clicked,pdfWindow,&QDialog::reject);
        connect(pdfWindow,&QDialog::finished,this,[this] {
            if (mode!=Mode::Preview || !isVisible()) return;
            if (pdfController) pdfController->Close();
            pdfController.Reset();
            pdfHost->hide();
            preview.clear();
            browseReports();
        });
        resetActions();
        auto *closeReports = button("Close");
        closeReports->setObjectName("closeReports");
        connect(closeReports,&QPushButton::clicked,this,&QDialog::reject);
        catalog=new ReportCatalog(this);
        catalog->hide();
        root->addWidget(catalog,1);
        connect(catalog->refresh,&QPushButton::clicked,this,[this]{browseReports();});
        connect(catalog->remove,&QPushButton::clicked,this,[this]{
            if (mode!=Mode::Idle || !catalog->isVisible()) return;
            const auto items=catalog->checked();
            if (!items.isEmpty()) browseReports(items);
        });
        connect(catalog->open,&QPushButton::clicked,this,[this]{
            if (mode!=Mode::Idle || !catalog->isVisible()) return;
            draft=catalog->selected();
            if (draft.isEmpty()) return;
            draft["browsed"]=true;
            draft["existing"]=true;
            trackReport();
        });
        login=new QWidget;
        login->setFixedWidth(340);
        auto *fields=new QVBoxLayout(login);
        fields->setSpacing(10);
        auto *heading=new QLabel("Sign in to AirWave");
        heading->setObjectName("panelTitle");
        heading->setAlignment(Qt::AlignCenter);
        fields->addWidget(heading);
        fields->addWidget(new QLabel(stationsHost),0,Qt::AlignCenter);
        fields->addSpacing(8);
        fields->addWidget(new QLabel("Username"));
        username=new QLineEdit;
        username->setObjectName("airWaveUser");
        fields->addWidget(username);
        fields->addWidget(new QLabel("Password"));
        password=new QLineEdit;
        password->setObjectName("airWaveSecret");
        configurePasswordField(password,PasswordKind::Controller);
        fields->addWidget(password);
        fields->addSpacing(8);
        auto *signin=new QPushButton("Sign in");
        signin->setObjectName("airWaveSignIn");
        signin->setAutoDefault(false);
        fields->addWidget(signin);
        root->addWidget(login,1,Qt::AlignCenter);
        login->hide();
        connect(username,&QLineEdit::returnPressed,password,[this]{ password->setFocus(); });
        connect(password,&QLineEdit::returnPressed,signin,&QPushButton::click);
        connect(signin,&QPushButton::clicked,this,[this]{
            if (mode!=Mode::SignIn || !login->isVisible() || !browser || blocked) return;
            if (username->text().trimmed().isEmpty() || password->text().isEmpty()) {
                status->setText("Enter your AirWave username and password.");
                return;
            }
            signIn();
        });
        pdfHost=new QWidget(pdfWindow);
        pdfHost->setObjectName("reportPreview");
        pdfHost->setAttribute(Qt::WA_NativeWindow);
        pdfHost->installEventFilter(this);
        pdfLayout->addWidget(pdfHost,1);
        pdfHost->hide();
        host = new QWidget(this);
        host->setAttribute(Qt::WA_NativeWindow);
        host->installEventFilter(this);
        root->addWidget(host,1);
        host->hide();
        progress=new QWidget(this);
        auto *center=new QVBoxLayout(progress);
        center->addStretch();
        phase=new QLabel;
        phase->setObjectName("panelTitle");
        center->addWidget(phase,0,Qt::AlignCenter);
        auto *barProgress=new QProgressBar;
        barProgress->setTextVisible(false);
        barProgress->setRange(0,0);
        barProgress->setFixedSize(240,4);
        center->addWidget(barProgress,0,Qt::AlignCenter);
        center->addStretch();
        root->addWidget(progress,1);
        progress->hide();
        QTimer::singleShot(0,this,[this] {
            initialized = SUCCEEDED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED));
            if (initialized) start(); else unavailable();
        });
    }
    ~ReportWindow() override {
        if (browser) {
            auto done=Callback<ICoreWebView2ClearServerCertificateErrorActionsCompletedHandler>(
                [](HRESULT) -> HRESULT { return S_OK; });
            browser->ClearServerCertificateErrorActions(done.Get());
        }
        if (download) download->Cancel();
        if (pdfController) pdfController->Close();
        pdfController.Reset();
        if (controller) controller->Close();
        browser.Reset();
        controller.Reset();
        if (initialized) CoUninitialize();
    }
};
}

void chooseController(QWidget *parent) {
    QDialog picker(parent);
    picker.setObjectName("airWavePicker");
    picker.setWindowTitle("AirWave Reports");
    auto *layout=new QVBoxLayout(&picker);
    layout->setContentsMargins(24,20,24,24);
    layout->setSpacing(12);
    auto *heading=new QLabel("Choose an AirWave controller");
    heading->setObjectName("panelTitle");
    heading->setAlignment(Qt::AlignCenter);
    layout->addWidget(heading);
    auto *stations=new QPushButton("Stations Casinos");
    stations->setObjectName("reportsStations");
    stations->setMinimumSize(300,42);
    layout->addWidget(stations);
    auto *wynn=new QPushButton("Wynn && Encore  ·  Unavailable");
    wynn->setObjectName("reportsWynn");
    wynn->setMinimumHeight(42);
    wynn->setEnabled(false);
    layout->addWidget(wynn);
    QObject::connect(stations,&QPushButton::clicked,&picker,&QDialog::accept);
    if (picker.exec()!=QDialog::Accepted) return;
    ReportWindow dialog(parent);
    dialog.exec();
}
}
