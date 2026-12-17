#pragma once
#include "controllers/Sites.h"
#include <QStringList>
#include <QJsonObject>

QJsonObject bundledTowersConfig();
void loadWynnTowers(const QJsonObject &obj, ApGroupData &data);
