#include "controllers/Validation.h"
#include <QRegularExpression>
#include <algorithm>

bool safeCliValue(const QString &value) {
    static const QRegularExpression unsafe(R"(["\\\x00-\x1f\x7f-\x9f\x{2028}\x{2029}])");
    return !value.contains(unsafe);
}

bool validGroupList(const QStringList &groups) {
    return std::all_of(groups.begin(), groups.end(), [](const QString &g) {
        return !g.trimmed().isEmpty() && safeCliValue(g);
    });
}

bool numberInRange(const QString &value, int max) {
    static const QRegularExpression number(R"(^[0-9]{1,4}\z)");
    return number.match(value).hasMatch() && value.toInt() > 0 && value.toInt() <= max;
}

bool validPassphrase(const QString &psk) {
    static const QRegularExpression printable(R"(^[ -~]{8,63}\z)");
    return printable.match(psk).hasMatch() && safeCliValue(psk);
}
