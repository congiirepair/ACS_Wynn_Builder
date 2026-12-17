#pragma once
#include <QStringList>

struct HostTrustProbeResult {
    bool trusted = false;
    bool needsApproval = false;
    QString errorMessage;
    QString stateLabel;
    QString fingerprint = "<unavailable>";
};
