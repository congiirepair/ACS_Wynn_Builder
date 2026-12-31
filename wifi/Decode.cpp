#include "Model.h"
#include <QStringList>

namespace Wifi {

void operation(Radio &r, int id, const QByteArray &body);
QString management(const QByteArray &body);

void decode(Radio &r, const QByteArray &ies)
{
    const qsizetype size = ies.size();
    qsizetype pos = 0;
    bool hasRsn = false;
    bool hasWpa = false;
    QStringList basicRates;

    while (pos + 2 <= size) {
        const int id = static_cast<unsigned char>(ies.at(pos));
        const int len = static_cast<unsigned char>(ies.at(pos + 1));
        if (len > size - pos - 2)
            break;

        const QByteArray body = ies.mid(pos + 2, len);

        if (id == 1 || id == 50) {
            for (qsizetype i = 0; i < body.size(); ++i) {
                const unsigned int raw = static_cast<unsigned char>(body.at(i));
                const unsigned int half = raw & 0x7fu;
                if (half >= 1u && half <= 108u) {
                    const double rate = static_cast<double>(half) * 0.5;
                    if (rate > r.maxRate)
                        r.maxRate = rate;
                    if ((raw & 0x80u) != 0)
                        basicRates.append(QString::number(rate));
                }
            }
        } else if (id == 7) {
            if (len >= 3) {
                const unsigned char first = static_cast<unsigned char>(body.at(0));
                const unsigned char second = static_cast<unsigned char>(body.at(1));
                if (first >= 'A' && first <= 'Z' && second >= 'A' && second <= 'Z')
                    r.country = QString::fromLatin1(body.constData(), 2);
            }
        } else if (id == 11) {
            if (len == 5) {
                const unsigned int lo = static_cast<unsigned char>(body.at(0));
                const unsigned int hi = static_cast<unsigned char>(body.at(1));
                const unsigned int utilization = static_cast<unsigned char>(body.at(2));
                r.stations = static_cast<int>(lo | (hi << 8));
                r.load = static_cast<int>(qRound(utilization * 100.0 / 255.0));
            }
        } else if (id == 48) {
            hasRsn = true;
            r.security = rsn(body);
            r.pmf = management(body);
        } else if (id == 221) {
            if (len >= 4 &&
                static_cast<unsigned char>(body.at(0)) == 0x00 &&
                static_cast<unsigned char>(body.at(1)) == 0x50 &&
                static_cast<unsigned char>(body.at(2)) == 0xf2 &&
                static_cast<unsigned char>(body.at(3)) == 0x01) {
                hasWpa = true;
            }
        } else if (id == 61 || id == 192 || id == 255) {
            operation(r, id, body);
        }

        pos += 2 + len;
    }

    if (hasWpa && !hasRsn)
        r.security = QStringLiteral("WPA");

    basicRates.removeDuplicates();
    r.basicRates = basicRates.join(QStringLiteral(", "));
}

}
