#include "Model.h"

namespace Wifi {
void heWidth(Radio &, const QByteArray &);

static bool aligned(int mhz, int center, int width) {
    const int d = qAbs(mhz - center);
    return (d == 10 || d == 30 || d == 50 || d == 70) && d < width / 2;
}

void operation(Radio &r, int id, const QByteArray &b) {
    auto byte = [&b](int i) -> unsigned { return static_cast<unsigned char>(b[i]); };
    auto band = [&r] { return r.band.isEmpty() ? bandFor(r.mhz) : r.band; };
    auto five = [&] { return band().startsWith("5"); };
    if (id == 255) { heWidth(r, b); return; }
    if (id == 61) {
        if (b.size() < 22 || r.width) return;
        const unsigned ch = static_cast<unsigned>(r.channel ? r.channel : channelFor(r.mhz));
        const QString s = band();
        if (byte(0) != ch || (!s.startsWith("2.4") && !s.startsWith("5"))) return;
        const unsigned f = byte(1), o = f & 3u;
        if (o == 0) { r.width = 20; r.center = r.mhz; }
        else if ((o == 1 || o == 3) && (f & 4u)) { r.width = 40; r.center = r.mhz + (o == 1 ? 10 : -10); }
        return;
    }
    if (id != 192 || b.size() < 5 || !five()) return;
    const unsigned k = byte(0);
    if (k == 0) return;
    r.width = 0; r.center = 0;
    const int s0 = byte(1), s1 = byte(2);
    if (k == 1 && s1 == 0 && aligned(r.mhz, 5000 + 5 * s0, 80)) { r.width = 80; r.center = 5000 + 5 * s0; }
    else if (k == 1 && s1 != 0 && qAbs(s1 - s0) == 8 && aligned(r.mhz, 5000 + 5 * s1, 160)) { r.width = 160; r.center = 5000 + 5 * s1; }
    else if (k == 2 && aligned(r.mhz, 5000 + 5 * s0, 160)) { r.width = 160; r.center = 5000 + 5 * s0; }
}
}
