#pragma once
#include "controllers/Sites.h"
#include "statistics/ControllerStatistics.h"
#include <functional>
#include <QStringList>

QList<Statistics::Target> statisticsTargets(const ApGroupData &data);
Statistics::Snapshot collectStatistics(const Statistics::Target &target,
                                       const std::function<bool(const QString &, QString *)> &response);
