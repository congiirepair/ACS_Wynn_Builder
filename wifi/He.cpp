#include "Model.h"

namespace Wifi {

void heWidth(Radio &r, const QByteArray &b)
{
    if (r.band != "6" || r.phy == "WiFi 7") return;
    auto byte = [&b](int i) { return static_cast<unsigned>(static_cast<unsigned char>(b[i])); };
    if (b.size() < 7 || byte(0) != 36) return;
    const unsigned params = byte(1) | (byte(2) << 8) | (byte(3) << 16);
    if (!(params & (1u << 17))) return;
    const int start = 7 + ((params & (1u << 14)) ? 3 : 0) + ((params & (1u << 15)) ? 1 : 0);
    if (b.size() < start + 5 || byte(start) != static_cast<unsigned>(r.channel)) return;
    static const int widths[4] = {20, 40, 80, 160};
    const int w = widths[byte(start + 1) & 3u];
    const int c0 = byte(start + 2), c1 = byte(start + 3);
    if (w == 160 && qAbs(c1 - c0) != 8) return;
    const int index = (w == 160) ? c1 : c0;
    const int center = (index == 2) ? 5935 : 5950 + 5 * index;
    const int spacing = qAbs(center - r.mhz);
    if (w == 20 ? spacing != 0 : (spacing >= w / 2 || (spacing != 10 && spacing != 30 && spacing != 50 && spacing != 70))) return;
    r.width = w;
    r.center = center;
}

}
