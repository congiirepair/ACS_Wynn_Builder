#pragma once
#include <QStringList>

int extractSuggestedCiscoWlanId(const QString &summarizedOutput);
QString sanitizeCiscoWlanSummaryTranscript(const QString &rawSummary);
QString summarizeCiscoWlanIds(const QString &rawSummary);
bool fetchCiscoWlanSummaryTrusted(const QString &ip, const QString &user, const QString &pass,
                                  QString *output, QString *errorMessage);
