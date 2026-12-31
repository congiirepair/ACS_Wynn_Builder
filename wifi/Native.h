#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <wlanapi.h>

#include <QString>

#include "Model.h"

namespace Wifi {

struct Wlan {
    HANDLE handle = nullptr;
    PWLAN_INTERFACE_INFO_LIST list = nullptr;
    DWORD error = 0;

    Wlan() {
        DWORD negotiatedVersion = 0;
        error = WlanOpenHandle(2, nullptr, &negotiatedVersion, &handle);
        if (error != ERROR_SUCCESS) {
            handle = nullptr;
            return;
        }

        error = WlanEnumInterfaces(handle, nullptr, &list);
    }

    ~Wlan() {
        if (list != nullptr) {
            WlanFreeMemory(list);
            list = nullptr;
        }
        if (handle != nullptr) {
            WlanCloseHandle(handle, nullptr);
            handle = nullptr;
        }
    }

    Wlan(const Wlan &) = delete;
    Wlan &operator=(const Wlan &) = delete;
};

inline QString wlanMessage(DWORD error) {
    switch (error) {
    case ERROR_SUCCESS:
        return QStringLiteral("Wi-Fi is ready.");
    case ERROR_ACCESS_DENIED:
        return QStringLiteral(
            "Access to Wi-Fi was denied. Open Windows Settings > Privacy & security > Location, "
            "turn on Location services, and allow desktop apps to access your location.");
    case ERROR_SERVICE_NOT_ACTIVE:
    case ERROR_SERVICE_DISABLED:
        return QStringLiteral(
            "The WLAN AutoConfig service (WlanSvc) is inactive. Start the service and try again.");
    case ERROR_NDIS_DOT11_POWER_STATE_INVALID:
        return QStringLiteral(
            "The Wi-Fi radio is off. Turn Wi-Fi on and disable Airplane mode, then try again.");
    default: {
        const QString hex = QString::number(error, 16).toUpper().rightJustified(8, QLatin1Char('0'));
        return QStringLiteral("Wi-Fi error %1 (0x%2).").arg(error).arg(hex);
    }
    }
}

inline QString mac(const BYTE *a) {
    if (a == nullptr) {
        return QString();
    }

    return QStringLiteral("%1:%2:%3:%4:%5:%6")
        .arg(static_cast<quint32>(a[0]), 2, 16, QLatin1Char('0'))
        .arg(static_cast<quint32>(a[1]), 2, 16, QLatin1Char('0'))
        .arg(static_cast<quint32>(a[2]), 2, 16, QLatin1Char('0'))
        .arg(static_cast<quint32>(a[3]), 2, 16, QLatin1Char('0'))
        .arg(static_cast<quint32>(a[4]), 2, 16, QLatin1Char('0'))
        .arg(static_cast<quint32>(a[5]), 2, 16, QLatin1Char('0'))
        .toUpper();
}

void collect(HANDLE h, const GUID &id, Reading &out);
bool requestUpdate(HANDLE h, const GUID &id);

} // namespace Wifi
