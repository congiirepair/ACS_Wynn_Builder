#include "Model.h"
#include "Native.h"

#include <QString>
#include <QStringList>

namespace Wifi {

QStringList adapters()
{
    QStringList result;
    Wlan wlan;
    if (!wlan.list)
        return result;

    const DWORD count = wlan.list->dwNumberOfItems;
    result.reserve(static_cast<qsizetype>(count));
    for (DWORD i = 0; i < count; ++i) {
        const auto &info = wlan.list->InterfaceInfo[i];
        result.append(QString::fromWCharArray(info.strInterfaceDescription));
    }
    return result;
}

Reading survey(int adapterIndex)
{
    Reading out;
    Wlan wlan;

    if (!wlan.list) {
        out.error = wlan.error != 0
            ? wlanMessage(wlan.error)
            : QStringLiteral("No wireless adapter available");
        return out;
    }

    if (adapterIndex < 0
        || static_cast<DWORD>(adapterIndex) >= wlan.list->dwNumberOfItems) {
        out.error = QStringLiteral("Wireless adapter index out of range");
        return out;
    }

    if (!wlan.handle) {
        out.error = wlan.error != 0
            ? wlanMessage(wlan.error)
            : QStringLiteral("Wireless adapter is unavailable");
        return out;
    }

    const auto &info = wlan.list->InterfaceInfo[adapterIndex];
    out.adapter = QString::fromWCharArray(info.strInterfaceDescription);

    PVOID radioData = nullptr;
    DWORD radioSize = 0;
    const DWORD radioError = WlanQueryInterface(
        wlan.handle,
        &info.InterfaceGuid,
        wlan_intf_opcode_radio_state,
        nullptr,
        &radioSize,
        &radioData,
        nullptr);
    if (radioError == ERROR_SUCCESS && radioData != nullptr) {
        const auto *radio = static_cast<const WLAN_RADIO_STATE *>(radioData);
        bool allOff = false;
        if (radioSize >= sizeof(WLAN_RADIO_STATE)) {
            const DWORD phyCount = radio->dwNumberOfPhys;
            if (phyCount > 0 && phyCount <= WLAN_MAX_PHY_INDEX) {
                allOff = true;
                for (DWORD i = 0; i < phyCount; ++i) {
                    const auto &phy = radio->PhyRadioState[i];
                    if (phy.dot11SoftwareRadioState != dot11_radio_state_off
                        && phy.dot11HardwareRadioState != dot11_radio_state_off) {
                        allOff = false;
                        break;
                    }
                }
            }
        }
        WlanFreeMemory(radioData);
        if (allOff) {
            out.error = QStringLiteral(
                "WiFi is off. Check the radio and Airplane mode, then scan again.");
            return out;
        }
    }

    out.cached = !requestUpdate(wlan.handle, info.InterfaceGuid);
    collect(wlan.handle, info.InterfaceGuid, out);
    return out;
}

} // namespace Wifi
