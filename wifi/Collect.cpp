#include "Native.h"
#include "Model.h"
#include <QByteArray>
#include <QScopeGuard>
#include <cstddef>
#include <cstdint>
namespace Wifi {
Radio fromEntry(const WLAN_BSS_ENTRY &e, const QByteArray &ies);
void collect(HANDLE h, const GUID &id, Reading &out) {
    out.rows.clear(); out.error.clear();
    PWLAN_BSS_LIST list = nullptr;
    auto releaseList = qScopeGuard([&] { if (list) WlanFreeMemory(list); });
    const DWORD err = WlanGetNetworkBssList(h, &id, nullptr, dot11_BSS_type_any, FALSE, nullptr, &list);
    if (err != ERROR_SUCCESS || !list) { out.error = wlanMessage(err == ERROR_SUCCESS ? ERROR_INVALID_DATA : err); return; }
    const auto entriesOff = static_cast<std::uint64_t>(offsetof(WLAN_BSS_LIST, wlanBssEntries));
    const auto total = static_cast<std::uint64_t>(list->dwTotalSize);
    const auto count = static_cast<std::uint64_t>(list->dwNumberOfItems);
    if (total < entriesOff || count > 4096 || entriesOff + count * sizeof(WLAN_BSS_ENTRY) > total) {
        out.error = wlanMessage(ERROR_INVALID_DATA); return; }
    PVOID data = nullptr;
    DWORD dataSize = 0;
    auto releaseQuery = qScopeGuard([&] { if (data) WlanFreeMemory(data); });
    const DWORD qr = WlanQueryInterface(h, &id, wlan_intf_opcode_current_connection, nullptr, &dataSize, &data, nullptr);
    QString linked;
    const auto *conn = static_cast<const WLAN_CONNECTION_ATTRIBUTES *>(data);
    if (qr == ERROR_SUCCESS && conn && dataSize >= sizeof(*conn) && conn->isState == wlan_interface_state_connected) {
        linked = mac(conn->wlanAssociationAttributes.dot11Bssid);
        const ULONG rx = conn->wlanAssociationAttributes.ulRxRate;
        const ULONG tx = conn->wlanAssociationAttributes.ulTxRate;
        if (rx > 0 && tx > 0)
            out.link = QStringLiteral("Link RX %1 / TX %2 Mbps")
                .arg(rx / 1000.0, 0, 'f', 1)
                .arg(tx / 1000.0, 0, 'f', 1);
    }
    const auto *bytes = reinterpret_cast<const BYTE *>(list);
    const std::uint64_t arrayEnd = entriesOff + count * sizeof(WLAN_BSS_ENTRY);
    for (DWORD i = 0; i < list->dwNumberOfItems; ++i) {
        const auto &e = list->wlanBssEntries[i];
        QByteArray ies;
        const auto entryOff = static_cast<std::uint64_t>(reinterpret_cast<const BYTE *>(&e) - bytes);
        const auto start = entryOff + static_cast<std::uint64_t>(e.ulIeOffset);
        const auto end = start + static_cast<std::uint64_t>(e.ulIeSize);
        if (e.ulIeSize > 0 && e.ulIeSize <= 65535 && start >= arrayEnd && end <= total)
            ies = QByteArray(reinterpret_cast<const char *>(bytes + start), static_cast<int>(e.ulIeSize));
        Radio r = fromEntry(e, ies);
        r.linked = !linked.isEmpty() && r.bssid == linked;
        out.rows.append(r);
    }
}
}
