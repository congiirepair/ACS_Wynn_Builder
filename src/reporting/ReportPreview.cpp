#include "ReportWindow.h"
#include <QSaveFile>

namespace AirWave {
using Microsoft::WRL::Callback;

void ReportWindow::checkDownload() {
    if (!download || mode != Mode::Track)
        return;
    COREWEBVIEW2_DOWNLOAD_STATE state{};
    if (FAILED(download->get_State(&state)) || state == COREWEBVIEW2_DOWNLOAD_STATE_INTERRUPTED)
        return manual("pdf");
    if (state == COREWEBVIEW2_DOWNLOAD_STATE_IN_PROGRESS) {
        QTimer::singleShot(200, this, [this] {
            checkDownload();
        });
        return;
    }
    download.Reset();
    QFile file(pdfPath);
    if (!file.open(QIODevice::ReadOnly) || !file.read(5).startsWith("%PDF-") ||
        !file.seek(qMax<qint64>(0, file.size() - 2048)) || !file.readAll().contains("%%EOF"))
        return manual("pdfInvalid");
    file.close();
    preview = QUrl::fromLocalFile(pdfPath);
    mode = Mode::Preview;
    resetActions();
    // Give each preview its own native browser surface. Closing its HWND
    // must not tear down the authenticated report automation controller.
    ComPtr<ICoreWebView2Environment> env;
    if (FAILED(browser->get_Environment(&env)) || !createController(env.Get(), true))
        showPreview(false);
    QTimer::singleShot(20000, this, [this, id = reportRun] {
        if (id == reportRun && mode == Mode::Preview && !pdfWindow->isVisible())
            showPreview(false);
    });
}
bool ReportWindow::attachPdf(ICoreWebView2Controller *view) {
    pdfController = view;
    ComPtr<ICoreWebView2> pdf;
    ComPtr<ICoreWebView2Settings> settings;
    if (FAILED(view->put_IsVisible(FALSE)) || FAILED(view->get_CoreWebView2(&pdf)) ||
        FAILED(pdf->get_Settings(&settings)) || FAILED(settings->put_AreDevToolsEnabled(FALSE)) ||
        FAILED(settings->put_AreHostObjectsAllowed(FALSE)) ||
        FAILED(settings->put_IsWebMessageEnabled(FALSE)) ||
        FAILED(settings->put_IsBuiltInErrorPageEnabled(FALSE)))
        return false;
    auto starting = Callback<ICoreWebView2NavigationStartingEventHandler>(
        [file = preview](ICoreWebView2 *, ICoreWebView2NavigationStartingEventArgs *args) -> HRESULT {
            return requestUrl(args) == file ? S_OK : args->put_Cancel(TRUE);
        });
    auto popup = Callback<ICoreWebView2NewWindowRequestedEventHandler>(
        [](ICoreWebView2 *, ICoreWebView2NewWindowRequestedEventArgs *args) -> HRESULT {
            return args->put_Handled(TRUE);
        });
    auto done = Callback<ICoreWebView2NavigationCompletedEventHandler>(
        [self = QPointer<ReportWindow>(this), file = preview](
            ICoreWebView2 *viewer, ICoreWebView2NavigationCompletedEventArgs *args) -> HRESULT {
            BOOL ok = FALSE;
            LPWSTR raw = nullptr;
            const bool local =
                SUCCEEDED(viewer->get_Source(&raw)) && QUrl(QString::fromWCharArray(raw)) == file;
            CoTaskMemFree(raw);
            if (self && local && file == self->preview) {
                args->get_IsSuccess(&ok);
                QTimer::singleShot(0, self, [self, file, ok] {
                    if (file == self->preview)
                        self->showPreview(ok);
                });
            }
            return S_OK;
        });
    EventRegistrationToken token{};
    return SUCCEEDED(pdf->add_NavigationStarting(starting.Get(), &token)) &&
           SUCCEEDED(pdf->add_NewWindowRequested(popup.Get(), &token)) &&
           SUCCEEDED(pdf->add_NavigationCompleted(done.Get(), &token)) &&
           SUCCEEDED(pdf->Navigate(preview.toString(QUrl::FullyEncoded).toStdWString().c_str()));
}
void ReportWindow::showPreview(bool ok) {
    if (mode != Mode::Preview || pdfWindow->isVisible())
        return;
    hidePages();
    catalog->show();
    status->setText("Stations Casinos");
    QString caption = reportTitle;
    if (tracking["browsed"].toBool()) {
        caption += " · " + tracking["time"].toString();
        if (!tracking["id"].toString().isEmpty())
            caption += " · ID " + tracking["id"].toString();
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
void ReportWindow::savePdf() {
    QString name = reportTitle;
    if (tracking["browsed"].toBool()) {
        name = name.left(120) + " - " + tracking["time"].toString();
        if (!tracking["id"].toString().isEmpty())
            name += " - " + tracking["id"].toString();
    }
    name.replace(QRegularExpression(R"([<>:"/\\|?*\x00-\x1f])"), "_");
    QFileDialog chooser(pdfWindow, "Save report", QString(), "PDF (*.pdf)");
    chooser.setAcceptMode(QFileDialog::AcceptSave);
    chooser.setDefaultSuffix("pdf");
    chooser.selectFile(name + ".pdf");
    if (chooser.exec() != QDialog::Accepted || chooser.selectedFiles().isEmpty())
        return;
    const auto path = chooser.selectedFiles().first();
    if (!path.endsWith(".pdf", Qt::CaseInsensitive)) {
        pdfStatus->setText("Choose a filename ending in .pdf.");
        return;
    }
    QFile src(pdfPath);
    QSaveFile dest(path);
    bool ok = src.open(QIODevice::ReadOnly) && dest.open(QIODevice::WriteOnly);
    while (ok && !src.atEnd()) {
        const auto part = src.read(65536);
        ok = !part.isEmpty() && dest.write(part) == part.size();
    }
    pdfStatus->setText(ok && dest.commit() ? "PDF saved"
                                           : "Couldn’t save the PDF. Choose another location.");
}
void ReportWindow::fit() {
    if (!controller)
        return;
    RECT bounds{};
    if (host->isHidden())
        bounds = {0, 0, 1280, 800};
    else if (!GetClientRect(reinterpret_cast<HWND>(host->winId()), &bounds))
        return;
    controller->put_Bounds(bounds);
}
void ReportWindow::fitPdf() {
    RECT bounds{};
    if (pdfController && GetClientRect(reinterpret_cast<HWND>(pdfHost->winId()), &bounds))
        pdfController->put_Bounds(bounds);
}

}
