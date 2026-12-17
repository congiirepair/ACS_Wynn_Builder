#pragma once
#include "controllers/Sites.h"
#include <QStringList>

bool existingTowersDestination(const QString &name);
bool customDestination(const QString &name);
bool allowedTowersGroup(const QString &name, const ApGroupData &data);
QString siteDisplayName(int site);
bool matchesArubaTarget(const QString &script, int site, const ApGroupData &data);
QString nodeCommandForSite(int site, const QString &path);
