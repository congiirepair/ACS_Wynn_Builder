#include "application/ACS_Wynn_Builder.h"
#include "updates/Version.h"

QString normalizeVersionLabel(QString version) {
    version = version.trimmed();
    if (version.startsWith('v', Qt::CaseInsensitive))
        version.remove(0, 1);
    return version;
}

static QStringList splitVersionTokenParts(const QString &token) {
    return token.split(QRegularExpression(R"([.-])"), Qt::SkipEmptyParts);
}

QString versionCore(const QString &version) {
    return normalizeVersionLabel(version).section('-', 0, 0);
}

QString versionPrerelease(const QString &version) {
    const QString normalized = normalizeVersionLabel(version);
    return normalized.contains('-') ? normalized.section('-', 1) : QString();
}

bool selectGithubReleaseObject(const QJsonDocument &document, bool preferPrerelease,
                               QJsonObject *selectedRelease) {
    if (!selectedRelease)
        return false;

    if (document.isObject()) {
        *selectedRelease = document.object();
        return true;
    }

    if (!document.isArray())
        return false;

    const QJsonArray releases = document.array();
    for (const QJsonValue &releaseValue : releases) {
        if (!releaseValue.isObject())
            continue;

        const QJsonObject release = releaseValue.toObject();
        if (release.value("draft").toBool(false))
            continue;
        if (release.value("prerelease").toBool(false) != preferPrerelease)
            continue;
        *selectedRelease = release;
        return true;
    }

    return false;
}

int ACS_Wynn_Builder::compareVersionStrings(const QString &left, const QString &right) const {
    const QString normalizedLeft = normalizeVersionLabel(left);
    const QString normalizedRight = normalizeVersionLabel(right);
    const QString leftCore = normalizedLeft.section('-', 0, 0);
    const QString rightCore = normalizedRight.section('-', 0, 0);
    const QString leftPrerelease =
        normalizedLeft.contains('-') ? normalizedLeft.section('-', 1) : QString();
    const QString rightPrerelease =
        normalizedRight.contains('-') ? normalizedRight.section('-', 1) : QString();

    const QStringList leftParts = leftCore.split('.', Qt::SkipEmptyParts);
    const QStringList rightParts = rightCore.split('.', Qt::SkipEmptyParts);
    const int count = qMax(leftParts.size(), rightParts.size());

    for (int i = 0; i < count; ++i) {
        bool leftOk = false;
        bool rightOk = false;
        const int leftValue = i < leftParts.size() ? leftParts[i].toInt(&leftOk) : 0;
        const int rightValue = i < rightParts.size() ? rightParts[i].toInt(&rightOk) : 0;

        if (leftOk && rightOk) {
            if (leftValue < rightValue)
                return -1;
            if (leftValue > rightValue)
                return 1;
            continue;
        }

        const QString leftPart = i < leftParts.size() ? leftParts[i] : QString();
        const QString rightPart = i < rightParts.size() ? rightParts[i] : QString();
        const int textCompare = QString::compare(leftPart, rightPart, Qt::CaseInsensitive);
        if (textCompare < 0)
            return -1;
        if (textCompare > 0)
            return 1;
    }

    if (leftPrerelease.isEmpty() && !rightPrerelease.isEmpty())
        return 1;
    if (!leftPrerelease.isEmpty() && rightPrerelease.isEmpty())
        return -1;
    if (!leftPrerelease.isEmpty() && !rightPrerelease.isEmpty()) {
        const QStringList leftPreParts = splitVersionTokenParts(leftPrerelease);
        const QStringList rightPreParts = splitVersionTokenParts(rightPrerelease);
        const int preCount = qMax(leftPreParts.size(), rightPreParts.size());
        for (int i = 0; i < preCount; ++i) {
            const QString leftPart = i < leftPreParts.size() ? leftPreParts[i] : QString();
            const QString rightPart = i < rightPreParts.size() ? rightPreParts[i] : QString();
            bool leftOk = false;
            bool rightOk = false;
            const int leftValue = leftPart.toInt(&leftOk);
            const int rightValue = rightPart.toInt(&rightOk);

            if (leftOk && rightOk) {
                if (leftValue < rightValue)
                    return -1;
                if (leftValue > rightValue)
                    return 1;
                continue;
            }

            if (leftPart.isEmpty() && !rightPart.isEmpty())
                return -1;
            if (!leftPart.isEmpty() && rightPart.isEmpty())
                return 1;

            const int textCompare = QString::compare(leftPart, rightPart, Qt::CaseInsensitive);
            if (textCompare < 0)
                return -1;
            if (textCompare > 0)
                return 1;
        }
    }

    return 0;
}
