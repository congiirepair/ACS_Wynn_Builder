#ifndef NOMINMAX
#define NOMINMAX
#endif
#pragma comment(lib, "windowsapp.lib")
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Globalization.h>
#include <winrt/Windows.Graphics.Imaging.h>
#include <winrt/Windows.Media.Ocr.h>
#include <winrt/Windows.Security.Cryptography.h>
#include <winrt/Windows.Storage.Streams.h>
#include "OrderImport.h"
#include <QScopeGuard>
#include <QBuffer>
#include <QStringList>

namespace OrderImport {
// Run on a worker thread. Pixels are passed directly to Windows, with no
// temporary file, shell command, clipboard write or OCR transcript.
Order recognize(const QImage &image, const VenueCatalog &catalog) {
    using namespace winrt::Windows;
    using namespace Graphics::Imaging;
    using Media::Ocr::OcrEngine;
    Order order;
    try {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        const auto cleanup = qScopeGuard([] {
            winrt::uninit_apartment();
        });
        auto engine = OcrEngine::TryCreateFromLanguage(Globalization::Language(L"en-US"));
        if (!engine) {
            for (const auto &language : OcrEngine::AvailableRecognizerLanguages()) {
                if (QString::fromWCharArray(language.LanguageTag().c_str()).startsWith("en-")) {
                    engine = OcrEngine::TryCreateFromLanguage(language);
                    if (engine)
                        break;
                }
            }
        }
        if (!engine) {
            order.error = "English OCR is unavailable. Paste the order text instead.";
            return order;
        }

        const int limit = qMin(4096, int(OcrEngine::MaxImageDimension()));
        const int span = qMax(image.width(), image.height());
        if (!span || image.isNull() || image.sizeInBytes() > 96 * 1024 * 1024) {
            order.error = "Use a smaller screenshot of the order and Notes section.";
            return order;
        }
        // Keep the original pixel data through PNG decoding. Windows' own
        // resampler preserves small type differently from Qt's scaled pixmaps.
        QBuffer png;
        if (!png.open(QIODevice::WriteOnly) || !image.save(&png, "PNG")) {
            order.error = "Could not prepare the screenshot. Try pasting the order text.";
            return order;
        }
        auto data = reinterpret_cast<const uint8_t *>(png.data().constData());
        const auto buffer = Security::Cryptography::CryptographicBuffer::CreateFromByteArray(
            {data, data + png.data().size()});
        Storage::Streams::InMemoryRandomAccessStream stream;
        stream.WriteAsync(buffer).get();
        stream.Seek(0);
        auto decoder = BitmapDecoder::CreateAsync(stream).get();
        const auto read = [&](int size, BitmapInterpolationMode mode) {
            BitmapTransform transform;
            transform.InterpolationMode(mode);
            const auto scaled = image.size().scaled(size, size, Qt::KeepAspectRatio);
            transform.ScaledWidth(qMax(1, scaled.width()));
            transform.ScaledHeight(qMax(1, scaled.height()));
            auto bitmap = decoder
                              .GetSoftwareBitmapAsync(BitmapPixelFormat::Bgra8, BitmapAlphaMode::Ignore,
                                                      transform, ExifOrientationMode::IgnoreExifOrientation,
                                                      ColorManagementMode::DoNotColorManage)
                              .get();
            auto result = engine.RecognizeAsync(bitmap).get();
            QStringList lines;
            for (const auto &line : result.Lines())
                lines << QString::fromWCharArray(line.Text().c_str());
            return parseScreenshot(lines, catalog);
        };
        const auto primary = qMin(span * 3, limit);
        order = read(primary, BitmapInterpolationMode::Cubic);
        auto other = read(primary == span ? limit * 3 / 4 : primary, BitmapInterpolationMode::Linear);
        auto result = reconcileScans(order, other, catalog);
        // Different crops can push both resamplers to the same maximum
        // dimensions. Retry at a different scale when neither found coverage.
        if (!catalog.rooms.isEmpty() && !result.venueUncertain &&
            !matchCoverage(result, catalog).matched()) {
            auto retry = read(qMin(span * 2, limit * 2 / 3), BitmapInterpolationMode::Cubic);
            const auto found = matchCoverage(retry, catalog);
            if (found.groups.size() == 1 && found.buyouts.isEmpty() && retry.error.isEmpty() &&
                retry.ssid == result.ssid && retry.number == result.number) {
                auto left = reconcileScans(order, retry, catalog);
                auto right = reconcileScans(other, retry, catalog);
                if (matchCoverage(left, catalog).groups == found.groups &&
                    matchCoverage(right, catalog).groups == found.groups) {
                    result.venues = retry.venues;
                    result.noteLines = retry.noteLines;
                    result.roomLabels = retry.roomLabels;
                    result.verifyGroup = true;
                }
            }
        }
        return result;
    } catch (const winrt::hresult_error &) {
        order.error = "Windows could not read the image. Copy the order text and choose Paste order.";
    }
    return order;
}
}
