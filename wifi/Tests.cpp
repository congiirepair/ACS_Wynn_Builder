#include "Lab.h"
#include "Graph.h"
#include <QtWidgets>
#include <QTemporaryDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTextStream>

namespace Wifi {
bool radioChecks();
bool telemetryChecks();
bool graphUiCheck(Lab &);
bool graphRefreshCheck(Lab &);
bool graphToolsCheck(Lab &);
int selfTest(QApplication &app) {
    QFile log("checks.txt");
    if (!log.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) return 2;
    QTextStream out(&log);
#define REQUIRE(x) do { if (!(x)) { out << "FAIL " << #x << " line " << __LINE__ << '\n'; out.flush(); log.flush(); return 2; } out << "ok " << #x << '\n'; out.flush(); log.flush(); } while (0)
    REQUIRE(radioChecks());
    REQUIRE(graphChecks());
    REQUIRE(telemetryChecks());
    REQUIRE(rsn(QByteArray::fromHex("0100000fac040100000fac040100000fac02")).contains("Personal"));
    REQUIRE(rsn(QByteArray::fromHex("0100000fac040100000fac040100000fac08")).contains("SAE"));
    REQUIRE(rsn(QByteArray::fromHex("0100000fac040100000fac040100000fac")).contains("unknown"));
    REQUIRE(channelFor(2412) == 1); REQUIRE(channelFor(2484) == 14);
    REQUIRE(channelFor(5180) == 36); REQUIRE(channelFor(5935) == 2);
    REQUIRE(channelFor(5975) == 5); REQUIRE(channelFor(7115) == 233);
    REQUIRE(channelFor(1234) == 0);
    REQUIRE(bandFor(2412).contains("2") && bandFor(5180).contains("5") && bandFor(5975).contains("6"));
    Radio r, t;
    decode(r, QByteArray::fromHex("0b050300ff0000"));
    REQUIRE(r.stations == 3 && r.load == 100);
    decode(t, QByteArray::fromHex("0b050300"));
    REQUIRE(t.stations == -1 && t.load == -1);
    REQUIRE(rsn(QByteArray::fromHex("0100000fac040100")).size() <= 64);
    Reading d0 = demo(0);
    REQUIRE(!d0.rows.isEmpty());
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString json = dir.filePath("survey.json"), csv = dir.filePath("survey.csv");
    REQUIRE(saveSurvey(json, d0).isEmpty());
    const Reading rd = openSurvey(json);
    REQUIRE(rd.rows.size() == d0.rows.size() && rd.adapter == d0.adapter);
    REQUIRE(rd.rows.first().beaconTU==100 && rd.rows.first().pmf=="Required");
    Reading blank = d0;
    blank.rows[0].country.clear();
    blank.rows[0].pmf.clear();
    blank.rows[0].basicRates.clear();
    REQUIRE(saveSurvey(json, blank).isEmpty());
    REQUIRE(openSurvey(json).rows.size() == blank.rows.size());
    {
        QFile file(json);
        REQUIRE(file.open(QIODevice::ReadOnly));
        QJsonObject obj = QJsonDocument::fromJson(file.readAll()).object();
        file.close();
        obj.remove(QStringLiteral("telemetry"));
        REQUIRE(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        REQUIRE(file.write(QJsonDocument(obj).toJson()) > 0);
        file.close();
        REQUIRE(!file.isOpen());
        REQUIRE(openSurvey(json).rows.size() == blank.rows.size());
    }
    REQUIRE(exportCsv(csv, d0.rows).isEmpty() && QFileInfo(csv).size() > 0);
    REQUIRE(!openSurvey(csv).error.isEmpty());
    Radio special;
    special.ssid = "=2+2";
    REQUIRE(exportCsv(csv, {special}).isEmpty());
    QFile safeCsv(csv);
    REQUIRE(safeCsv.open(QIODevice::ReadOnly));
    REQUIRE(safeCsv.readAll().contains(QByteArray("'=2+2")));
    Lab w(nullptr);
    w.resize(1024, 680); w.show(); app.processEvents();
    w.sample->click(); app.processEvents();
    REQUIRE(w.findChild<QTableWidget*>("radioFacts") && w.findChild<QTableWidget*>("radioFacts")->rowCount() >= 9);
    REQUIRE(w.mini && w.mini->isVisible());
    REQUIRE(leaders(&w).size()==3);
    REQUIRE(w.history.value(w.selected).size()==16);
    const QString pinned=w.selected;
    REQUIRE(w.channels->rowCount()>0);
    REQUIRE(w.net->rowCount() > 0);
    w.query->setText("__missing__"); app.processEvents();
    REQUIRE(w.net->rowCount()==0);
    REQUIRE(w.selected.isEmpty() && w.focusKey==pinned);
    w.query->clear();
    REQUIRE(w.selected==pinned);
    if (w.band->count() > 1) w.band->setCurrentIndex(1);
    if (w.security->count() > 1) w.security->setCurrentIndex(1);
    app.processEvents();
    w.band->setCurrentIndex(0);
    w.security->setCurrentIndex(0); w.query->clear(); app.processEvents();
    REQUIRE(w.net->rowCount() > 0);
    w.autoScan->click();
    REQUIRE(w.timer.isActive());
    w.autoScan->click();
    REQUIRE(!w.timer.isActive());
    w.baseline = w.data;
    w.baseline.rows[0].dbm = -55;
    w.baseline.rows[0].channel = 6;
    w.baseline.rows[0].mhz = 2437;
    w.baseline.rows[0].center = 2437;
    w.history.clear();
    const auto now = QDateTime::currentMSecsSinceEpoch();
    for(int i=1;i<=16;++i){
        auto h=demo(i);
        for(Radio &r:h.rows) r.stamp=now-(16-i)*15000;
        w.ingest(h);
    }
    REQUIRE(w.history.value(w.selected).size()==16);
    REQUIRE(w.findChild<QTableWidget*>("essGroups")->rowCount()==4); app.processEvents();
    REQUIRE(w.diff->rowCount()==12);
    bool matched = false;
    for (int i = 0; i < w.diff->rowCount(); ++i) {
        QTableWidgetItem *id = w.diff->item(i, 1);
        if (!id || id->text() != w.baseline.rows[0].bssid) continue;
        matched = true;
        REQUIRE(w.diff->item(i, 2) && w.diff->item(i, 2)->text() == "Changed");
        REQUIRE(w.diff->item(i, 5) && w.diff->item(i, 5)->text().toInt() == 13);
    }
    REQUIRE(matched);
    REQUIRE(w.advice->count()>0);
    w.net->selectRow(0); app.processEvents();
    REQUIRE(w.grab().save("wifi.png"));
    w.resize(1240, 800); app.processEvents();
    REQUIRE(w.grab().save("wide.png"));
    REQUIRE(graphUiCheck(w));
    REQUIRE(graphToolsCheck(w));
    for (int i = 0; i < w.tabs->count(); ++i) {
        w.tabs->setCurrentIndex(i); app.processEvents();
        REQUIRE(w.plot->isVisible());
        REQUIRE(w.grab().save(QString("wifi-%1.png").arg(i + 1)));
    }
    REQUIRE(graphRefreshCheck(w));
    w.demoMode = false;
    auto live=demo(17);
    live.adapter="Fixture";
    w.ingest(live);
    auto plus=live;
    plus.rows[1].bssid="02:00:00:00:00:FF";
    w.ingest(plus);
    REQUIRE(w.data.rows[1].fresh && !w.data.rows[0].fresh);
    auto cached = demo(17);
    cached.cached = true;
    cached.adapter = "Fixture";
    w.ingest(cached);
    REQUIRE(w.status->text().contains("Cached"));
    Reading err;
    err.error = "Test unavailable";
    w.ingest(err);
    REQUIRE(w.net->rowCount()==0 && w.status->text()==err.error);
    out << "PASS\n"; out.flush(); log.flush(); qInfo() << "PASS";
#undef REQUIRE
    return 0;
}
} // namespace Wifi
