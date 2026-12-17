#pragma once
#include <QtGlobal>
#include <QStringList>

constexpr int kCiscoPromptTimeoutMs = 20000;
constexpr int kCiscoQuietWindowMs = 1200;
constexpr int kCiscoReadPollMs = 100;
constexpr int kCiscoLoginRetryTimeoutMs = 3000;
constexpr int kCiscoLoginOverallTimeoutMs = 15000;
constexpr int kControllerTcpProbeTimeoutMs = 2500;
constexpr qint64 kTrustedControllerPreflightCacheMs = 30000;
constexpr long kCiscoTrustCheckTimeoutSeconds = 8;
constexpr long kCiscoSessionConnectTimeoutSeconds = 20;
constexpr long kArubaTrustCheckTimeoutSeconds = 10;
constexpr long kArubaSessionConnectTimeoutSeconds = 10;
constexpr int kCommandQuietWindowMs = 250;
constexpr int kDefaultCommandMaxWaitMs = 2000;
constexpr int kPromptTailScanChars = 400;
