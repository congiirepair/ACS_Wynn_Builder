#include <QTimeZone>
#include "ReportWindow.h"
#ifdef ACS_FORM_CHECKS
#include "tests/AirWavePages.h"
#endif

namespace AirWave {
using Microsoft::WRL::Callback;
// AirWave treats both dates as Pacific midnight boundaries.
static QJsonObject chooseReport(QWidget *parent, const QJsonObject &choices) {
    QDialog dialog(parent);
    dialog.setObjectName("airWaveSelection");
    dialog.setWindowTitle("Stations Casinos | Generate Report");
    dialog.resize(QSize(540, 590).boundedTo(parent->screen()->availableGeometry().size() - QSize(32, 76)));
    auto *layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(20, 16, 20, 16);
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
    for (auto *field : {start, end}) {
        field->setCalendarPopup(true);
        field->setDisplayFormat("MMM d, yyyy");
        field->setDate(field == start ? today.addDays(-1) : today);
    }
    form->addRow("Start date", start);
    form->addRow("End date", end);
    form->addRow("", new QLabel("Midnight to midnight · Pacific time"));
    layout->addLayout(form);
    auto *ranges = new QHBoxLayout;
    for (const int days : {1, 7, 30}) {
        auto *range = new QPushButton(days == 1 ? "Yesterday" : QString("Last %1 days").arg(days));
        range->setAutoDefault(false);
        ranges->addWidget(range);
        QObject::connect(range, &QPushButton::clicked, &dialog, [=] {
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
        auto *item = new QListWidgetItem(ssid.toString(), list);
        item->setCheckState(Qt::Unchecked);
    }
    layout->addWidget(list, 1);
    auto *feedback = new QLabel;
    feedback->setMaximumHeight(60);
    feedback->setWordWrap(true);
    feedback->setTextFormat(Qt::PlainText);
    layout->addWidget(feedback);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    auto *open = buttons->addButton("Open existing", QDialogButtonBox::ActionRole);
    open->setToolTip(
        "Open the latest matching report for these SSIDs and dates without running another report.");
    open->setObjectName("openExistingReport");
    open->setAutoDefault(false);
    bool existing = false;
    QObject::connect(open, &QPushButton::clicked, &dialog, [&] {
        existing = true;
        dialog.accept();
    });
    auto *fill = buttons->addButton("Generate Report", QDialogButtonBox::AcceptRole);
    fill->setAutoDefault(false);
    fill->setDefault(false);
    fill->setObjectName("fillReport");
    layout->addWidget(buttons);
    QJsonArray selected;
    QString title;
    auto validate = [&] {
        selected = {};
        for (int i = 0; i < list->count(); ++i)
            if (list->item(i)->checkState() == Qt::Checked)
                selected.append(list->item(i)->text());
        const bool valid = pacific.isValid() && start->date() < end->date();
        QStringList names;
        for (const auto &ssid : selected)
            names.append(ssid.toString());
        title = names.join(", ");
        feedback->setToolTip(title.toHtmlEscaped());
        feedback->setText(!valid            ? "Choose an end date after the start date."
                          : names.isEmpty() ? "Select at least one SSID."
                                            : QString("%1 selected · %2")
                                                  .arg(names.size())
                                                  .arg(feedback->fontMetrics().elidedText(
                                                      title, Qt::ElideRight, dialog.width() - 145)));
        fill->setEnabled(valid && !title.trimmed().isEmpty() && !selected.isEmpty());
        open->setEnabled(fill->isEnabled());
    };
    QObject::connect(search, &QLineEdit::textChanged, &dialog, [list](const QString &query) {
        for (int i = 0; i < list->count(); ++i)
            list->item(i)->setHidden(!list->item(i)->text().contains(query, Qt::CaseInsensitive));
    });
    QObject::connect(list, &QListWidget::itemChanged, &dialog, validate);
    for (auto *field : {start, end})
        QObject::connect(field, &QDateTimeEdit::dateTimeChanged, &dialog, validate);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    validate();
    if (dialog.exec() != QDialog::Accepted || !fill->isEnabled())
        return {};
    return {{"title", title},
            {"ssids", selected},
            {"existing", existing},
            {"start", start->date().toString("MM/dd/yyyy") + " 00:00"},
            {"end", end->date().toString("MM/dd/yyyy") + " 00:00"}};
}

void ReportWindow::resetActions() {
    ++generation;
    generated->hide();
    recheck->hide();
    prepare->hide();
    save->hide();
}
void ReportWindow::manual(const QString &reason, const QJsonArray &issues) {
    const bool pending = mode == Mode::Track;
    const bool preparing = mode == Mode::Prepare || mode == Mode::Fill;
    mode = Mode::Idle;
    resetActions();
    draft = {};
    hidePages();
    static const QMap<QString, QString> hints{
        {"widgetHeadings",
         "W1 · AirWave’s Available or Selected Options heading was missing or ambiguous."},
        {"widgetPanes", "W2 · Couldn’t identify both Custom Options lists."},
        {"widgetCategory", "W3 · Couldn’t locate Network Usage in Available Options."},
        {"widgetClients", "W4 · Client Count wasn’t visible under Network Usage."},
        {"widgetUsage", "W5 · Usage by SSID wasn’t visible under Network Usage."},
        {"widgetDuplicate", "W6 · More than one available widget matched."},
        {"widgetTarget", "W7 · The report widget or drop area was obscured."},
        {"widgetInput", "W8 · WebView2 couldn’t complete the widget drag."},
        {"dropClients", "W9 · AirWave didn’t add Client Count to Selected Options."},
        {"dropUsage", "W10 · AirWave didn’t add Usage by SSID to Selected Options."},
        {"widgetContents", "W11 · Selected Options has unexpected or duplicate entries."},
        {"widgetChanged", "W12 · The selected report widgets changed. Nothing was submitted."},
        {"custom", "Couldn’t open a blank Custom report."},
        {"existing", "AirWave returned a saved definition. It was left unchanged."},
        {"filterSection", "F1 · Couldn’t find Report Restrictions."},
        {"filterOption", "F2 · Couldn’t find Use selected SSIDs in Report Restrictions."},
        {"filterAmbiguous", "F3 · Found multiple SSID filters in Report Restrictions."},
        {"filterDisabled", "F4 · Use selected SSIDs is unavailable for this report."},
        {"filterChanged", "F5 · The SSID filter changed. Nothing was submitted."},
        {"ssidBoundary", "S1 · Couldn’t locate the Usage by SSID fields below the networks."},
        {"ssidEmpty", "S2 · No individual SSID checkboxes appeared."},
        {"ssidCaption", "S3 · A network checkbox had no readable name."},
        {"ssidDuplicate", "S4 · Multiple network checkboxes have the same name."},
        {"ssidHidden", "S5 · A hidden selection could include another SSID. Nothing was submitted."},
        {"ssidBulk", "S6 · Couldn’t verify Select All against the individual networks."},
        {"ssidDisabled", "S7 · A network checkbox is disabled."},
        {"ssidScope", "S8 · A checkbox belongs to another form."},
        {"ssidMismatch", "S9 · AirWave changed the selected networks. Nothing was submitted."},
        {"changed", "The selection or dates changed. Nothing was submitted."},
        {"delivery", "Couldn’t verify scheduling, email and export were off. Nothing was submitted."},
        {"dates", "Couldn’t verify the report dates."},
        {"signin", "Couldn’t start the Stations sign-in request."},
        {"challenge", "AirWave requires an additional sign-in step that the app can’t complete."},
        {"access", "AirWave denied sign-in or access. Check your account before trying again."},
        {"server", "The Stations sign-in service is unavailable."},
        {"landing", "AirWave didn’t open the Reports menu after sign-in."}};
    if (pending) {
        static const QMap<QString, QString> reports{
            {"columns", "R1 · AirWave’s Generated list is missing required columns."},
            {"operator", "R2 · Couldn’t verify the signed-in report owner."},
            {"list", "R3 · No matching report found on the loaded page."},
            {"different", "R4 · Choose the exact run in Generated reports."},
            {"pending", "R5 · AirWave still shows this report as pending."},
            {"link", "R6 · The matching report title has no usable link."},
            {"time", "R7 · Couldn’t match the report ID or generation time."},
            {"detailLink", "R8 · The report link didn’t open its details."},
            {"detailTitle", "R9 · The report title didn’t match."},
            {"detailDates", "R10 · The report dates didn’t match."},
            {"detailTime", "R11 · The generation time differed from the report list."},
            {"session", "R12 · AirWave requires sign-in again."},
            {"unsure",
             "R13 · AirWave stayed on the definition form. Check Generated before running again."},
            {"pdfLink", "P1 · Couldn’t identify one PDF export link."},
            {"pdfHttp", "P2 · AirWave rejected the PDF request."},
            {"pdfInvalid", "P3 · AirWave didn’t return a complete PDF."},
            {"pdfFetch", "P4 · The PDF transfer failed."},
            {"pdfLost", "P5 · The export page changed during download."},
            {"pdf", "P6 · WebView2 couldn’t save the PDF."},
            {"site", "P7 · The export left the allowed site."}};
        if (download) {
            download->Cancel();
            download.Reset();
        }
        const auto problem = reason == "timeout" ? reportPhase : reason;
        status->setText(reports.value(problem, "R0 · Couldn’t read the AirWave report page."));
        recheck->setVisible(problem != "session" && problem != "site" && !tracking.isEmpty());
        if (problem == "session")
            retry->show();
        else
            generated->show();
        prepare->show();
    } else {
        if (preparing)
            generated->show();
        // Keep the selectable summary limited to known checks. No values,
        // site text, SSIDs or credentials are included.
        static const QMap<QString, QString> fields{{"start", "Report Start"}, {"end", "Report End"},
                                                   {"title", "Title"},        {"schedule", "Schedule"},
                                                   {"email", "Email Report"}, {"export", "Export Report"}};
        QStringList failures;
        for (const auto &item : issues) {
            const auto key = item.toString();
            const auto label = fields.value(key);
            if (!label.isEmpty())
                failures.append(label);
            else if (key != reason && key.startsWith("ssid") && hints.contains(key))
                failures.append(hints.value(key).section(' ', 0, 0));
        }
        failures.removeDuplicates();
        auto message = hints.value(reason, "Couldn’t verify the AirWave report page.");
        if (!failures.isEmpty())
            message += "\nCheck " + failures.join(", ") + ".";
        status->setText(message);
        retry->show();
    }
}
// Send input only to the embedded report view. No system cursor, window
// activation or remote debugging port. Abort on navigation or cancellation.
void ReportWindow::dragWidget(QPointF from, QPointF to, int tick, int current) {
    if (mode != Mode::Prepare || generation != current || blocked || !browser)
        return;
    // Keep the native host hidden, but allow the renderer to process
    // pointer input. A suspended renderer may never acknowledge a move.
    if (tick == 0 && (!host->isHidden() || FAILED(controller->put_IsVisible(TRUE))))
        return manual("widgetInput");
    constexpr int moves = 12;
    const bool press = tick == 1, release = tick == moves + 2;
    const auto pos = from + (to - from) * (qBound(0, tick - 1, moves) / double(moves));
    const QJsonObject event{{"type", press     ? "mousePressed"
                                     : release ? "mouseReleased"
                                               : "mouseMoved"},
                            {"x", pos.x()},
                            {"y", pos.y()},
                            {"button", tick == 0 ? "none" : "left"},
                            {"buttons", tick == 0 || release ? 0 : 1},
                            {"clickCount", press || release ? 1 : 0}};
    const auto params =
        QString::fromUtf8(QJsonDocument(event).toJson(QJsonDocument::Compact)).toStdWString();
    auto sent = Callback<ICoreWebView2CallDevToolsProtocolMethodCompletedHandler>(
        [self = QPointer<ReportWindow>(this), from, to, tick, current, release, press](HRESULT hr,
                                                                                       LPCWSTR) -> HRESULT {
            if (!self || self->generation != current || self->mode != Mode::Prepare)
                return S_OK;
            if (release)
                self->controller->put_IsVisible(FALSE);
            if (FAILED(hr))
                self->manual("widgetInput");
            else if (release)
                self->later("prepare", 850);
            else
                QTimer::singleShot(press ? 175 : 25, self, [self, from, to, tick, current] {
                    self->dragWidget(from, to, tick + 1, current);
                });
            return S_OK;
        });
    if (FAILED(
            browser->CallDevToolsProtocolMethod(L"Input.dispatchMouseEvent", params.c_str(), sent.Get())))
        manual("widgetInput");
}
void ReportWindow::handleResult(const QJsonObject &result) {
    const auto page = result["page"].toString();
    const auto reason = result["reason"].toString();
    const auto issues = result["issues"].toArray();
    if (mode == Mode::Delete) {
        confirmPrompt = false;
        if (page == "deleteSent") {
            later("checkDelete", 200);
        } else if (!applyingRemoval && page == "awaitReview") {
            // Older pages can complete immediately. Only re-read the
            // page while waiting for a delayed confirmation panel.
            if (++reviewPolls <= 12)
                later("checkDelete", 400);
            else
                verifyRemoval();
        } else if (!applyingRemoval && page == "applyReady") {
            applyingRemoval = true;
            confirmPrompt = true;
            busy("Applying report deletion…");
            run("applyDelete");
        } else if (applyingRemoval && page == "applySent") {
            const int current = generation;
            QTimer::singleShot(1500, this, [this, current] {
                if (current == generation)
                    verifyRemoval();
            });
        } else {
            deleteQueue = {};
            sentRuns = {};
            mode = Mode::Idle;
            hidePages();
            status->setText(
                reason == "deleteConflict"
                    ? "AirWave listed a conflicting report ID or title. Apply was not clicked."
                : reason == "deleteReview"
                    ? "Couldn’t identify a single report deletion action. Apply was not clicked."
                : reason == "deleteControl"
                    ? "AirWave’s Delete control was unavailable. Check Generated reports."
                    : "Couldn’t verify the selected runs. Check Generated reports.");
            generated->show();
        }
        return;
    }
    if (page == "login") {
        if (mode == Mode::Track)
            return manual("session");
        const bool failed = mode == Mode::SigningIn;
        if (failed && elapsed.elapsed() < 2500)
            return later("inspect", 500);
        mode = Mode::SignIn;
        catalog->clearRows(true);
        draft = {};
        hidePages();
        login->show();
        status->setText(failed ? "AirWave returned to sign-in. Check your account before trying again."
                               : "Stations Casinos");
        (username->text().isEmpty() ? username : password)->setFocus();
        return;
    }
    if (mode == Mode::Catalog)
        return readPage(result);
    if (mode == Mode::Track) {
        const bool locating = !exporting && !tracking.contains("completed");
        if (page == "reloadList" && locating) {
            if (!navigateList())
                manual("list");
            return;
        }
        if (page == "manual") {
            if (result["beforeSubmit"].toBool()) {
                mode = Mode::Idle;
                return manual(reason, issues);
            }
            // A page can finish navigating before its table or export links render.
            if (!exporting &&
                (reason == "columns" || reason == "operator" || reason == "pdfLink" ||
                 reason == "detailLink" || reason == "detailTitle" || reason == "detailTime" ||
                 reason == "detailDates") &&
                ++readRetries <= 6)
                return later("watch", 500);
            if (locating && (reason == "different" || reason == "columns" || reason == "operator"))
                return browseReports();
            return manual(reason);
        }
        readRetries = 0;
        if (!result["pendingId"].toString().isEmpty())
            tracking["pendingId"] = result["pendingId"];
        if (page == "ready" && !tracking.contains("completed") && result["completed"].isObject()) {
            generated->hide();
            missedChecks = 0;
            tracking["completed"] = result["completed"];
            reportPhase = "detailLink";
            busy("Opening report…");
            run("watch");
            return;
        }
        if (page == "matched" && !exporting) {
            generated->hide();
            exporting = true;
            reportPhase = "pdfFetch";
            busy("Requesting PDF…");
            run("export");
            return;
        }
        if (exporting && page == "fetching")
            return later("pdfStatus", 300);
        if (exporting && page == "pdfReady") {
            const auto blob = result["url"].toString();
            auto origin = stationsHome();
#ifdef ACS_FORM_CHECKS
            if (AirWavePages::enabled())
                origin = QUrl("https://stations.invalid/");
#endif
            if (!blob.startsWith("blob:" + origin.toString()) || blob.size() > 160)
                return manual("site");
            tracking["blob"] = blob;
            reportPhase = "pdf";
            run("saveExport");
            return;
        }
        if (page == "exporting") {
            reportPhase = "pdf";
            busy("Opening PDF…");
            return;
        }
        if ((page != "waiting" && page != "opening") || elapsed.elapsed() >= 300000)
            return manual("timeout");
        const auto progressKey = result["progress"].toString();
        if (!exporting && !tracking.contains("completed") && !progressKey.isEmpty())
            reportPhase = progressKey == "searching" || progressKey == "missing" ? "list" : progressKey;
        // Only a confirmed pending row warrants a long wait. Never relax
        // the identity checks just because a similar title is visible.
        if (locating && progressKey == "pending")
            missedChecks = 0;
        else if (locating && progressKey != "submitted" && ++missedChecks >= 3)
            return browseReports();
        if (page == "opening")
            busy("Opening report…");
        else if (progressKey == "pending")
            busy(QString("AirWave pending · %1 s").arg(elapsed.elapsed() / 1000));
        else if (progressKey == "link")
            busy("Waiting for the report link…");
        else if (progressKey == "time")
            busy("Checking report generation time…");
        else if (progressKey == "submitted")
            busy("Waiting for AirWave…");
        else if (locating)
            busy(QString("Checking Generated reports · %1 of 3").arg(missedChecks));
        else
            busy("Opening report…");
        status->setText(reportTitle);
        generated->setVisible(locating && progressKey != "submitted");
        if (!locating) {
            if (++missedChecks >= 9)
                return manual("detailLink");
            return later("watch", 1000);
        }
        later("refresh", progressKey == "pending" && elapsed.elapsed() > 15000 ? 5000 : 2000);
        return;
    }
    if (mode == Mode::SignIn || mode == Mode::SigningIn) {
        // A successful gateway response can be empty instead of redirecting.
        // Only follow it with a single GET in the same private session.
        if (mode == Mode::SigningIn && page == "loading" && navigation.path() == "/LOGIN" && steps == 0) {
            ++steps;
            const auto dest = stationsHome().resolved(QUrl("/index.html")).toString().toStdWString();
            if (FAILED(browser->Navigate(dest.c_str())))
                manual("landing");
            return;
        }
        if (page == "loading" && ++steps <= 30)
            return later("inspect", 500);
        if (page == "loading")
            return manual("landing");
        if (page == "home" || page == "definitions" || page == "form" || page == "generated") {
#ifdef ACS_FORM_CHECKS
            if (!AirWavePages::enabled())
                return beginReport();
#endif
            if (newReport)
                return beginReport();
            return browseReports();
        }
    }
    if (mode == Mode::Prepare) {
#ifdef ACS_FORM_CHECKS
        qInfo() << "Report setup" << page << reason << result["step"].toString();
#endif
        if (++steps > 45 || elapsed.elapsed() > 30000)
            return manual(reason, issues);
        if (page == "drag") {
            const auto step = result["step"].toString();
            if (step != "move:Client Count" && step != "move:Usage by SSID")
                return manual("widgetTarget");
            const QPointF from(result["x"].toDouble(-1), result["y"].toDouble(-1));
            const QPointF to(result["tx"].toDouble(-1), result["ty"].toDouble(-1));
            const QRectF viewport(0, 0, 4096, 4096);
            if (!viewport.contains(from) || !viewport.contains(to) || from.x() >= to.x())
                return manual("widgetTarget");
            previous = step;
            const int current = generation;
            QTimer::singleShot(5000, this, [this, current] {
                if (generation == current && mode == Mode::Prepare)
                    manual("widgetInput");
            });
            return dragWidget(from, to, 0, current);
        }
        if (page == "advance") {
            previous = result["step"].toString();
            if (previous == "filter")
                busy("Loading SSIDs…");
            else if (previous == "Client Count" || previous == "Usage by SSID" ||
                     previous.startsWith("drop:")) {
                busy("Selecting " + previous.section(':', -1) + "…");
                return later("prepare", 1250);
            }
            return later("prepare", 500);
        }
        if (page == "loading" ||
            (page == "manual" && (reason == "custom" || reason.startsWith("filter") ||
                                  reason.startsWith("ssid") || reason == "dates" || reason == "delivery" ||
                                  reason.startsWith("widget") || reason.startsWith("drop")))) {
            if (elapsed.elapsed() < 18000)
                return later("prepare", 500);
        }
        if (page == "choose") {
            progress->hide();
            const int current = generation;
            draft = chooseReport(this, result);
            if (current != generation) {
                draft = {};
                return;
            }
            if (draft.isEmpty()) {
                mode = Mode::Idle;
                hidePages();
                prepare->show();
                status->setText("Report canceled");
                generated->show();
                return;
            }
            if (draft["existing"].toBool())
                return trackReport();
            mode = Mode::Fill;
            busy("Checking SSIDs and dates…");
            run("fill");
            return;
        }
    }
    if (mode == Mode::Fill && page == "advance" && result["step"].toString() == "verify") {
        const int current = generation;
        QTimer::singleShot(650, this, [this, current] {
            if (current != generation || mode != Mode::Fill || draft.isEmpty())
                return;
            // Switch to read-only tracking before the click can navigate.
            trackReport();
        });
        return;
    }
    manual(reason, issues);
}
// Use the AirWave 8.2.15.2 authentication gateway. No credentials enter
// the script, URL, report draft, settings, logs or a retry callback.

}
