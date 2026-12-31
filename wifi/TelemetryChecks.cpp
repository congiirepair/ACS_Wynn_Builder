#include "Model.h"

namespace Wifi {

QString management(const QByteArray&);

bool telemetryChecks()
{
    Radio radio;
    decode(radio, QByteArray::fromHex("070355532001038c98b0"));
    if (radio.country != "US" || radio.basicRates != "6, 12, 24") return false;

    const QByteArray rsn = QByteArray::fromHex("0100000fac040100000fac040100000fac08");
    const QByteArray required = rsn + QByteArray::fromHex("c000");
    if (management(required) != "Required") return false;
    if (management(rsn + QByteArray::fromHex("8000")) != "Capable") return false;
    if (!management(rsn + QByteArray::fromHex("4000")).isEmpty()) return false;
    for (qsizetype n = 0; n < required.size(); ++n)
        if (!management(required.left(n)).isEmpty()) return false;
    return true;
}

}
