#include "Model.h"
#include <QByteArray>
#include <QString>
#include <QtGlobal>

namespace Wifi {
QString management(const QByteArray &body) {
    const int n = body.size();
    auto u16 = [&](int p) {
        return quint16(static_cast<quint8>(body[p])) |
               (quint16(static_cast<quint8>(body[p + 1])) << 8);
    };
    if (n < 2 || u16(0) != 1) return {};
    int p = 6;
    for (int i = 0; i < 2; ++i) {
        if (p + 2 > n) return {};
        const int count = u16(p);
        p += 2;
        if (count < 1 || count > (n - p) / 4) return {};
        p += count * 4;
    }
    if (p + 2 > n) return {};
    const unsigned caps = static_cast<quint8>(body[p]) & 0xc0u;
    if (caps == 0xc0u) return QStringLiteral("Required");
    if (caps == 0x80u) return QStringLiteral("Capable");
    if (caps == 0x00u) return QStringLiteral("Not advertised");
    return {};
}
}
