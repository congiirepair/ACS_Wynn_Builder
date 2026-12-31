#include "Model.h"

#include <QString>

namespace Wifi {

int channelFor(int mhz)
{
    if (mhz >= 2412 && mhz <= 2472 && (mhz - 2407) % 5 == 0)
        return (mhz - 2407) / 5;

    if (mhz == 2484)
        return 14;

    if (mhz >= 4910 && mhz <= 4980 && (mhz - 4000) % 5 == 0)
        return (mhz - 4000) / 5;

    if (mhz >= 5005 && mhz <= 5895 && (mhz - 5000) % 5 == 0)
        return (mhz - 5000) / 5;

    if (mhz == 5935)
        return 2;

    if (mhz >= 5955 && mhz <= 7115 && (mhz - 5950) % 5 == 0)
        return (mhz - 5950) / 5;

    return 0;
}

QString bandFor(int mhz)
{
    if (channelFor(mhz) == 0)
        return QStringLiteral("?");

    if (mhz >= 2412 && mhz <= 2484)
        return QStringLiteral("2.4");

    if (mhz >= 4910 && mhz <= 5895)
        return QStringLiteral("5");

    if (mhz >= 5935 && mhz <= 7115)
        return QStringLiteral("6");

    return QStringLiteral("?");
}

}
