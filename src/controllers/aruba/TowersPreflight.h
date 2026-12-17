#pragma once
#include <functional>
#include <QStringList>

QString checkTowersDefinitions(const QString &script, const QString &listing);
QString verifyTowersBeforeConfig(const QString &script, const QString &node,
                                 const std::function<bool(const QString &, QString &)> &readCommand);
