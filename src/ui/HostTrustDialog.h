#pragma once
#include "networking/DeploymentOptions.h"
#include "networking/HostTrust.h"
#include <QStringList>
class QWidget;

bool confirmHostKey(QWidget *parent, const QString &ip, const HostTrustProbeResult &trustResult,
                    bool cisco);
bool ensureTrustedHost(QWidget *parent, const QString &ip, const QString &user,
                       const DeploymentOptions &deployOptions, QString *errorMessage = nullptr);
