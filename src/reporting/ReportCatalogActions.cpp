#include "ReportWindow.h"
#ifdef ACS_FORM_CHECKS
#include "tests/AirWavePages.h"
#endif

namespace AirWave {
using Microsoft::WRL::Callback;

void ReportWindow::hidePages() {
    catalog->hide();
    if (controller)
        controller->put_IsVisible(FALSE);
    host->hide();
    progress->hide();
    login->hide();
    password->clear();
}

void ReportWindow::busy(const QString &label) {
    hidePages();
    phase->setText(label);
    progress->show();
    prepare->hide();
}
void ReportWindow::beginReport() {
    resetActions();
    mode = Mode::Prepare;
    steps = 0;
    previous.clear();
    draft = {};
    reportTitle.clear();
    elapsed.start();
    status->setText("Stations Casinos");
    busy("Loading report options…");
    run("prepare");
}
bool ReportWindow::navigateList() {
    auto list = stationsHome().resolved(QUrl("/reports_list"));
#ifdef ACS_FORM_CHECKS
    if (!AirWavePages::enabled())
        return false;
    list = QUrl("https://stations.invalid/reports_list");
#elif defined(ACS_QA_BUILD)
    return false;
#endif
    list.setQuery("_=" + QString::number(QDateTime::currentMSecsSinceEpoch()));
    return SUCCEEDED(browser->Navigate(list.toString().toStdWString().c_str()));
}
void ReportWindow::finishCatalog(bool complete) {
    mode = Mode::Idle;
    ++generation;
    prepare->show();
    const bool all = catalog->finish(complete);
    if (!sentRuns.isEmpty() || !deleteQueue.isEmpty()) {
        bool verified = all && !sentRuns.isEmpty();
        for (const auto &run : sentRuns)
            if (catalog->containsId(run.toObject()["id"].toString()))
                verified = false;
        if (verified && !deleteQueue.isEmpty())
            return browseReports(deleteQueue, sentRuns, false);
        status->setText(
            verified ? QString("Removed from Generated reports · %1").arg(sentRuns.size())
                     : "Deletion unverified. Refresh and check the selected IDs before trying again.");
        deleteQueue = {};
        sentRuns = {};
        catalog->show();
        progress->hide();
        return;
    }
    status->setText(!complete || !all ? "Some reports couldn’t load. Refresh to try again."
                    : choosingRun     ? "Select a finished run or refresh to check for updates."
                                      : "");
}
void ReportWindow::startPageTimeout() {
    QTimer::singleShot(45000, this, [this, id = ++pageRequest] {
        if (mode == Mode::Catalog && id == pageRequest)
            finishCatalog(false);
    });
}
void ReportWindow::browseReports(QJsonArray queue, QJsonArray sent, bool verify) {
    confirmPrompt = false;
    deleteQueue = queue;
    sentRuns = sent;
    choosingRun = mode == Mode::Track && !tracking["browsed"].toBool();
    resetActions();
    hidePages();
    newReport = false;
    tracking = {};
    draft = {};
    exporting = false;
    mode = Mode::Catalog;
    catalogPages.clear();
    catalog->clearRows();
    if (choosingRun)
        catalog->searchTitle(reportTitle);
    if (!queue.isEmpty() || !sent.isEmpty()) {
        busy(verify ? "Checking deleted reports…" : "Checking selected reports…");
        draft["verify"] = verify;
    } else
        catalog->show();
    readRetries = 0;
    status->setText("Loading generated reports…");
    startPageTimeout();
    if (!navigateList())
        finishCatalog(false);
}
void ReportWindow::verifyRemoval() {
    if (mode != Mode::Delete)
        return;
    confirmPrompt = false;
    browseReports(deleteQueue, sentRuns, true);
}
bool ReportWindow::removeOnPage(const QJsonArray &rows) {
    if (deleteQueue.isEmpty() || draft["verify"].toBool())
        return false;
    QJsonArray batch, remaining;
    QSet<QString> ids;
    for (const auto &row : rows)
        ids.insert(row.toObject()["id"].toString());
    for (const auto &run : deleteQueue) {
        if (ids.contains(run.toObject()["id"].toString()))
            batch.append(run);
        else
            remaining.append(run);
    }
    if (batch.isEmpty())
        return false;
    // Consume a page once, before clicking. Never replay a destructive
    // action after a missing callback, a redirect or a server refusal.
    deleteQueue = remaining;
    for (const auto &run : batch)
        sentRuns.append(run);
    mode = Mode::Delete;
    applyingRemoval = false;
    reviewPolls = 0;
    draft = {{"runs", batch}};
    confirmPrompt = true;
    busy("Checking deletion with AirWave…");
    run("deleteRuns");
    const int request = ++pageRequest;
    QTimer::singleShot(30000, this, [this, request] {
        if (mode == Mode::Delete && pageRequest == request) {
            deleteQueue = {};
            verifyRemoval();
        }
    });
    return true;
}
void ReportWindow::readPage(const QJsonObject &result) {
    const auto page = result["page"].toString();
    if (page == "turning")
        return later("catalog", 350);
    if (page == "catalog") {
        const auto rows = result["rows"].toArray();
        const auto hash = QCryptographicHash::hash(QJsonDocument(rows).toJson(QJsonDocument::Compact),
                                                   QCryptographicHash::Sha256);
        const int current = result["current"].toInt();
        if ((!current || current == catalogPages.size() + 1) && !catalogPages.contains(hash)) {
            readRetries = 0;
            catalogPages.insert(hash);
            if (removeOnPage(rows))
                return;
            catalog->append(rows, result["total"].toInt());
            if (!result["more"].toBool()) {
                if (!deleteQueue.isEmpty() && !draft["verify"].toBool())
                    return finishCatalog(false);
                return finishCatalog(true);
            }
            if (catalogPages.size() >= 500)
                return finishCatalog(false);
            startPageTimeout();
            return later("nextPage", 200);
        }
    }
    if (result["reason"].toString() == "pager" || ++readRetries > 12)
        return finishCatalog(false);
    later("catalog", 500);
}
void ReportWindow::later(const QString &command, int ms) {
    const int current = generation;
    QTimer::singleShot(ms, this, [this, current, command] {
        if (current == generation)
            run(command);
    });
}

void ReportWindow::trackReport(bool checkAgain) {
    if (!checkAgain) {
        reportTitle = draft["title"].toString();
        tracking = draft;
        tracking["since"] = QDateTime::currentMSecsSinceEpoch() / 60000 * 60000;
    }
    resetActions();
    readRetries = 0;
    reportPhase = "searching";
    missedChecks = 0;
    tracking.remove("blob");
    mode = Mode::Track;
    exporting = false;
    elapsed.start();
    QTimer::singleShot(300000, this, [this, id = ++reportRun] {
        if (mode == Mode::Track && id == reportRun)
            manual("timeout");
    });
    if (tracking["browsed"].toBool()) {
        const QUrl link(tracking["href"].toString(), QUrl::StrictMode);
        bool valid = allowed(link);
#ifdef ACS_FORM_CHECKS
        valid = AirWavePages::accepts(link);
#elif defined(ACS_QA_BUILD)
        valid = false;
#endif
        if (!valid || link.path() == "/reports_list" || link.path() == "/LOGIN")
            return manual("site");
        draft = {};
        reportPhase = "detailLink";
        busy("Opening report…");
        if (FAILED(browser->Navigate(link.toString(QUrl::FullyEncoded).toStdWString().c_str())))
            manual("detailLink");
        return;
    }
    if (checkAgain || tracking["existing"].toBool()) {
        draft = {};
        busy("Finding existing report…");
        if (!navigateList())
            manual("list");
        return;
    }
    busy("Submitting report…");
    run("submit");
    draft = {};
}

}
