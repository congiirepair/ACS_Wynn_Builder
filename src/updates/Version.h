#pragma once
#include <QStringList>
#include <QJsonObject>

QString normalizeVersionLabel(QString version);
QString versionCore(const QString &version);
QString versionPrerelease(const QString &version);
bool selectGithubReleaseObject(const QJsonDocument &document, bool preferPrerelease,
                               QJsonObject *selectedRelease);
