#include "Model.h"
#include <QByteArray>
#include <QString>
namespace Wifi {
QString rsn(const QByteArray &body) {
    const auto *d = reinterpret_cast<const quint8 *>(body.constData());
    const qsizetype n = body.size();
    qsizetype p = 0;
    auto u16 = [&]() -> int {
        if (n - p < 2) { p = n + 1; return -1; }
        const int v = d[p] | (d[p + 1] << 8); p += 2; return v;
    };
    const QString unknown = QStringLiteral("RSN \u00b7 unknown");
    if (u16() != 1 || n - p < 4) return unknown;
    p += 4;
    const int pairwise = u16();
    if (pairwise < 0 || pairwise > (n - p) / 4) return unknown;
    p += pairwise * 4;
    const int akms = u16();
    if (akms <= 0 || akms > (n - p) / 4) return unknown;
    bool personal = false, enterprise = false, sae = false, owe = false, suiteB = false, bad = false;
    for (int i = 0; i < akms; ++i) {
        const quint8 type = d[p + 3];
        const bool oui = d[p] == 0x00 && d[p + 1] == 0x0f && d[p + 2] == 0xac;
        p += 4;
        if (!oui) { bad = true; continue; }
        switch (type) {
        case 1: case 3: case 5: enterprise = true; break;
        case 2: case 4: case 6: personal = true; break;
        case 8: case 9: sae = true; break;
        case 12: suiteB = true; break;
        case 18: owe = true; break;
        default: bad = true; break; }
    }
    if (bad) return unknown;
    if (sae && personal) return QStringLiteral("RSN \u00b7 transition (SAE+PSK)");
    if (sae) return QStringLiteral("RSN \u00b7 SAE");
    if (owe) return QStringLiteral("RSN \u00b7 OWE");
    if (suiteB) return QStringLiteral("RSN \u00b7 Suite B 192");
    if (personal) return QStringLiteral("RSN \u00b7 WPA2 Personal");
    if (enterprise) return QStringLiteral("RSN \u00b7 WPA2 Enterprise");
    return unknown;
}
}