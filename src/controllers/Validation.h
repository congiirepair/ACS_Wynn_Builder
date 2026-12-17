#pragma once
#include <QStringList>

bool safeCliValue(const QString &value);
bool validGroupList(const QStringList &groups);
bool numberInRange(const QString &value, int max);
bool validPassphrase(const QString &psk);
