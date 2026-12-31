#include <winsock2.h>
#include <ws2tcpip.h>
#include "Native.h"
#include <iphlpapi.h>
#include <netioapi.h>
#include <QList>
#include <QStringList>

#pragma comment(lib, "iphlpapi.lib")
#pragma comment(lib, "ws2_32.lib")

namespace Wifi {
QList<QStringList> knownDevices(int index) {
    Wlan wlan;
    if (!wlan.list || index < 0 || static_cast<DWORD>(index) >= wlan.list->dwNumberOfItems) {
        return {};
    }
    NET_LUID luid{};
    if (ConvertInterfaceGuidToLuid(&wlan.list->InterfaceInfo[index].InterfaceGuid, &luid) != NO_ERROR) {
        return {};
    }
    PMIB_IPNET_TABLE2 table = nullptr;
    if (GetIpNetTable2(AF_INET, &table) != NO_ERROR || !table) {
        return {};
    }
    QList<QStringList> rows;
    for (ULONG i = 0; i < table->NumEntries; ++i) {
        const MIB_IPNET_ROW2 &r = table->Table[i];
        if (r.InterfaceLuid.Value != luid.Value || r.Address.si_family != AF_INET || r.PhysicalAddressLength != 6) continue;
        if (r.State == NlnsPermanent || r.State == NlnsIncomplete) continue;
        const BYTE *m = r.PhysicalAddress;
        if ((m[0] & 1) != 0 || (m[0] | m[1] | m[2] | m[3] | m[4] | m[5]) == 0) continue;
        const ULONG ip = ntohl(r.Address.Ipv4.sin_addr.s_addr);
        if ((ip >> 24) == 0 || (ip >> 24) == 127 || (ip >> 24) >= 224) continue;
        char text[INET_ADDRSTRLEN] = {};
        if (!inet_ntop(AF_INET, &r.Address.Ipv4.sin_addr, text, sizeof(text))) continue;
        const QString state = r.State == NlnsReachable ? QStringLiteral("Reachable") : r.State == NlnsStale ? QStringLiteral("Stale") : r.State == NlnsDelay ? QStringLiteral("Delay") : r.State == NlnsProbe ? QStringLiteral("Probe") : r.State == NlnsUnreachable ? QStringLiteral("Unreachable") : QStringLiteral("Other cached");
        rows.append(QStringList{QString::fromLatin1(text), mac(r.PhysicalAddress), state});
    }
    FreeMibTable(table);
    return rows;
}
} // namespace Wifi