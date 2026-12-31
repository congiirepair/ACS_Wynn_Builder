#include "Model.h"
#include <QSaveFile>

namespace Wifi {
namespace {
QString csvText(const QString &s) {
    if (s.isEmpty()) return {};
    QString v = s;
    int i = 0;
    bool bad = false;
    while (i < v.size() && v.at(i).isSpace()) {
        if (v.at(i) == QLatin1Char('\t') || v.at(i) == QLatin1Char('\r') || v.at(i) == QLatin1Char('\n')) bad = true;
        ++i;
    }
    if (i < v.size() && QStringLiteral("=+-@").contains(v.at(i))) bad = true;
    if (bad) v.prepend(QLatin1Char('\''));
    v.replace(QLatin1Char('"'), QStringLiteral("\"\""));
    v.prepend(QLatin1Char('"'));
    v.append(QLatin1Char('"'));
    return v;
}
QString isoTime(qint64 t) {
    if (t <= 0) return {};
    QDateTime d = t > 100000000000LL ? QDateTime::fromMSecsSinceEpoch(t) : QDateTime::fromSecsSinceEpoch(t);
    return d.toUTC().toString(Qt::ISODate);
}
}
QString exportCsv(QString path, const QList<Radio> &rows) {
    QStringList out{QStringLiteral("SSID,BSSID,band,primary MHz,channel,width MHz,dBm,security,PHY,advertised utilization %,station count,quality %,highest listed Mbps,UTC ISO time")};
    for (const Radio &r : rows) {
        out << QStringList{csvText(r.ssid), csvText(r.bssid), csvText(r.band), r.mhz > 0 ? QString::number(r.mhz) : QString(), r.channel > 0 ? QString::number(r.channel) : QString(), r.width > 0 ? QString::number(r.width) : QString(), r.dbm != -128 ? QString::number(r.dbm) : QString(), csvText(r.security), csvText(r.phy), r.load >= 0 ? QString::number(r.load) : QString(), r.stations >= 0 ? QString::number(r.stations) : QString(), r.quality >= 0 ? QString::number(r.quality) : QString(), r.maxRate > 0 ? QString::number(r.maxRate, 'g', 12) : QString(), isoTime(r.stamp)}.join(QLatin1Char(','));
    }
    const QByteArray data = (out.join(QLatin1Char('\n')) + QLatin1Char('\n')).toUtf8();
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) return file.errorString().isEmpty() ? QStringLiteral("Open failed") : file.errorString();
    if (file.write(data) != data.size()) { file.cancelWriting(); return file.errorString().isEmpty() ? QStringLiteral("Write failed") : file.errorString(); }
    if (!file.commit()) return file.errorString().isEmpty() ? QStringLiteral("Commit failed") : file.errorString();
    return {};
}
}
