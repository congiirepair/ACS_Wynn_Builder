#pragma once
#include "networking/DeploymentOptions.h"
#include "networking/HostTrust.h"
#include <QStringList>

QString normalizedControllerIdentity(QString value);
bool hasFreshTrustedControllerPreflight(const QString &ip, const QString &user,
                                        const DeploymentOptions &deployOptions);
void rememberTrustedControllerPreflight(const QString &ip, const QString &user,
                                        const DeploymentOptions &deployOptions);
void clearTrustedControllerPreflightCache();
bool probeControllerEndpoint(const QString &ip, int port, int timeoutMs, QString *errorMessage);
HostTrustProbeResult inspectTrustedHost(const QString &ip, const QString &user,
                                        const DeploymentOptions &deployOptions);
bool saveTrustedHost(const QString &ip, const QString &user, const DeploymentOptions &deployOptions,
                     const QString &expected, QString *errorMessage);
