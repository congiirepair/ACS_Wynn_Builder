#include "Native.h"

#include <windows.h>
#include <wlanapi.h>

#include <atomic>

namespace Wifi {
namespace {

struct ScanNotificationContext {
    GUID interfaceGuid;
    HANDLE completionEvent;
    std::atomic<bool> scanSucceeded;

    ScanNotificationContext(const GUID &guid, HANDLE event)
        : interfaceGuid(guid), completionEvent(event), scanSucceeded(false) {}
};

static VOID WINAPI wlanNotificationCallback(PWLAN_NOTIFICATION_DATA notification, PVOID context) {
    if (notification == nullptr || context == nullptr) {
        return;
    }

    auto *scanContext = static_cast<ScanNotificationContext *>(context);
    if (notification->NotificationSource != WLAN_NOTIFICATION_SOURCE_ACM) {
        return;
    }
    if (!IsEqualGUID(notification->InterfaceGuid, scanContext->interfaceGuid)) {
        return;
    }

    if (notification->NotificationCode == wlan_notification_acm_scan_complete) {
        scanContext->scanSucceeded.store(true, std::memory_order_release);
        SetEvent(scanContext->completionEvent);
    } else if (notification->NotificationCode == wlan_notification_acm_scan_fail) {
        scanContext->scanSucceeded.store(false, std::memory_order_release);
        SetEvent(scanContext->completionEvent);
    }
}

bool unregisterNotifications(HANDLE h) {
    DWORD previousSource = 0;
    const DWORD result = WlanRegisterNotification(
        h,
        WLAN_NOTIFICATION_SOURCE_NONE,
        TRUE,
        nullptr,
        nullptr,
        nullptr,
        &previousSource);
    return result == ERROR_SUCCESS;
}

} // namespace

bool requestUpdate(HANDLE h, const GUID &id) {
    (void)h;

    DWORD negotiatedVersion = 0;
    HANDLE wlanHandle = nullptr;
    DWORD result = WlanOpenHandle(
        WLAN_API_VERSION_2_0,
        nullptr,
        &negotiatedVersion,
        &wlanHandle);
    if (result != ERROR_SUCCESS) {
        return false;
    }

    HANDLE completionEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (completionEvent == nullptr) {
        WlanCloseHandle(wlanHandle, nullptr);
        return false;
    }

    ScanNotificationContext context(id, completionEvent);
    DWORD previousSource = 0;
    result = WlanRegisterNotification(
        wlanHandle,
        WLAN_NOTIFICATION_SOURCE_ACM,
        TRUE,
        wlanNotificationCallback,
        &context,
        nullptr,
        &previousSource);

    if (result != ERROR_SUCCESS) {
        WlanCloseHandle(wlanHandle, nullptr);
        CloseHandle(completionEvent);
        return false;
    }

    result = WlanScan(wlanHandle, &id, nullptr, nullptr, nullptr);
    if (result != ERROR_SUCCESS) {
        unregisterNotifications(wlanHandle);
        WlanCloseHandle(wlanHandle, nullptr);
        CloseHandle(completionEvent);
        return false;
    }

    const DWORD waitResult = WaitForSingleObject(completionEvent, 4000);
    const bool unregistered = unregisterNotifications(wlanHandle);
    const bool wlanClosed = WlanCloseHandle(wlanHandle, nullptr) == ERROR_SUCCESS;
    const bool closed = CloseHandle(completionEvent) != FALSE;

    if (!unregistered || !wlanClosed || !closed) {
        return false;
    }
    if (waitResult != WAIT_OBJECT_0) {
        return false;
    }

    return context.scanSucceeded.load(std::memory_order_acquire);
}

} // namespace Wifi
