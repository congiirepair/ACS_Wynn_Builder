#if !defined(ACS_FORM_CHECKS)
#error Build using CONFIG+=qa_tests or CONFIG+=release_checks.
#endif
#include "application/ACS_Wynn_Builder.h"
#include "controllers/SiteConfig.h"
#include "controllers/Sites.h"
#include "controllers/WlanConfig.h"
#include "controllers/aruba/ArubaConfig.h"
#include "controllers/aruba/Profiles.h"
#include "controllers/aruba/TowersPreflight.h"
#include "networking/Authentication.h"
#include "networking/Deployment.h"
#include "networking/Protocol.h"
#include "networking/ShellProtocol.h"
#include "networking/SshClient.h"
#include "provisioning/OrderImport.h"
#include "statistics/ControllerReader.h"
#include "statistics/ControllerStatistics.h"
#include "ui/ActionButtons.h"
#include "ui/ProvisioningWizard.h"
#include "ui/chomp/TechChomp.h"
#ifdef ACS_ROOM_PROVISIONING
#include "provisioning/rooms/SuitePanel.h"
#endif
#ifdef ACS_AIRWAVE
#include "reporting/AirWaveReports.h"
#endif

#include "WorkspaceChecks.h"
#include <QtWidgets>
static int checks = 0;
#define CHECK(condition)                                                                                   \
    do {                                                                                                   \
        ++checks;                                                                                          \
        if (!(condition)) {                                                                                \
            fprintf(stderr, "FAILED line %d: %s\n", __LINE__, #condition);                                 \
            return 1;                                                                                      \
        }                                                                                                  \
    } while (false)
#include "ChompChecks.h"

int main(int argc, char **argv) {
    QApplication app(argc, argv);
#ifdef ACS_AIRWAVE
    const bool smoke = app.arguments().contains("--airwave-smoke");
    CHECK(QGuiApplication::platformName() == (smoke ? "windows" : "offscreen"));
#else
    CHECK(QGuiApplication::platformName() == "offscreen");
#endif
    QStandardPaths::setTestModeEnabled(true);
    QTemporaryDir temp;
    CHECK(temp.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, temp.path());
    ACS_Wynn_Builder window;
    window.show();
#ifdef ACS_BUNDLED_SATOSHI
    for (const char *name : {"entry_essid", "entry_vlan", "btn_generate", "text_output"}) {
        const auto *widget = window.findChild<QWidget *>(name);
        CHECK(widget && QFontInfo(widget->font()).family().startsWith("Satoshi"));
    }
#endif
    auto snap = [&](QString file, int width = 1069, int height = 656) {
        window.resize(width, height);
        app.processEvents();
        app.processEvents();
        window.grab().save(file + ".png");
    };
    auto *tabs = window.findChild<QTabWidget *>("siteTabs");
    auto *mode = window.findChild<QTabBar *>("modeSwitcher");
    auto *action = window.findChild<QComboBox *>("towersAction");
    auto *group = window.findChild<QLineEdit *>("customAcsGroup");
    auto *existing = window.findChild<QLineEdit *>("towersExisting");
    auto *role = window.findChild<QComboBox *>("towersRole");
    auto *out = window.findChild<QPlainTextEdit *>("text_output");
    auto *ssid = window.findChild<QLineEdit *>("entry_essid");
    auto *vlan = window.findChild<QLineEdit *>("entry_vlan");
    auto *psk = window.findChild<QLineEdit *>("entry_psk");
    auto *deploy = window.findChild<QPushButton *>("btn_deploy");
    auto *remove = window.findChild<QPushButton *>("btn_remove");
    auto *create = window.findChild<QPushButton *>("btn_generate");
    auto *reset = window.findChild<QPushButton *>("btn_reset");
    auto *imports = window.findChild<QAction *>("importOrder");
    CHECK(imports && !window.findChild<QPushButton *>("importOrder"));
    auto *security = window.findChild<QComboBox *>("combo_auth");
    auto *node = window.findChild<QLineEdit *>("entry_path");
    auto *buyout = window.findChild<QFrame *>("buyoutOptionsFrame");
    CHECK(tabs && role && action && group && existing && out && deploy && remove && create &&
          tabs->count() == 3);
    CHECK(!window.findChild<QWidget *>("roomPanel") && !window.findChild<QWidget *>("roomSearch"));
    const auto sites = window.findChildren<QPushButton *>("siteLink");
    CHECK(sites.size() == 3);
    auto *reports = window.findChild<QPushButton *>("airWaveReports");
#ifdef ACS_AIRWAVE
    if (smoke) {
        const bool singleReport = app.arguments().contains("--single-report");
        const bool recover = app.arguments().contains("--recover-report");
        bool rechecked = false;
        const bool catalogTest = app.arguments().contains("--catalog-report");
        const bool missing = app.arguments().contains("--missing-report");
        const bool leavePending = app.arguments().contains("--leave-pending");
        const bool removeTest = app.arguments().contains("--delete-reports");
        const bool deniedTest = app.arguments().contains("--deny-deletion");
        const bool refuseApply =
            app.arguments().contains("--wrong-review") || app.arguments().contains("--mixed-review") ||
            app.arguments().contains("--multiple-apply") || app.arguments().contains("--wrong-id-list") ||
            app.arguments().contains("--conflict-review");
        bool deletionStarted = false;
        bool leftPending = false, picked = false;
        bool browsed = false, refreshed = false;
        int pdfCloses = 0;
        sites.at(WynnEncore)->click();
        CHECK(reports && reports->isVisible());
        bool retried = false, prepared = false, filled = false, loaded = false;
        int attempts = 0;
        bool denied = false;
        QTimer poll;
        QObject::connect(&poll, &QTimer::timeout, &window, [&] {
            if (auto *choice = window.findChild<QDialog *>("airWavePicker");
                choice && choice->isVisible()) {
                auto *stations = choice->findChild<QPushButton *>("reportsStations");
                auto *wynn = choice->findChild<QPushButton *>("reportsWynn");
                if (!stations || !stations->isEnabled() || !wynn || wynn->isEnabled())
                    choice->reject();
                else
                    stations->click();
                return;
            }
            auto *dialog = window.findChild<QDialog *>("stationsReports");
            if (!dialog)
                return;
            auto *save = dialog->findChild<QPushButton *>("airWaveSave");
            auto *preview = dialog->findChild<QWidget *>("reportPreview");
            auto *pdf = dialog->findChild<QDialog *>("airWavePdfWindow");
            auto *caption = dialog->findChild<QLabel *>("pdfStatus");
            if (!pdf || !caption || preview->window() != pdf || save->window() != pdf ||
                dialog->findChild<QPushButton *>("airWaveContinue")) {
                dialog->reject();
                return;
            }
            if (preview->isVisible() && !save->isVisible()) {
                dialog->reject();
                return;
            }
            auto *retry = dialog->findChild<QPushButton *>("airWaveRetry");
            if (!retried && retry && retry->isVisible() && save && !save->isVisible()) {
                for (auto *label : dialog->findChildren<QLabel *>())
                    retried |= label->text().contains("company VPN");
                retry->click();
                return;
            }
            auto *prepare = dialog->findChild<QPushButton *>("airWavePrepare");
            auto *status = dialog->findChild<QLabel *>("reportStatus");
            auto *recheck = dialog->findChild<QPushButton *>("airWaveRecheck");
            if (recheck && recheck->isVisible()) {
                if (!recover || rechecked || !status->text().startsWith("P3 ") || save->isVisible() ||
                    preview->isVisible() || !filled) {
                    qWarning() << status->text();
                    dialog->reject();
                    return;
                }
                rechecked = true;
                recheck->click();
                return;
            }
            auto *signin = dialog->findChild<QPushButton *>("airWaveSignIn");
            if (!denied && status && status->text().contains("HTTP 403") && retry->isVisible()) {
                denied = true;
                retry->click();
                return;
            }
            if (signin->isVisible() && (attempts == 0 || (attempts == 1 && denied))) {
                ++attempts;
                dialog->findChild<QLineEdit *>("airWaveUser")->setText("operator+1");
                auto *secret = dialog->findChild<QLineEdit *>("airWaveSecret");
                secret->setText("offline &+=/%é");
                signin->click();
                prepared = secret->text().isEmpty();
                return;
            }
            auto *table = dialog->findChild<QTableWidget *>("generatedTable");
            auto *refresh = dialog->findChild<QPushButton *>("refreshReports");
            if (refuseApply && deletionStarted &&
                dialog->findChild<QPushButton *>("browseReports")->isVisible()) {
                loaded = status->text().endsWith("Apply was not clicked.");
                dialog->reject();
                return;
            }
            if (removeTest && table->isVisible() && refresh->isEnabled()) {
                auto *remove = dialog->findChild<QPushButton *>("deleteReports");
                if (deletionStarted) {
                    loaded = !refuseApply &&
                             (deniedTest ? status->text().startsWith("Deletion unverified") &&
                                               table->rowCount() == 5
                                         : status->text().endsWith("· 3") && table->rowCount() == 2 &&
                                               table->item(0, 6)->text() == "401" &&
                                               table->item(1, 6)->text() == "405");
                    if (!loaded)
                        qWarning() << status->text() << table->rowCount();
                    dialog->reject();
                    return;
                }
                if (table->rowCount() != 5 || table->item(0, 0)->data(Qt::CheckStateRole).isValid()) {
                    dialog->reject();
                    return;
                }
                auto *query = dialog->findChild<QLineEdit *>("searchReports");
                table->item(1, 0)->setCheckState(Qt::Checked);
                query->setText("teammate");
                if (remove->isEnabled()) {
                    dialog->reject();
                    return;
                }
                query->clear();
                for (int row = 1; row <= 3; ++row)
                    table->item(row, 0)->setCheckState(Qt::Checked);
                if (!remove->isEnabled() || !remove->text().contains("(3)")) {
                    dialog->reject();
                    return;
                }
                deletionStarted = true;
                filled = true;
                remove->click();
                if (remove->isEnabled() || table->isVisible()) {
                    dialog->reject();
                    return;
                }
                return;
            }
            if ((missing || leavePending) && filled) {
                auto *browse = dialog->findChild<QPushButton *>("browseReports");
                if (leavePending && !leftPending && browse->isVisible()) {
                    for (auto *label : dialog->findChildren<QLabel *>())
                        if (label->isVisible() && label->text().startsWith("AirWave pending"))
                            leftPending = true;
                    if (leftPending)
                        browse->click();
                    return;
                }
                if (!picked && table->isVisible() && refresh->isEnabled()) {
                    auto *open = dialog->findChild<QPushButton *>("openGeneratedPdf");
                    if (open->isEnabled() ||
                        dialog->findChild<QLineEdit *>("searchReports")->text() != "Group A" ||
                        table->rowCount() != 4 || table->item(3, 6)->text() != "404") {
                        qWarning() << "Unexpected fallback list" << table->rowCount() << status->text();
                        dialog->reject();
                        return;
                    }
                    table->selectRow(3);
                    picked = true;
                    open->click();
                }
                if (save->isVisible() && preview->isVisible()) {
                    if (!picked || leftPending != leavePending || !caption->text().endsWith("ID 404")) {
                        dialog->reject();
                        return;
                    }
                    ++pdfCloses;
                    pdf->close();
                } else if (pdfCloses && table->isVisible() && refresh->isEnabled()) {
                    loaded = dialog->isVisible() && prepare->isVisible() && !signin->isVisible();
                    dialog->reject();
                }
                return;
            }
            if (catalogTest && browsed && prepare->isVisible() && !pdf->isVisible() && table->isVisible() &&
                refresh->isEnabled()) {
                const bool returned = table->rowCount() == 4 && table->isRowHidden(1) &&
                                      !table->isRowHidden(3) &&
                                      !dialog->findChild<QPushButton *>("openGeneratedPdf")->isEnabled() &&
                                      !save->isVisible();
                if (returned && pdfCloses == 1) {
                    table->selectRow(3);
                    dialog->findChild<QPushButton *>("openGeneratedPdf")->click();
                    return;
                }
                loaded = returned && pdfCloses == 2;
                dialog->reject();
                return;
            }
            if (!browsed && table && table->isVisible() && refresh->isEnabled()) {
                if (table->rowCount() != 4) {
                    qWarning() << status->text() << table->rowCount();
                    dialog->reject();
                    return;
                }
                if (!catalogTest) {
                    browsed = true;
                    prepare->click();
                    return;
                }
                if (!refreshed) {
                    refreshed = true;
                    refresh->click();
                    return;
                }
                auto *open = dialog->findChild<QPushButton *>("openGeneratedPdf");
                auto *query = dialog->findChild<QLineEdit *>("searchReports");
                table->selectRow(0);
                if (open->isEnabled()) {
                    dialog->reject();
                    return;
                }
                table->selectRow(2);
                if (open->isEnabled()) {
                    dialog->reject();
                    return;
                }
                table->selectRow(1);
                if (!open->isEnabled()) {
                    dialog->reject();
                    return;
                }
                query->setText("teammate balcony 404");
                if (open->isEnabled() || !table->isRowHidden(0) || !table->isRowHidden(1) ||
                    !table->isRowHidden(2) || table->isRowHidden(3)) {
                    dialog->reject();
                    return;
                }
                table->selectRow(3);
                if (!open->isEnabled()) {
                    dialog->reject();
                    return;
                }
                browsed = filled = true;
                open->click();
                return;
            }
            if (auto *picker = dialog->findChild<QDialog *>("airWaveSelection"); picker && !filled) {
                auto *start = picker->findChild<QDateEdit *>("reportStart");
                auto *end = picker->findChild<QDateEdit *>("reportEnd");
                auto *list = picker->findChild<QListWidget *>("reportSsids");
                auto *fill = picker->findChild<QPushButton *>("fillReport");
                auto *open = picker->findChild<QPushButton *>("openExistingReport");
                if (!open || open->isEnabled()) {
                    picker->reject();
                    return;
                }
                if (!start || !end || !start->calendarPopup() || !end->calendarPopup() || !list || !fill ||
                    fill->isEnabled() || list->count() != 3) {
                    picker->reject();
                    return;
                }
                list->item(0)->setCheckState(Qt::Checked);
                if (fill->text() != "Generate Report" || !fill->isEnabled()) {
                    picker->reject();
                    return;
                }
                auto validEnd = end->date();
                end->setDate(start->date());
                if (fill->isEnabled() || open->isEnabled()) {
                    picker->reject();
                    return;
                }
                end->setDate(validEnd);
                for (auto *field : picker->findChildren<QLineEdit *>())
                    if (field->placeholderText() == "Search SSIDs")
                        field->setText("second");
                if (!list->item(0)->isHidden() || list->item(2)->isHidden()) {
                    picker->reject();
                    return;
                }
                if (!singleReport)
                    list->item(2)->setCheckState(Qt::Checked);
                filled = true;
                if (app.arguments().contains("--existing-report"))
                    open->click();
                else
                    fill->click();
                return;
            }
            if (catalogTest && save->isVisible() && preview->isVisible()) {
                if (!caption->text().startsWith("Group A · ") || !caption->text().endsWith("ID 404")) {
                    dialog->reject();
                    return;
                }
                if (++pdfCloses == 1)
                    pdf->findChild<QPushButton *>("closePdf")->click();
                else
                    pdf->close();
                return;
            }
            if (!catalogTest && caption->text() == (singleReport ? "Group A" : "Group A, Second & third") &&
                save->isVisible() && preview->isVisible() && pdf->isVisible() && !prepare->isVisible()) {
                loaded = true;
                dialog->reject();
            }
        });
        poll.start(100);
        QTimer::singleShot(40000, &window, [&] {
            if (auto *dialog = window.findChild<QDialog *>("stationsReports")) {
                qWarning() << dialog->findChild<QLabel *>("reportStatus")->text();
                if (auto *picker = dialog->findChild<QDialog *>("airWaveSelection"))
                    picker->reject();
                dialog->reject();
            }
        });
        reports->click();
        CHECK(tabs->currentIndex() == WynnEncore && retried && denied && attempts == 2 && prepared &&
              filled && loaded && rechecked == recover && !window.findChild<QDialog *>("stationsReports"));
        if (refuseApply)
            puts("PASS mismatched or ambiguous confirmation blocked before Apply.");
        else if (removeTest)
            puts(
                deniedTest
                    ? "PASS deletion denial stopped without retry."
                    : "PASS one Delete selected click, hidden checks cleared, cross-page removal and preserved duplicate and pending runs.");
        else if (missing)
            puts("PASS unknown landing and missing match returned to filtered list, one submission.");
        else if (leavePending)
            puts("PASS left pending lookup and opened selected PDF, one submission.");
        else if (catalogTest)
            puts(
                "PASS selected duplicate run, closed PDF by button and X, reopened in one session with zero submissions.");
        else if (recover)
            puts("PASS invalid export rejected, Check again retrieved PDF with one report submission.");
        else if (app.arguments().contains("--existing-report"))
            puts("PASS existing report to PDF with zero submissions.");
        else if (app.arguments().contains("--paged-report"))
            puts(singleReport
                     ? "PASS single SSID, formatted midnight, redirect, pending row and downloaded PDF."
                     : "PASS combined SSIDs, redirect, sorted pending list and downloaded PDF.");
        else
            puts(
                singleReport
                    ? "PASS single SSID, separate columns, preserved Client Count, matching PDF."
                    : "PASS combined SSIDs, collapsed tree, delayed double-click, browser drag, matching PDF.");
        return 0;
    }
    CHECK(reports && reports->isVisible() && !reports->isCheckable());
    CHECK(AirWave::allowed(QUrl("https://airwave.coxhn.net/reports?id=1")));
    for (const auto *url : {"http://airwave.coxhn.net/", "https://airwave.coxhn.net:8443/",
                            "https://airwave.coxhn.net.example.org/", "https://user@airwave.coxhn.net/",
                            "https://airwave.coxhn.net@example.org/", "file:///example", "about:blank"})
        CHECK(!AirWave::allowed(QUrl(url)));
#else
    CHECK(!reports);
#endif
    CHECK(ChompChecks::run(window) == 0);
    auto *stats = window.findChild<QPushButton *>("statistics");
    CHECK(stats && stats->isVisible() && !stats->isCheckable());
    CHECK(imports->shortcut() == QKeySequence("Ctrl+I"));
    ApGroupData statsSites;
    statsSites.towers = {"192.0.2.3", towersConfigNode, {}, {}};
    const auto targets = statisticsTargets(statsSites);
    CHECK(targets.size() == 4);
    const QStringList selections = {"cd /md/WYNN-ENCORE-CONV", "change-config-node /mm",
                                    "cd /md/WYNN-ENCORE"};
    for (int i = 0; i < selections.size(); ++i) {
        CHECK(targets[i].ip == statsSites.target(i).ip &&
              targets[i].nodePath() == statsSites.target(i).path);
        CHECK(Statistics::commands(targets[i]) ==
              QStringList({"no paging", selections[i], "show ap database-summary", "show ap essid"}));
    }
    CHECK(Statistics::commands(targets.last()) ==
          QStringList({"config paging disable", "show ap join stats summary all", "show wlan summary",
                       "show client summary"}));
    statsSites.wynn.path = "/md/alternate-convention";
    CHECK(statisticsTargets(statsSites)[WynnEncore].nodeCommand == "cd /md/alternate-convention");
    statsSites.wynn.path = "/md/invalid\nconfigure terminal";
    CHECK(Statistics::commands(statisticsTargets(statsSites)[WynnEncore]).isEmpty());
    const QString apSummary =
        "AP Database Summary\nAP Mode   Total Up   Total Down   Total Upgrading\nAccess Points   125  3   0\nAir Monitors   20  5  0\n";
    const QString essids = "ESSID Summary\nESSID  APs  MBSSID Tx BSS  Clients  VLAN(s)  Encryption\n"
                           "------------------  ---  -------------  -------  -------  ----------\n"
                           "Summit Guest        124  120            63       310      Open\n"
                           "Summit Crew         20   0              22       312      WPA2 PSK AES\n"
                           "Meeting Room 601    4    0              15       311      WPA2 PSK AES\n"
                           "Event 2             1    0              0        321      Open\nNum ESSID:4\n";
    const auto statsAruba = Statistics::parse(false, {"", "", apSummary, essids});
    CHECK(statsAruba.complete() && statsAruba.online == 125 && statsAruba.offline == 3);
    CHECK(statsAruba.clients == 100 && statsAruba.wlans == 4 &&
          statsAruba.networks.value("Meeting Room 601").clients == 15);
    CHECK(statsAruba.networks.value("Summit Guest").aps == 124 && statsAruba.share(22) == 22);
    const auto oldAruba = Statistics::parse(
        false, {"", "", apSummary,
                "ESSID APs Clients VLAN(s) Encryption\nGuest WiFi 12 2 80 Open\nNum ESSID:1\n"});
    CHECK(oldAruba.complete() && oldAruba.networks.value("Guest WiFi").clients == 2);
    CHECK(!Statistics::parse(false,
                             {"", "", apSummary, QString(essids).replace("Num ESSID:4", "Num ESSID:5")})
               .complete());
    const auto empty = Statistics::parse(false, {"", "", apSummary, "Num ESSID:0\n"});
    CHECK(empty.complete() && empty.share(0) == 0 && empty.networks.isEmpty());
    const auto wrappedAPs = Statistics::parse(
        false,
        {"", "",
         "AP   Mode   Total\tUp  Total\nDown   RAP Up\nAccess   Points   1,245   12   3\nWired Access Points 14 9\n",
         essids});
    CHECK(wrappedAPs.complete() && wrappedAPs.online == 1245 && wrappedAPs.offline == 12);
    const auto networksOnly = Statistics::parse(
        false, {"", "", "AP Mode  Total Up  Total Down\nWired Access Points 4 1\n", essids});
    CHECK(networksOnly.usable() && !networksOnly.hasAPs() && networksOnly.clients == 100 &&
          networksOnly.wlans == 4);
    const auto apsOnly = Statistics::parse(
        false, {"", "", apSummary, QString(essids).replace("Num ESSID:4", "Num ESSID:7")});
    CHECK(apsOnly.usable() && !apsOnly.hasNetworks() && apsOnly.networks.isEmpty() &&
          apsOnly.online == 125);
    CHECK(!Statistics::parse(false, {"", "", "", ""}).usable());
    CHECK(Statistics::databaseTotal("Total APs: 125\nTotal APs: 125\n") == -1);
    CHECK(Statistics::databaseTotal("Total APs:0\n") == 0);
    CHECK(Statistics::databaseTotal("No AP data") == -1);
    const QStringList countQueries = {"show ap database status up | include Total",
                                      "show ap database status down | include Total",
                                      "show ap database | include Total"};
    for (const QString scenario :
         {"ok", "refused", "inconsistent", "wrongNode", "noTotals", "noSSIDs", "neither", "dropped"}) {
        QStringList sent;
        const auto result =
            collectStatistics(targets[WynnEncore], [&](const QString &command, QString *reply) {
                sent.append(command);
                const int index = countQueries.indexOf(command);
                const bool switched = scenario == "wrongNode" && index == 1;
                *reply = command + "\r\n";
                bool accepted = true;
                if (command == "show ap database-summary") {
                    if (scenario == "dropped") {
                        reply->clear();
                        return false;
                    }
                    accepted = scenario != "refused";
                    *reply += accepted ? "Unrecognized summary\n" : "% Invalid command\n";
                }
                if (command == "show ap essid" && scenario != "noSSIDs" && scenario != "neither")
                    *reply += essids;
                if (index >= 0 && scenario != "noTotals" && scenario != "neither") {
                    const int counts[] = {125, 3, scenario == "inconsistent" ? 127 : 128};
                    *reply += "Total APs: " + QString::number(counts[index]) + "\n";
                }
                *reply += switched ? "(MC) [mm] #" : "(MC) [WYNN-ENCORE-CONV] #";
                return accepted;
            });
        CHECK(!sent.contains("cd /mm"));
        if (scenario == "ok" || scenario == "refused") {
            CHECK(result.complete() && result.online == 125 && result.offline == 3 &&
                  result.clients == 100);
            CHECK(sent == Statistics::commands(targets[WynnEncore]) + countQueries);
        } else if (scenario == "noSSIDs") {
            CHECK(result.usable() && result.hasAPs() && !result.hasNetworks() && result.networks.isEmpty());
        } else if (scenario == "wrongNode" || scenario == "neither" || scenario == "dropped") {
            CHECK(!result.usable() && !result.error.isEmpty() && result.networks.isEmpty());
            if (scenario == "wrongNode")
                CHECK(sent.size() == 6);
            if (scenario == "dropped")
                CHECK(sent.size() == 3);
        } else {
            CHECK(result.usable() && !result.hasAPs() && result.networks.size() == 4 &&
                  result.share(15) == 15);
        }
    }
    for (int i = 0; i < selections.size(); ++i) {
        const auto &target = targets[i];
        const auto expectedNode = target.nodePath().section('/', -1);
        for (int mismatch : {-1, 1, 2, 3}) {
            QStringList sent;
            const auto snapshot = collectStatistics(target, [&](const QString &command, QString *reply) {
                const int step = sent.size();
                sent.append(command);
                const auto wrongNode = i == Stations ? "WYNN-ENCORE-CONV" : "mm";
                const QString node = step == 0 ? "mynode" : step == mismatch ? wrongNode : expectedNode;
                *reply = command + "\r\n";
                if (command == "show ap database-summary")
                    *reply += apSummary;
                if (command == "show ap essid")
                    *reply += step == mismatch ? QString("Num ESSID:0\n") : essids;
                *reply += "(Aruba) [" + node + "] #";
                return true;
            });
            if (mismatch < 0) {
                CHECK(snapshot.complete() && snapshot.wlans == 4 && snapshot.clients == 100);
                CHECK(sent == Statistics::commands(target));
            } else {
                CHECK(!snapshot.complete() && snapshot.wlans == -1 &&
                      snapshot.error.contains(target.nodePath()));
                CHECK(sent.size() == mismatch + 1);
            }
        }
    }
    const QString joins = "Number of APs........ 2\n"
                          "02:00:00:00:00:01 02:00:00:00:00:03 Ballroom 192.0.2.1 Joined\n"
                          "02:00:00:00:00:02 02:00:00:00:00:04 Lobby 192.0.2.2 Not joined\n";
    const QString wlanList = "Number of WLANs..... 3\n"
                             "4   profile a / Team WiFi      Enabled   management   none\n"
                             "5   profile b / Team WiFi      Enabled   management   none\n"
                             "9   staff / Private 2          Disabled  management   none\n";
    const QString ciscoClients =
        "Number of Clients..... 2\nMAC Address AP Name Status WLAN Auth Protocol Port\n"
        "02:11:11:11:11:01 AP one Associated 4 Yes 802.11a 1\n"
        "02:11:11:11:11:02 AP two Associated 5 No 802.11a 1\n";
    const auto statsCisco = Statistics::parse(true, {"", joins, wlanList, ciscoClients});
    CHECK(statsCisco.complete() && statsCisco.online == 1 && statsCisco.offline == 1 &&
          statsCisco.wlans == 3);
    CHECK(statsCisco.networks.size() == 2 && statsCisco.networks.value("Team WiFi").clients == 2);
    CHECK(statsCisco.networks.value("Private 2").clients == 0 && statsCisco.share(2) == 100);
    CHECK(!Statistics::parse(true, {"", joins, wlanList, QString(ciscoClients).replace("4 Yes", "3 Yes")})
               .complete());
    CHECK(
        !Statistics::parse(true, {"", joins, wlanList, QString(ciscoClients).replace("..... 2", "..... 3")})
             .complete());
    CHECK(!Statistics::parse(true, {"", QString(joins).replace(".... 2", ".... 4"), wlanList, ciscoClients})
               .complete());
    for (int i = 0; i < 4; ++i) {
        mode->setCurrentIndex(i == 3 ? 1 : 0);
        if (i != 3)
            tabs->setCurrentIndex(i);
        app.processEvents();
        const int active = tabs->currentIndex();
        bool valid = false;
        QTimer::singleShot(0, &window, [&] {
            auto *panel = window.findChild<QDialog *>("statisticsPanel");
            if (!panel)
                return;
            auto *picker = panel->findChild<QComboBox *>("statisticsController");
            auto *password = panel->findChild<QLineEdit *>("statisticsPassword");
            valid = picker && picker->currentIndex() == i && picker->count() == 4 && password &&
                    password->echoMode() == QLineEdit::Password;
            if (valid) {
                if (!i)
                    panel->grab().save("stats-login.png");
                password->setText("synthetic");
                picker->setCurrentIndex((i + 1) % 4);
                valid = password->text().isEmpty() && tabs->currentIndex() == active;
            }
            panel->reject();
        });
        stats->click();
        CHECK(valid && tabs->currentIndex() == active && mode->currentIndex() == (i == 3 ? 1 : 0));
    }
    mode->setCurrentIndex(0);
    tabs->setCurrentIndex(WynnEncore);
    snap("stats-nav");
    bool filtered = false, checkedCiscoStats = false;
    std::atomic<int> ciscoReads{0}, arubaReads{0};
    int stage = 0, statsTicks = 0;
    QTimer pollStats;
    QObject::connect(&pollStats, &QTimer::timeout, &window, [&] {
        auto *panel = window.findChild<QDialog *>("statisticsPanel");
        if (!panel)
            return;
        auto *table = panel->findChild<QTableWidget *>("statisticsNetworks");
        if (stage == 0) {
            panel->findChild<QLineEdit *>("statisticsUser")->setText("operator");
            panel->findChild<QLineEdit *>("statisticsPassword")->setText("offline");
            ++stage;
            panel->findChild<QPushButton *>("viewStatistics")->click();
        } else if (table->isVisible() && table->rowCount() == 4 && stage == 1) {
            panel->grab().save("stats-result.png");
            auto *query = panel->findChild<QLineEdit *>("statisticsSearch");
            query->setText("room 60");
            const auto labels = panel->findChildren<QLabel *>();
            filtered = table->isRowHidden(0) && !table->isRowHidden(2) &&
                       table->item(2, 3)->text() == "15.0%" &&
                       std::any_of(labels.begin(), labels.end(), [](QLabel *l) {
                           return l->text().contains("/md/WYNN-ENCORE-CONV");
                       });
            ++stage;
            panel->findChild<QPushButton *>("refreshStatistics")->click();
        } else if (stage == 2 && panel->findChild<QPushButton *>("refreshStatistics")->isEnabled()) {
            filtered = filtered && table->isRowHidden(0) && !table->isRowHidden(2);
            const auto labels = panel->findChildren<QLabel *>("statisticsValue");
            filtered = filtered &&
                       std::count_if(labels.begin(), labels.end(),
                                     [](QLabel *l) {
                                         return l->text() == "—";
                                     }) == 3 &&
                       panel->findChild<QLabel *>("statisticsStatus")->text() == "AP totals unavailable." &&
                       table->item(2, 3)->text() == "15.0%";
            panel->grab().save("stats-ssid-only.png");
            panel->findChild<QComboBox *>("statisticsController")->setCurrentIndex(1);
            filtered = filtered && !table->isVisible() && table->rowCount() == 0;
            ++stage;
            panel->findChild<QLineEdit *>("statisticsUser")->setText("second");
            panel->findChild<QLineEdit *>("statisticsPassword")->setText("offline");
            panel->findChild<QPushButton *>("viewStatistics")->click();
        } else if (stage == 3 && table->isVisible() && table->rowCount() == 2) {
            checkedCiscoStats = table->item(0, 0)->text() == "Team WiFi" &&
                                table->item(0, 1)->text() == "4, 5" &&
                                table->item(0, 3)->text() == "100.0%";
            panel->grab().save("stats-cisco.png");
            ++stage;
            panel->findChild<QPushButton *>("refreshStatistics")->click();
        } else if (stage == 4 && panel->findChild<QLineEdit *>("statisticsPassword")->isVisible()) {
            checkedCiscoStats = checkedCiscoStats && !table->isVisible() && !table->rowCount() &&
                                panel->findChild<QLineEdit *>("statisticsPassword")->text().isEmpty() &&
                                panel->findChild<QLabel *>("statisticsStatus")->text() == "No response";
            ++stage;
            panel->reject();
        } else if (++statsTicks > 180)
            panel->reject();
    });
    pollStats.start(25);
    Statistics::show(
        &window, {targets[WynnEncore], targets.last()}, 0,
        [](QWidget *, const Statistics::Target &, const QString &, QString *) {
            return true;
        },
        [&](const Statistics::Target &target, const QString &user, const QString &, Statistics::SignIn) {
            if (!target.cisco)
                return ++arubaReads == 1 ? statsAruba : networksOnly;
            if (user == "second" && ++ciscoReads == 1)
                return statsCisco;
            Statistics::Snapshot failed;
            failed.error = "No response";
            return failed;
        });
    pollStats.stop();
    CHECK(filtered && checkedCiscoStats && stage == 5 && ciscoReads == 2);
    CHECK(targets[Stations].stations && !targets[WynnEncore].stations && !targets[WynnTowers].stations &&
          !targets.last().stations);
    for (bool active : {false, true}) {
        auto list = targets;
        list[Stations].suggestedUser = "operator";
        if (active)
            list[Stations].activeUser = "operator";
        const QString fixture = " 1234567890123!@# ";
        CHECK(fixture.size() == 18);
        int step = 0, ticks = 0, trusts = 0, drops = 0;
        std::atomic<int> reads{0};
        bool correct = true;
        QTimer checkStations;
        QObject::connect(&checkStations, &QTimer::timeout, &window, [&] {
            auto *panel = window.findChild<QDialog *>("statisticsPanel");
            if (!panel)
                return;
            auto *user = panel->findChild<QLineEdit *>("statisticsUser");
            auto *password = panel->findChild<QLineEdit *>("statisticsPassword");
            auto *reuse = panel->findChild<QCheckBox *>("statisticsUseSession");
            auto *view = panel->findChild<QPushButton *>("viewStatistics");
            auto *refresh = panel->findChild<QPushButton *>("refreshStatistics");
            if (!step) {
                correct = user->text() == "operator" && password->text().isEmpty() &&
                          reuse->isVisible() == active && reuse->isChecked() == active &&
                          password->isEnabled() != active;
                if (active) {
                    reuse->click();
                    user->setText("other");
                    password->setText("discard");
                    reuse->click();
                    correct = correct && password->text().isEmpty() && user->text() == "operator";
                    panel->grab().save("stats-stations-session.png");
                } else {
                    password->setText("extra\r\n");
                    view->click();
                    correct = correct && !trusts && view->isEnabled();
                    password->clear();
                    QApplication::clipboard()->setText(fixture);
                    password->paste();
                    QApplication::clipboard()->clear();
                }
                ++step;
                view->click();
            } else if (step == 1 && refresh->isVisible() && refresh->isEnabled()) {
                correct = correct && password->text().isEmpty();
                ++step;
                refresh->click();
            } else if (step == 2 && refresh->isVisible() && refresh->isEnabled()) {
                ++step;
                refresh->click();
            } else if (step == 3 && view->isVisible() && view->isEnabled()) {
                correct = correct && password->isEnabled() && password->text().isEmpty() &&
                          !reuse->isChecked() &&
                          panel->findChild<QLabel *>("statisticsStatus")->text() == "Session expired";
                panel->findChild<QComboBox *>("statisticsController")->setCurrentIndex(WynnEncore);
                correct = correct && !reuse->isVisible() && user->text().isEmpty();
                ++step;
                panel->reject();
            } else if (++ticks > 160)
                panel->reject();
        });
        checkStations.start(20);
        Statistics::show(
            &window, list, Stations,
            [&](QWidget *, const Statistics::Target &, const QString &, QString *) {
                ++trusts;
                return true;
            },
            [&](const Statistics::Target &target, const QString &name, const QString &secret,
                Statistics::SignIn kind) {
                const int attempt = ++reads;
                const auto expected = active         ? Statistics::SignIn::ActiveDeployment
                                      : attempt == 1 ? Statistics::SignIn::Password
                                                     : Statistics::SignIn::Refresh;
                Statistics::Snapshot result;
                result.error = "Unexpected request";
                if (target.ip != targets[Stations].ip || target.cisco || target.nodePath() != "/mm" ||
                    name != "operator" || kind != expected ||
                    secret != (active || attempt > 1 ? QString() : fixture))
                    return result;
                if (attempt < 3)
                    return statsAruba;
                result.error = "Session expired";
                return result;
            },
            [&] {
                ++drops;
            });
        checkStations.stop();
        CHECK(correct && step == 4 && reads == 3 && trusts == (active ? 0 : 1) && drops == 1);
    }
    for (auto size : {QSize(860, 560), QSize(1200, 740)}) {
        window.resize(size);
        for (int i = 0; i < sites.size(); ++i) {
            sites.at(i)->click();
            app.processEvents();
            app.processEvents();
            CHECK(tabs->currentIndex() == i && sites.at(i)->isChecked());
            CHECK(checkWorkspace(window, siteDisplayName(i)));
#ifdef ACS_AIRWAVE
            CHECK(reports->isVisible() && reports->parentWidget() == sites.at(WynnTowers)->parentWidget());
            CHECK(reports->fontMetrics().horizontalAdvance(reports->text()) < reports->width());
            CHECK(stats->geometry().top() > sites.at(WynnTowers)->geometry().bottom());
            CHECK(reports->geometry().top() > stats->geometry().bottom());
#endif
        }
        mode->setCurrentIndex(1);
        app.processEvents();
        app.processEvents();
        CHECK(checkWorkspace(window, "Cisco") && !sites.first()->isVisible());
        CHECK(!reports || !reports->isVisible());
        CHECK(stats->isVisible());
        mode->setCurrentIndex(0);
        sites.first()->click();
    }
    for (auto name : {"controllerTitle", "networkTitle", "label_ssid", "panelTitle", "fieldCaption"}) {
        auto *label = window.findChild<QLabel *>(name);
        CHECK(label && QFontInfo(label->font()).family().startsWith("Montserrat"));
    }
    const auto checkVisibility = [&](QLineEdit *field, bool visible) {
        if (!field)
            return false;
        auto *toggle = field->findChild<QAction *>("togglePasswordVisibility");
        if (!toggle || toggle->icon().pixmap(16, 16).isNull())
            return false;
        field->clear();
        QApplication::clipboard()->setText("ExampleOnly7");
        field->paste();
        if (field->text() != "ExampleOnly7" || (field->displayText() == field->text()) != visible)
            return false;
        toggle->trigger();
        if ((field->displayText() == field->text()) == visible || field->text() != "ExampleOnly7")
            return false;
        if (!visible)
            toggle->trigger();
        else {
            toggle->trigger();
            field->selectAll();
            QApplication::clipboard()->clear();
            field->copy();
            if (QApplication::clipboard()->text() != "ExampleOnly7")
                return false;
        }
        field->clear();
        QApplication::clipboard()->clear();
        return (field->echoMode() == QLineEdit::Normal) == visible;
    };
    CHECK(checkVisibility(psk, true));
    CHECK(checkVisibility(window.findChild<QLineEdit *>("entry_ssh_pass"), false));
    CHECK(!action->isVisible() && !group->isVisible() && imports->isEnabled());
    tabs->setCurrentIndex(WynnTowers);
    snap("towers");
    CHECK(window.findChild<QLineEdit *>("entry_ip")->text() == "172.25.121.132");
    CHECK(node->isReadOnly() && node->text() == "/md/WYNN-ENCORE");
    CHECK(!buyout->isVisible() && imports->isEnabled() && action->isVisible() && group->isVisible());
    CHECK(role->count() == 4 && role->currentText() == "50Mbps-Per-User");
    CHECK(!deploy->isEnabled() && ssid->isVisible() && !existing->isVisible());
    const auto tree = tabs->widget(WynnTowers)->findChild<QTreeWidget *>();
    CHECK(tree && tree->topLevelItemCount() == 3);
    auto *acs = tree->topLevelItem(0);
    auto *fair = tree->topLevelItem(1);
    auto *digi = tree->topLevelItem(2);
    CHECK(acs->childCount() == 1 && acs->child(0)->data(0, Qt::UserRole) == "ACS_Office");
    auto *office = acs->child(0);
    CHECK(office->text(0) == "ACS_Office" && office->checkState(0) == Qt::Unchecked);
    CHECK(fair->childCount() == 1 && fair->child(0)->data(0, Qt::UserRole) == "Fairway-Villa-Wireless");
    CHECK(digi->childCount() == 72);
    auto generate = [&] {
        create->click();
        return out->toPlainText();
    };
    CHECK(generate().startsWith("! ERROR:"));
    ssid->setText("Example Guest");
    psk->setText("test-key-only");
    CHECK(psk->displayText() == "test-key-only");
    CHECK(!out->toPlainText().contains(psk->text()));
    ssid->setText("Example1 ");
    const auto trimmedTest = generate();
    CHECK(trimmedTest.contains("\naaa authentication dot1x \"Example1\"\n"));
    CHECK(!trimmedTest.contains("Example1 \""));
    ssid->setText("Example Guest");
    auto plain = generate();
    CHECK(plain.contains("Unassigned WLAN") && !plain.contains("ap-group \"") &&
          plain.contains("forward-mode tunnel"));
    group->setText("CustomerExample");
    vlan->setText("205");
    CHECK(out->toPlainText().contains("ACS_CustomerExample") &&
          !out->toPlainText().contains("ACS_Example"));
    snap("custom");
    for (int i = 0; i < 4; ++i) {
        role->setCurrentIndex(i);
        auto script = generate();
        CHECK(script.contains("initial-role \"" + role->currentText() + "\""));
        CHECK(script.contains("ap-group \"ACS_CustomerExample\"") && script.contains("vlan 205"));
        CHECK(script.contains("essid \"Example Guest\"") &&
              script.contains("virtual-ap \"Example Guest\""));
        CHECK(!script.contains("ap-regroup") && !script.contains("Catwalk"));
#ifdef ACS_QA_BUILD
        CHECK(!deploy->isEnabled());
#else
        CHECK(deploy->isEnabled());
#endif
    }
    const auto newScript = out->toPlainText();
    CHECK(!newScript.contains("ACS_Example Guest"));
    const QStringList profileTypes{"wlan virtual-ap", "wlan ssid-profile", "wlan ht-ssid-profile",
                                   "aaa profile", "aaa authentication dot1x"};
    for (const auto &type : profileTypes)
        CHECK(newScript.contains("\n" + type + " \"Example Guest\"\n"));
    auto definitionsFor = [&](const QString &name) {
        QString definitions;
        for (const auto &type : profileTypes)
            definitions += type + " \"" + name + "\"\n";
        return definitions;
    };
    const QString baseline =
        "ap-group \"Fairway-Villa-Wireless\"\n"
        "wlan virtual-ap \"Existing\"\nwlan ssid-profile \"Existing\"\nwlan ht-ssid-profile \"Existing\"\n"
        "aaa profile \"Existing\"\naaa authentication dot1x \"Existing\"\n";
    CHECK(checkTowersDefinitions(newScript, baseline).isEmpty());
    CHECK(!checkTowersDefinitions(newScript, QString()).isEmpty());
    CHECK(!checkTowersDefinitions(newScript, baseline + "--More--").isEmpty());
    for (const auto &type : profileTypes) {
        CHECK(!checkTowersDefinitions(newScript, baseline + type + " \"Example Guest\"\n").isEmpty());
        CHECK(!checkTowersDefinitions(newScript, baseline + type + " \"example guest\"\n").isEmpty());
    }
    const auto readTest = [&](const QString &fault = QString()) {
        QStringList steps;
        const auto result =
            verifyTowersBeforeConfig(newScript, towersConfigNode, [&](QString cmd, QString &reply) {
                steps << cmd;
                const auto filter = cmd.section(" | include ", -1);
                reply = cmd + "\r\n";
                if (filter == "ap-group")
                    reply += "ap-group \"Fairway-Villa-Wireless\"\r\n";
                if (filter == "virtual-ap") {
                    reply += "   virtual-ap \"Example Guest\"\r\nwlan virtual-ap \"Other\"\r\n";
                    if (fault == "collision")
                        reply += "wlan virtual-ap \"example guest\"\r\n";
                    if (fault == "malformed")
                        reply += "wlan virtual-ap \"unfinished\r\n";
                    if (fault == "pager")
                        reply += "--More--";
                    if (fault == "timeout")
                        return false;
                    if (fault == "reject")
                        reply += "% Invalid input detected at '^' marker. private-detail\r\n";
                }
                if (filter == "ssid-profile") {
                    reply += "  ssid-profile \"Example Guest\"\r\nwlan ssid-profile \"Other\"\r\n";
                    if (fault != "missing")
                        reply += "wlan ht-ssid-profile \"Other\"\r\n";
                }
                if (filter == "aaa")
                    reply += "aaa authentication-server internal\r\n  aaa-profile \"Other\"\r\n"
                             "aaa profile \"Other\"\r\naaa authentication dot1x \"Other\"\r\n";
                if (cmd == "show configuration unsaved-nodes") {
                    if (fault == "pending-here")
                        reply += "Nodename\r\n/md/WYNN-ENCORE/\r\n";
                    if (fault == "pending-away")
                        reply += "Nodename\r\n/md/WYNN-ENCORE-CONV/\r\n";
                    if (fault == "pending-failed")
                        return false;
                }
                reply += fault.startsWith("pending-") ? "(TEST) ^[WYNN-ENCORE] #"
                         : fault == "node"            ? "(TEST) [mm] #"
                                                      : "(TEST) [WYNN-ENCORE] #";
                return true;
            });
        if (fault.isEmpty() &&
            (steps != QStringList{"no paging", "show configuration effective | include ap-group",
                                  "show configuration effective | include virtual-ap",
                                  "show configuration effective | include ssid-profile",
                                  "show configuration effective | include aaa"}))
            return QString("Unexpected preflight reads");
        return result;
    };
    CHECK(readTest().isEmpty());
    CHECK(readTest("pending-here").contains("Wynn Towers has pending changes"));
    CHECK(readTest("pending-away").isEmpty());
    CHECK(readTest("pending-failed").contains("Cannot verify pending changes"));
    CHECK(readTest("pending-empty").contains("Cannot verify pending changes"));
    for (const auto &fault : {"node", "collision", "malformed", "pager", "timeout", "reject", "missing"}) {
        const auto error = readTest(fault);
        CHECK(!error.isEmpty() && !error.contains("private-detail"));
    }
    CHECK(readTest("reject").contains("virtual-ap") && readTest("missing").contains("ht-ssid-profile"));
    CHECK(checkTowersDefinitions(newScript, baseline + "aaa profile \x1b[30m\"ExAmple Guest\"\x1b[0m\n")
              .contains("existing"));
    CHECK(checkTowersDefinitions(newScript, baseline + "aaa profile default\n").isEmpty());
    ApGroupData checked;
    loadWynnTowers(bundledTowersConfig(), checked);
    auto bad = bundledTowersConfig();
    bad["config_path"] = "/md/WRONG";
    ApGroupData invalid;
    loadWynnTowers(bad, invalid);
    CHECK(invalid.towers.ip.isEmpty());
    CHECK(newScript.contains("\ncd /md/WYNN-ENCORE\nconfigure terminal\n"));
    CHECK(matchesArubaTarget(newScript, WynnTowers, checked));
    for (const QString &name : QStringList{"Demo1", "ACS_Manual", QString(32, 'x')}) {
        const auto sample =
            buildArubaConfig(name, "", "Open", "", "", false, false, WynnTowers, {}, checked, name);
        CHECK(sample.contains("essid \"" + name + "\"") && !sample.contains("ACS_WLAN_"));
        for (const auto &type : profileTypes)
            CHECK(sample.contains("\n" + type + " \"" + name + "\"\n"));
    }
    CHECK(buildArubaConfig("Demo", "", "Open", "", "", false, false, WynnTowers, {}, checked, "ACS_Demo")
              .startsWith("! ERROR:"));
    CHECK(buildArubaConfig(QString(33, 'x'), "", "Open", "", "", false, false, WynnTowers, {}, checked,
                           QString(33, 'x'))
              .startsWith("! ERROR:"));
    CHECK(!matchesArubaTarget(newScript, WynnEncore, checked));
    CHECK(!matchesArubaTarget(newScript + "\ncd /mm", WynnTowers, checked));
    CHECK(!matchesArubaTarget(QString(newScript).replace("cd /md/", "change-config-node /md/"), WynnTowers,
                              checked));
    CHECK(!matchesArubaTarget(QString(newScript).replace("cd /md/", "cd /mm/"), WynnTowers, checked));
    CHECK(sessionMatchesScript(newScript, checked.towers.ip, false));
    CHECK(!sessionMatchesScript(newScript, checked.wynn.ip, false));
    CHECK(!sessionMatchesScript(newScript, checked.towers.ip, true));
    CHECK(towersPromptMatches("cd /md/WYNN-ENCORE\r\n(TEST) [WYNN-ENCORE] #", towersConfigNode));
    CHECK(towersPromptMatches("configure terminal\r\n(TEST) *[WYNN-ENCORE] (config) #", towersConfigNode));
    CHECK(!towersPromptMatches("cd /md/WYNN-ENCORE\r\n(TEST) [WYNN-ENCORE-CONV] #", towersConfigNode));
    CHECK(!towersPromptMatches("(TEST) [WYNN-ENCORE] #", towersConfigNode));
    CHECK(!towersPromptMatches("", towersConfigNode));
    // Both forms issue the same configuration commands after selecting the node.
    const auto convention =
        buildArubaConfig("Example1", "350", "Open", "", "", false, false, WynnEncore, {}, checked);
    const auto towers = buildArubaConfig("Example1", "350", "Open", "", "", false, false, WynnTowers, {},
                                         checked, "Example1");
    CHECK(towers.contains("\nconfigure terminal\n") &&
          towers.section("\nconfigure terminal\n", 1) == convention.section("\nconfigure terminal\n", 1));
    const auto required = CommandCompletionSignal::RequiredPrompt;
    const QString echo = "aaa authentication dot1x \"Example1 \"\r\n\r\n";
    const QString authPrompt =
        "(TEST-CONTROLLER-001) ^[WYNN-ENCORE] (802.1X Authentication Profile \"Example1\") # #";
    CHECK(!tailLooksLikeControllerPrompt(echo + authPrompt));
    CHECK(commandCanFinishAfterQuiet(required, echo + authPrompt));
    CHECK(towersPromptMatches(echo + authPrompt, towersConfigNode));
    CHECK(parseTowersPrompt(echo + authPrompt).pending);
    CHECK(!commandCanFinishAfterQuiet(required, authPrompt));
    CHECK(!commandCanFinishAfterQuiet(required, echo));
    CHECK(!commandCanFinishAfterQuiet(required, echo + authPrompt.chopped(4)));
    CHECK(commandCanFinishAfterQuiet(CommandCompletionSignal::Prompt, echo));
    CHECK(!towersPromptMatches(echo + authPrompt + " ignored", towersConfigNode));
    CHECK(!towersPromptMatches(echo + "(TEST) [other] (profile \"[WYNN-ENCORE]\") # #", towersConfigNode));
    CHECK(!towersPromptMatches(echo + "(TEST) [WYNN-ENCORE] (config) >", towersConfigNode));
    CHECK(!towersPromptMatches(echo + "# #", towersConfigNode));
    for (const auto &suffix : QStringList{"#", "##", "# #", "# \b#", "\x1b[0m# # "}) {
        for (const auto &mode : QStringList{
                 "config", "AAA Profile \"Example1\"", "Virtual AP profile \"Example (A)\"",
                 "802.1X Authentication Profile \"" + QString(32, 'x') + "\"", "AP group \"ACS_Office\""}) {
            CHECK(towersPromptMatches(echo + "(TEST) ^[WYNN-ENCORE] (" + mode + ") " + suffix,
                                      towersConfigNode));
        }
    }
    CHECK(towersPromptMatches("!\r\n(TEST) ^[WYNN-ENCORE] (config) #", towersConfigNode));
    CHECK(towersPromptMatches("write memory\r\nDone\r\n(TEST) [WYNN-ENCORE] #", towersConfigNode));
    CHECK(!findCommandErrorLine("cd /md/WYNN-ENCORE", "% Invalid input detected", false).isEmpty());
#ifndef ACS_QA_BUILD
    auto review = [&](QString target) {
        bool ok = false;
        QTimer::singleShot(0, &window, [&] {
            auto *box = qobject_cast<QMessageBox *>(app.activeModalWidget());
            if (!box)
                return;
            ok = box->windowTitle() == "Review Wynn Towers" && box->text().contains(target) &&
                 box->text().contains("/md/WYNN-ENCORE") && box->text().contains(checked.towers.ip) &&
                 box->defaultButton() == box->button(QMessageBox::Cancel) &&
                 !box->text().contains("test-key-only");
            if (target.startsWith("Detach ")) {
                auto *confirm = box->checkBox();
                QPushButton *apply = nullptr;
                for (auto *b : box->buttons())
                    if (box->buttonRole(b) == QMessageBox::AcceptRole)
                        apply = qobject_cast<QPushButton *>(b);
                ok = ok && confirm && !confirm->isChecked() && apply && !apply->isEnabled();
                if (ok) {
                    box->grab().save("detach-review.png");
                    confirm->click();
                    ok = apply->isEnabled();
                    confirm->click();
                    ok = ok && !apply->isEnabled();
                }
            } else
                ok = ok && !box->checkBox();
            box->reject();
        });
        deploy->click();
        app.processEvents();
        return ok;
    };
    CHECK(review("ACS_CustomerExample") && out->toPlainText() == newScript);
    out->appendPlainText("extra text");
    CHECK(!deploy->isEnabled());
    CHECK(generate() == newScript && deploy->isEnabled());
#endif
    group->setText("ACS_CustomerExample");
    CHECK(!generate().contains("ACS_ACS_"));
    remove->click();
    const auto removal = out->toPlainText();
#ifndef ACS_QA_BUILD
    CHECK(review("Detach Example Guest"));
#endif
    CHECK(removal.contains("no virtual-ap \"Example Guest\"") && !removal.contains("no wlan") &&
          !removal.contains("no ap-group"));
    const auto customDefs = baseline + "ap-group \"ACS_CustomerExample\"\n";
    const auto allFive = definitionsFor("Example Guest");
    CHECK(checkTowersDefinitions(removal, customDefs + allFive).isEmpty());
    for (const auto &type : profileTypes) {
        auto partial = allFive;
        partial.replace(type + " \"Example Guest\"", type + " \"example guest\"");
        CHECK(!checkTowersDefinitions(removal, customDefs + partial).isEmpty());
    }
    CHECK(!checkTowersDefinitions(removal, baseline + allFive).isEmpty());
    for (auto invalid : {"ACS_", "unwanted\"", "Name;end", "test name", "DigiValet-Sample",
                         "too-long-for-an-acs-group-name-example"}) {
        group->setText(invalid);
        CHECK(generate().startsWith("! ERROR:"));
    }
    action->setCurrentIndex(GroupOnly);
    CHECK(!ssid->isVisible() && !psk->isVisible() && !remove->isVisible());
    for (auto reserved : {"Office", "ACS_Office", "acs_office"}) {
        group->setText(reserved);
        CHECK(generate().startsWith("! ERROR: ACS_Office is reserved"));
    }
    group->setText("Summit");
    auto emptyGroup = generate();
#ifndef ACS_QA_BUILD
    CHECK(review("ACS_Summit"));
#endif
    CHECK(emptyGroup.contains("ap-group \"ACS_Summit\"") && !emptyGroup.contains("virtual-ap") &&
          !emptyGroup.contains("aaa ") && !emptyGroup.contains("wlan ssid") &&
          !emptyGroup.contains("test-key-only"));
    snap("group-only");
    action->setCurrentIndex(LinkWlan);
    group->setText("CustomerExample");
    existing->setText("Hotel-Services");
    CHECK(existing->isVisible() && !ssid->isVisible() && !imports->isEnabled());
    auto link = generate();
    CHECK(link.contains("virtual-ap \"Hotel-Services\"") && !link.contains("wlan virtual-ap") &&
          !link.contains("aaa profile"));
    remove->click();
    CHECK(checkTowersDefinitions(out->toPlainText(), customDefs + "wlan virtual-ap \"Hotel-Services\"\n")
              .contains("No exact"));
    existing->setText("default");
    remove->click();
    CHECK(out->toPlainText().startsWith("! ERROR:"));
    existing->setText("ACS_Legacy");
    remove->click();
    CHECK(out->toPlainText().contains("no virtual-ap \"ACS_Legacy\""));
    CHECK(checkTowersDefinitions(out->toPlainText(), customDefs + definitionsFor("ACS_Legacy")).isEmpty());
    group->clear();
    CHECK(generate().startsWith("! ERROR:"));
    bool pickerWorked = false;
    QTimer::singleShot(0, &window, [&] {
        auto *dialog = qobject_cast<QDialog *>(app.activeModalWidget());
        if (!dialog)
            return;
        auto *list = dialog->findChild<QTreeWidget *>();
        auto *search = dialog->findChild<QLineEdit *>();
        if (!list || !search) {
            dialog->reject();
            return;
        }
        dialog->grab().save("picker.png");
        search->setText("acs_office");
        auto *entry = list->topLevelItem(0)->child(0);
        if (entry->isHidden() || entry->text(0) != "ACS_Office") {
            dialog->reject();
            return;
        }
        // Use the visible picker, including Qt's actual indicator hit box.
        const auto clickGroup = [&](QTreeWidgetItem *item, int offset) {
            list->scrollToItem(item);
            app.processEvents();
            const QRect row = list->visualItemRect(item);
            const QPoint pt(row.left() + offset, row.center().y());
            for (auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
                QMouseEvent ev(type, pt, list->viewport()->mapToGlobal(pt), Qt::LeftButton,
                               type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton,
                               Qt::NoModifier);
                QApplication::sendEvent(list->viewport(), &ev);
            }
            return item->checkState(0);
        };
        if (clickGroup(entry->parent(), 30) != Qt::Unchecked || clickGroup(entry, 40) != Qt::Checked ||
            clickGroup(entry, 40) != Qt::Unchecked || clickGroup(entry, 10) != Qt::Checked ||
            clickGroup(entry, 250) != Qt::Checked) {
            dialog->reject();
            return;
        }
        list->setCurrentItem(entry);
        QKeyEvent space(QEvent::KeyPress, Qt::Key_Space, Qt::NoModifier);
        QApplication::sendEvent(list, &space);
        if (entry->checkState(0) != Qt::Unchecked || clickGroup(entry, 40) != Qt::Checked) {
            dialog->reject();
            return;
        }
        search->setText("60601");
        auto *rooms = list->topLevelItem(2);
        for (int i = 0; i < rooms->childCount(); ++i) {
            auto *child = rooms->child(i);
            if (child->text(0).endsWith("60601") && !child->isHidden()) {
                pickerWorked = clickGroup(child, 40) == Qt::Checked;
            }
        }
        dialog->accept();
    });
    CHECK(QMetaObject::invokeMethod(&window, "selectApGroups") && pickerWorked);
    CHECK(!group->isEnabled());
    existing->setText("ACS_Sample");
    const auto mixed = generate();
    CHECK(mixed.contains("ap-group \"DigiValet-Villa-RM-60601\""));
    CHECK(mixed.contains("ap-group \"ACS_Office\"") && mixed.count("\nap-group ") == 2);
    CHECK(!mixed.contains("Fairway-Villa-Wireless") && !mixed.contains("ap-regroup"));
    const auto missingOffice =
        baseline + "ap-group \"DigiValet-Villa-RM-60601\"\nwlan virtual-ap \"ACS_Sample\"\n";
    CHECK(checkTowersDefinitions(mixed, missingOffice).contains("Selected group is missing"));
    CHECK(checkTowersDefinitions(mixed, missingOffice + "ap-group \"ACS_Office\"\n").isEmpty());
#ifndef ACS_QA_BUILD
    CHECK(review("every AP in ACS_Office"));
#endif
    office->setCheckState(0, Qt::Unchecked);
    fair->child(0)->setCheckState(0, Qt::Checked);
    snap("villas", 860, 560);
    link = generate();
    CHECK(link.contains("ap-group \"Fairway-Villa-Wireless\"") &&
          link.count("  virtual-ap \"ACS_Sample\"") == 2);
    CHECK(!link.contains("wlan virtual-ap") && !link.contains("ap-regroup"));
#ifndef ACS_QA_BUILD
    CHECK(review("every AP in Fairway Villa"));
#endif
    remove->click();
    CHECK(out->toPlainText().count("no virtual-ap") == 2 && !out->toPlainText().contains("no wlan"));
    action->setCurrentIndex(NewWlan);
    security->setCurrentText("Open");
    vlan->clear();
    group->clear();
    auto villa = generate();
    CHECK(villa.contains("opmode opensystem") && !villa.contains("  vlan ") &&
          !villa.contains("wpa-passphrase"));
    CHECK(villa.contains("Fairway-Villa-Wireless") && !villa.contains("Spa-Villa"));
    CHECK(villa.count("\nap-group ") == 2 && villa.contains("DigiValet-Villa-RM-60601"));
    fair->child(0)->setCheckState(0, Qt::Unchecked);
    for (int n = 0; n < digi->childCount(); ++n)
        digi->child(n)->setCheckState(0, Qt::Unchecked);
    CHECK(generate().contains("Unassigned WLAN"));
    QList<QTreeWidgetItem *> sharedGroups{office};
    for (int n = 0; n < digi->childCount(); ++n)
        sharedGroups.append(digi->child(n));
    for (auto *item : sharedGroups) {
        item->setCheckState(0, Qt::Checked);
        CHECK(!group->isEnabled());
        if (item == office)
            CHECK(out->toPlainText().contains("every AP in ACS_Office"));
        auto result = generate();
        CHECK(matchesArubaTarget(result, WynnTowers, checked));
        const QString name = item->data(0, Qt::UserRole).toString();
        const QString membership =
            "ap-group \"" + name + "\"\n  virtual-ap \"Example Guest\"\n!\nend\nwrite memory";
        CHECK(result.count("\nap-group ") == 1 && result.endsWith(membership));
        CHECK(!result.contains("\n  no virtual-ap ") && !result.contains("\nno ap-group "));
        const QString defs = baseline + "ap-group \"" + name + "\"\n";
        CHECK(!checkTowersDefinitions(result, baseline).isEmpty());
        CHECK(checkTowersDefinitions(result, defs).isEmpty());
        remove->click();
        const auto detach = out->toPlainText();
        CHECK(detach.endsWith("\nconfigure terminal\n" +
                              QString(membership).replace("  virtual-ap ", "  no virtual-ap ")));
        CHECK(!checkTowersDefinitions(detach, defs).isEmpty());
        CHECK(!checkTowersDefinitions(detach, defs + "wlan virtual-ap \"Example Guest\"\n").isEmpty());
        CHECK(checkTowersDefinitions(detach, defs + allFive).isEmpty());
        action->setCurrentIndex(LinkWlan);
        existing->setText("Existing");
        const auto attach = generate();
        CHECK(attach.endsWith("\nconfigure terminal\n" +
                              QString(membership).replace("Example Guest", "Existing")));
        CHECK(!checkTowersDefinitions(attach, baseline).isEmpty());
        CHECK(checkTowersDefinitions(attach, defs).isEmpty());
        action->setCurrentIndex(NewWlan);
        CHECK(result.contains("ap-group \"" + item->data(0, Qt::UserRole).toString() + "\"") &&
              !result.contains("ap-regroup"));
        item->setCheckState(0, Qt::Unchecked);
    }
    group->setText("Summit");
    snap("compact", 860, 560);
    group->clear();
    CHECK(!deploy->isEnabled());
    reset->click();
    CHECK(ssid->text().isEmpty() && group->text().isEmpty() && existing->text().isEmpty());
    CHECK(role->currentText() == "50Mbps-Per-User" && action->currentIndex() == NewWlan);
    tabs->setCurrentIndex(Stations);
    snap("stations");
    auto *ciscoConnect = window.findChild<QPushButton *>("btn_test_ssh");
    CHECK(!window.findChild<QComboBox *>("stationsSshMethod"));
    CHECK(ActionButtons::intent(remove) == ActionButtons::Negative);
    CHECK(ActionButtons::intent(create) == ActionButtons::Positive);
    CHECK(ActionButtons::intent(deploy) == ActionButtons::Deploy);
    CHECK(ActionButtons::intent(reset) == ActionButtons::Negative);
    CHECK(ActionButtons::intent(sites.at(1)) == ActionButtons::Navigation);
    {
        QDialogButtonBox box(QDialogButtonBox::Cancel | QDialogButtonBox::Apply | QDialogButtonBox::Save);
        CHECK(ActionButtons::intent(box.button(QDialogButtonBox::Cancel)) == ActionButtons::Negative);
        CHECK(ActionButtons::intent(box.button(QDialogButtonBox::Apply)) == ActionButtons::Positive);
        CHECK(ActionButtons::intent(box.button(QDialogButtonBox::Save)) == ActionButtons::Positive);
        auto *erase = box.addButton("Delete", QDialogButtonBox::DestructiveRole);
        CHECK(ActionButtons::intent(erase) == ActionButtons::Negative);
        auto *cleanup = box.addButton("Confirm cleanup", QDialogButtonBox::AcceptRole);
        cleanup->setProperty("destructive", true);
        CHECK(ActionButtons::intent(cleanup) == ActionButtons::Negative);
        QMessageBox confirm(QMessageBox::Question, "Review", "Apply?", QMessageBox::Yes | QMessageBox::No);
        CHECK(ActionButtons::intent(qobject_cast<QPushButton *>(confirm.button(QMessageBox::Yes))) ==
              ActionButtons::Positive);
        CHECK(ActionButtons::intent(qobject_cast<QPushButton *>(confirm.button(QMessageBox::No))) ==
              ActionButtons::Negative);
    }
    CHECK(!DeploymentOptions{}.keyboardInteractive);
    CHECK(deploy->width() == deploy->height() && deploy->accessibleName() == "Deploy");
    CHECK(remove->isVisible() && create->isVisible() && remove->height() == create->height());
    CHECK(ssid->palette().color(QPalette::Base) == QColor("#ffffff"));
    CHECK(!window.findChild<QPushButton *>("stationsConnect"));
    CHECK(ciscoConnect && !ciscoConnect->isVisible());
    auto *sshPassword = window.findChild<QLineEdit *>("entry_ssh_pass");
    const auto stationsIp = window.findChild<QLineEdit *>("entry_ip")->text();
    {
        ControllerSessionManager manager;
        QString refusal;
        QObject::connect(&manager, &ControllerSessionManager::connectFinished,
                         [&](bool ok, const QString &why) {
                             if (!ok)
                                 refusal = why;
                         });
        CHECK(QMetaObject::invokeMethod(&manager, "connectPersistent", Qt::DirectConnection,
                                        Q_ARG(QString, QString()), Q_ARG(QString, QString(" ")),
                                        Q_ARG(QString, QString("fake")), Q_ARG(bool, false),
                                        Q_ARG(bool, false)));
        CHECK(refusal.contains("username"));
        auto options = ssh_new();
        CHECK(options);
        const QString login = "Example\\Case.User";
        applySshOptions(options, "fixture.invalid", login, false, 4);
        CHECK(controllerLoginMismatch(options, "fixture.invalid", login).isEmpty());
        CHECK(controllerLoginMismatch(options, "other.invalid", login).contains("controller"));
        CHECK(controllerLoginMismatch(options, "fixture.invalid", login.toLower()).contains("username"));
        const int alternatePort = 2222;
        CHECK(ssh_options_set(options, SSH_OPTIONS_PORT, &alternatePort) == SSH_OK);
        CHECK(controllerLoginMismatch(options, "fixture.invalid", login).contains("port 22"));
        ssh_free(options);
        static int attempts, rounds, answers, response, prompts;
        static QByteArray received, question;
        static char echo;
        SshAuthApi fake;
        fake.methods = [](ssh_session, const char *) -> int {
            return SSH_AUTH_METHOD_PASSWORD | SSH_AUTH_METHOD_PUBLICKEY;
        };
        fake.password = [](ssh_session, const char *, const char *bytes) {
            ++attempts;
            received = bytes;
            return response;
        };
        fake.interactive = [](ssh_session, const char *, const char *) -> int {
            return ++rounds == 1 ? SSH_AUTH_INFO : response;
        };
        fake.count = [](ssh_session) {
            return prompts;
        };
        fake.prompt = [](ssh_session, unsigned, char *visible) {
            *visible = echo;
            return question.constData();
        };
        fake.answer = [](ssh_session, unsigned, const char *bytes) {
            ++answers;
            received = bytes;
            return 0;
        };
        question = "Password: ";
        prompts = 1;
        for (int length : {13, 18, 32}) {
            const auto value = QString(" %1!@#$ ").arg(QString(length - 6, 'x'));
            CHECK(value.size() == length);
            sshPassword->clear();
            QApplication::clipboard()->setText(value);
            sshPassword->paste();
            QApplication::clipboard()->clear();
            CHECK(sshPassword->text() == value);
            attempts = rounds = answers = 0;
            response = SSH_AUTH_DENIED;
            const auto error = authenticateController(nullptr, sshPassword->text(), false, fake);
            CHECK(error.contains("rejected") && !error.contains(value) && received == value.toUtf8());
            CHECK(attempts == 1 && !rounds && !answers);
            response = SSH_AUTH_SUCCESS;
            received.clear();
            CHECK(authenticateController(nullptr, sshPassword->text(), true, fake).isEmpty());
            CHECK(attempts == 1 && rounds == 2 && answers == 1 && received == value.toUtf8());
        }
        sshPassword->clear();
        response = SSH_AUTH_DENIED;
        rounds = answers = attempts = 0;
        const auto late = authenticateController(nullptr, "fixture-secret", true, fake);
        CHECK(late.contains("after the app answered") && !late.contains("fixture-secret"));
        CHECK(late.contains("password, public key") && late.contains("UTC"));
        CHECK(rounds == 2 && answers == 1 && !attempts);
        const auto normalInteractive = fake.interactive;
        fake.interactive = [](ssh_session, const char *, const char *) -> int {
            ++rounds;
            return SSH_AUTH_DENIED;
        };
        rounds = answers = attempts = 0;
        const auto early = authenticateController(nullptr, "fixture-secret", true, fake);
        CHECK(early.contains("No password was sent") && !early.contains("fixture-secret"));
        CHECK(rounds == 1 && !answers && !attempts);
        fake.interactive = normalInteractive;
        prompts = rounds = 0;
        CHECK(
            authenticateController(nullptr, "fixture-secret", true, fake).contains("No password was sent"));
        CHECK(rounds == 2 && !answers && !attempts);
        CHECK(!sshDenial(false, false, -1).contains("Server listed"));
        for (const auto &scenario : {"otp", "change", "echo", "multiple", "repeat", "empty"}) {
            const QString kind(scenario);
            question = kind == "otp" ? "OTP:" : kind == "change" ? "New password:" : "Password:";
            prompts = kind == "multiple" ? 2 : kind == "empty" ? 0 : 1;
            echo = kind == "echo";
            rounds = attempts = answers = 0;
            response = SSH_AUTH_INFO;
            CHECK(!authenticateController(nullptr, "example", true, fake).isEmpty());
            CHECK(!attempts && answers == (kind == "repeat" ? 1 : 0) && rounds <= 5);
        }
        response = SSH_AUTH_PARTIAL;
        CHECK(authenticateController(nullptr, "example", false, fake).contains("additional verification"));
    }
    CHECK(!group->isVisible() && imports->isEnabled() && buyout->isVisible());
    CHECK(checkVisibility(psk, true));
    auto *stationRole = window.findChild<QComboBox *>("stationsRole");
    auto *wynnRole = window.findChild<QLineEdit *>("entry_role");
    CHECK(stationRole && stationRole->isVisible() && !stationRole->isEditable());
    CHECK(!wynnRole->isVisible() && !role->isVisible());
    CHECK(stationRole->count() == 2 && stationRole->currentText() == "50Mbps-Per-User");
    CHECK(stationRole->itemText(1) == "10mbps-Per-User");
    ssid->setText("Guest");
    security->setCurrentText("Open");
    CHECK(out->toPlainText().contains("50Mbps-Per-User"));
    CHECK(generate().contains("forward-mode decrypt-tunnel"));
    CHECK(out->toPlainText().contains("initial-role \"50Mbps-Per-User\""));
    {
        const auto reviewed = out->toPlainText();
        auto *manager = window.controllerSessionManager();
        CHECK(manager);
        manager->connectionStateChanged(true, false, stationsIp, "fixture");
        app.processEvents();
        CHECK(!ciscoConnect->isVisible());
        CHECK(window.hasActiveControllerSession(false, stationsIp, "fixture"));
        CHECK(!window.hasActiveControllerSession(false, stationsIp, "someone-else"));
        manager->connectionStateChanged(false, false, {}, {});
        app.processEvents();
        CHECK(!ciscoConnect->isVisible() && !window.hasActiveControllerSession(false, stationsIp));
        CHECK(out->toPlainText() == reviewed);
    }
    stationRole->setCurrentIndex(1);
    CHECK(out->toPlainText().contains("10mbps-Per-User") &&
          !out->toPlainText().contains("50Mbps-Per-User"));
    CHECK(generate().contains("initial-role \"10mbps-Per-User\""));
    CHECK(out->toPlainText().contains("change-config-node /mm"));
    CHECK(buildArubaConfig("Sample", "", "Open", "", "10Mbps-Per-User", false, false, Stations, {}, checked)
              .startsWith("! ERROR:"));
    CHECK(buildArubaConfig("Sample", "", "Open", "", "", false, false, Stations, {}, checked)
              .contains("initial-role \"50Mbps-Per-User\""));
    tabs->setCurrentIndex(WynnTowers);
    CHECK(!stationRole->isVisible() && role->isVisible() && role->currentText() == "50Mbps-Per-User");
    tabs->setCurrentIndex(Stations);
    CHECK(stationRole->currentText() == "10mbps-Per-User");
    reset->click();
    CHECK(stationRole->currentText() == "50Mbps-Per-User");
    ssid->setText("Guest");
    security->setCurrentText("Open");
    tabs->setCurrentIndex(WynnEncore);
    snap("wynn");
    CHECK(!ciscoConnect->isVisible());
    CHECK(!stationRole->isVisible() && wynnRole->isVisible() && !wynnRole->isReadOnly());
    CHECK(generate().contains("forward-mode tunnel") && !out->toPlainText().contains("ACS_Example"));
    tabs->setCurrentIndex(WynnTowers);
    action->setCurrentIndex(GroupOnly);
    mode->setCurrentIndex(1);
    snap("cisco", 860, 560);
    CHECK(ciscoConnect->isVisible() && ciscoConnect->text() == "Connect" && ciscoConnect->isEnabled());
    CHECK(ActionButtons::intent(ciscoConnect) == ActionButtons::Positive);
    CHECK(!action->isVisible() && !group->isVisible() && !deploy->isEnabled() && imports->isEnabled());
    auto *ciscoKey = window.findChild<QLineEdit *>("ciscoPassword");
    CHECK(checkVisibility(ciscoKey, true));
    mode->setCurrentIndex(0);
    CHECK(action->isVisible() && !remove->isVisible());
    tabs->setCurrentIndex(WynnEncore);
    CHECK(ssid->isVisible() && remove->isVisible());
    ApGroupData data;
    loadWynnTowers(bundledTowersConfig(), data);
    for (auto name : {"Wynn-Catwalk-Wireless", "Encore-Catwalk-Wireless", "Wynn-Roof-Wireless-30Up",
                      "Encore-Roof-Wireless-30Up", "DigiValet-Villa-RM-99999", "Spa-Villa-Wireless",
                      "default", "ACS_DigiValet"}) {
        CHECK(!allowedTowersGroup(name, data));
        CHECK(buildArubaConfig("Example", "", "Open", "", "", false, false, WynnTowers, {name}, data,
                               "Example")
                  .startsWith("! ERROR:"));
    }
    const QString example =
        "Install Info #100001\nSample Events - Wynn Convention and Meeting Space + Expansion: Staff Wi-Fi\n"
        "Onsite Contact: Example Person\n12/16/26 12:00 AM - 01/03/27 11:00 PM : (30) Wireless Devices (25-49)\n"
        "Notes\nSSID: Sample Staff Password: ExampleOnly7\nEngineering Data\n";
    const auto draft = OrderImport::parse(example);
    CHECK(draft.ssid == "Sample Staff" && draft.password == "ExampleOnly7");
    CHECK(draft.number == "100001" && draft.company == "Sample Events");
    CHECK(draft.removal == "01/03/2027" && draft.devices == "30");
    CHECK(OrderImport::parse("SSID Guest\nPSK: anotherkey").password == "anotherkey");
    CHECK(!OrderImport::parse("No network details").error.isEmpty());
    CHECK(!OrderImport::parse("SSID: Alpha\nSSID: Beta").error.isEmpty());
    CHECK(!OrderImport::parse("SSID: Alpha Password: one Password: two").error.isEmpty());
    CHECK(OrderImport::parse("SSID: Guest\nType: Open").password.isEmpty());
    CHECK(OrderImport::parse("Password: not-a-wlan\nSSID: Net").password.isEmpty());
    OrderImport::VenueCatalog catalog;
    catalog.buyouts = {{"Legacy", {"Alsace"}}, {"Expansion", {"Avignon"}}, {"Encore", {"Bach"}}};
    catalog.rooms = {{"Bach", "Bach"}, {"Latour_3", "Latour 3"}, {"Lafite_1|2|3", "Lafite 1|2|3"}};
    auto coverageFor = [&](QString text) {
        return OrderImport::matchCoverage(OrderImport::parse(text), catalog);
    };
    catalog.rooms.insert("Avignon", "Avignon");
    catalog.rooms.insert("Latour_1|4", "Latour 1|4");
    catalog.rooms.insert("Cristal_2|4", "Cristal 2|4");
    for (const auto &text :
         {"Room: Avignon 2", "Venue: AVIGNON-2", "Location: Avignon #2", "Notes\nAvignon 2", "Avignon 2",
          "Avignon 2 - Wi-Fi", "AP Group: Avignon2", "Avignon 2: Staff Wi-Fi",
          "Install Info #123\nSample - Avignon 2: Staff Wi-Fi", "Install Info #123 Sample - Avignon 2"}) {
        const auto result = coverageFor(text);
        CHECK(result.groups == QStringList{"Avignon"} && result.buyouts.isEmpty());
    }
    CHECK(coverageFor("Room: Latour 4").groups.join(",") == "Latour_1|4");
    CHECK(coverageFor("Room: Cristal 2").groups.join(",") == "Cristal_2|4");
    CHECK(coverageFor("Room: Lafite 2").groups.join(",") == "Lafite_1|2|3");
    CHECK(!coverageFor("Room: Latour 8").matched());
    CHECK(!coverageFor("SSID: Avignon 2 Password: ExampleOnly7").matched());
    CHECK(!coverageFor("Notes: Avignon 2, Unknown").matched());
    catalog.rooms.insert("Other", "Avignon");
    CHECK(!coverageFor("Room: Avignon 2").matched());
    catalog.rooms.remove("Other");
    catalog.rooms.insert("Avignon_2", "Avignon 2");
    CHECK(coverageFor("Room: Avignon 2").groups.join(",") == "Avignon_2");
    CHECK(!coverageFor("Room: Avignon 3").matched());
    catalog.rooms.remove("Avignon_2");
    catalog.rooms.insert("Latour_4|9", "Latour 4|9");
    CHECK(!coverageFor("Room: Latour 4").matched());
    catalog.rooms.remove("Latour_4|9");
    CHECK(coverageFor(example).buyouts.join(",") == "Legacy,Expansion");
    CHECK(coverageFor("Venue: Wynn Convention & Meeting Space + Expansion").buyouts.join(",") ==
          "Legacy,Expansion");
    CHECK(coverageFor("Encore buyout").buyouts.join(",") == "Encore");
    CHECK(coverageFor("Venue: Legacy + Expansion").buyouts.join(",") == "Legacy,Expansion");
    CHECK(coverageFor("Install Info #10\nSample - AP Group: Bach: Staff Wi-Fi").groups.join(",") == "Bach");
    CHECK(coverageFor("Notes: Room: Bach only").groups.join(",") == "Bach");
    CHECK(coverageFor("Notes\nBach / Latour 3").groups.join(",") == "Bach,Latour_3");
    CHECK(!coverageFor("Venue: Encore").matched());
    CHECK(!coverageFor("Venue: Red Rock buyout").matched());
    CHECK(!coverageFor("SSID: Bach Password: Encore buyout").matched());
    CHECK(!coverageFor("Onsite Contact: Bach\nCSR: Encore buyout").matched());
    const auto withNote = [&](QString note) {
        return QString(example).replace("Notes\n", "Notes\n" + note + "\n");
    };
    const auto single = coverageFor(withNote("AP Group: Bach"));
    CHECK(single.groups.join(",") == "Bach" && single.buyouts.isEmpty());
    CHECK(coverageFor(withNote("Room: Avignon 2")).groups.join(",") == "Avignon");
    CHECK(coverageFor(withNote("Rooms: Latour 3, Bach")).groups.join(",") == "Latour_3,Bach");
    CHECK(coverageFor(withNote("Lafite_1|2|3")).groups.join(",") == "Lafite_1|2|3");
    CHECK(!coverageFor(withNote("Room: Latour")).matched());
    CHECK(!coverageFor(withNote("AP Groups: Bach, Missing")).matched());
    CHECK(!coverageFor(withNote("Except Bach")).matched());
    CHECK(!coverageFor(withNote("Limited to ballroom")).matched());
    CHECK(!coverageFor(withNote("Bach, Missing")).matched());
    CHECK(!coverageFor(withNote("Encore buyout")).matched());
    CHECK(!coverageFor("AP group: default").matched());
    catalog.rooms.insert("Duplicate", "Bach");
    CHECK(!coverageFor(withNote("Room: Bach")).matched());
    catalog.rooms.remove("Duplicate");
    const auto sampleTitle =
        qEnvironmentVariable("ACS_TEST_ORDER_TITLE", "Example Crystal of America - Avignon 2");
    const auto avignonOrder = QString(example).replace(
        "Sample Events - Wynn Convention and Meeting Space + Expansion: Staff Wi-Fi", sampleTitle);
    const auto primary = OrderImport::parse(avignonOrder);
    CHECK(primary.company == sampleTitle.section(" - ", 0, 0));
    const auto reconcile = [&](QString other) {
        return OrderImport::reconcileScans(primary, OrderImport::parse(other), catalog);
    };
    for (const auto &variant :
         QStringList{" - Avignon 2", "-Avignon 2", " -Avignon 2", "- Avignon 2", " — AVIGNON 2.",
                     "- Avignon #2", " - Avignon", " - Avignon2", " -\nAvignon 2"}) {
        const auto text = QString(avignonOrder).replace(" - Avignon 2", variant);
        auto order = reconcile(text);
        CHECK(!order.venueUncertain && !order.verifyGroup);
        CHECK(OrderImport::matchCoverage(order, catalog).groups == QStringList{"Avignon"});
    }
    const auto roomFromLabel = reconcile("Room: Avignon 2\nSSID: Sample Staff Password: ExampleOnly7");
    CHECK(!roomFromLabel.venueUncertain && !roomFromLabel.verifyGroup);
    const auto wrongKey = reconcile(QString(avignonOrder).replace("ExampleOnly7", "ExampleOnly8"));
    CHECK(wrongKey.uncertain && !wrongKey.venueUncertain);
    const auto missed = OrderImport::parse(QString(avignonOrder).replace("Avignon", "Avign0n"));
    for (const auto &order : {OrderImport::reconcileScans(primary, missed, catalog),
                              OrderImport::reconcileScans(missed, primary, catalog)}) {
        CHECK(order.verifyGroup && !order.venueUncertain);
        CHECK(OrderImport::matchCoverage(order, catalog).groups == QStringList{"Avignon"});
    }
    CHECK(reconcile("Room: Bach").venueUncertain);
    CHECK(reconcile("Room: Latour 3").conflictingGroups.contains("Latour_3"));
    CHECK(reconcile(example).venueUncertain);
    CHECK(reconcile("Room: Unknown Ballroom").venueUncertain);
    CHECK(reconcile("Notes: Except Avignon").venueUncertain);
    CHECK(!OrderImport::matchCoverage(reconcile("Room: Bach"), catalog).matched());
    auto unconfirmedBuyout = OrderImport::reconcileScans(draft, OrderImport::Order{}, catalog);
    CHECK(!OrderImport::matchCoverage(unconfirmedBuyout, catalog).matched());
    const auto noisy =
        OrderImport::parse(QString(avignonOrder).replace("Notes\n", "Notes\nSetup requested\n"));
    auto agreed = OrderImport::reconcileScans(noisy, primary, catalog);
    CHECK(agreed.verifyGroup &&
          OrderImport::matchCoverage(agreed, catalog).groups == QStringList{"Avignon"});
    const auto list1 = OrderImport::parse("Room: Bach, Avignon 2");
    const auto list2 = OrderImport::parse("Rooms: Avignon #2, Bach");
    CHECK(!OrderImport::reconcileScans(list1, list2, catalog).venueUncertain);
    const auto fromScan = [&](QString text) {
        return OrderImport::matchCoverage(OrderImport::parseScreenshot(text.split('\n'), catalog), catalog);
    };
    CHECK(fromScan(QString(avignonOrder).replace("Avignon", "Avign0n")).groups == QStringList{"Avignon"});
    CHECK(fromScan(QString(avignonOrder).replace("Avignon", "Avlgnon")).groups == QStringList{"Avignon"});
    CHECK(!fromScan(QString(avignonOrder).replace("Avignon 2", "Except Avignon 2")).matched());
    CHECK(!fromScan(QString(avignonOrder).replace("Avignon 2", "Unknown 2")).matched());
    CHECK(!fromScan(QString(avignonOrder).replace("Notes\n", "Notes\nRoom: Unknown\n")).matched());
    CHECK(!fromScan(QString(avignonOrder).replace("Notes\n", "Notes\nSetup time: 10:00 AM except Bach\n"))
               .matched());
    CHECK(!fromScan("SSID: Avignon 2 Password: ExampleOnly7").matched());
    auto uncertain = draft;
    uncertain.venueUncertain = true;
    CHECK(!OrderImport::matchCoverage(uncertain, catalog).matched());
    if (app.arguments().contains("--ocr")) {
        QImage input(1120, 280, QImage::Format_RGB32);
        input.fill(Qt::white);
        QPainter painter(&input);
        QFont font("Arial");
        font.setPixelSize(20);
        painter.setFont(font);
        painter.drawText(input.rect().adjusted(25, 20, -20, -20), Qt::AlignLeft | Qt::AlignTop, example);
        painter.end();
        const auto ctrlV = [&](QWidget *widget) {
            QKeyEvent key(QEvent::KeyPress, Qt::Key_V, Qt::ControlModifier);
            QApplication::sendEvent(widget, &key);
        };
        QApplication::clipboard()->setText("TextPaste");
        ssid->clear();
        ctrlV(ssid);
        CHECK(ssid->text() == "TextPaste");
        action->setCurrentIndex(NewWlan);
        QApplication::clipboard()->setImage(input);
        for (int siteIndex : QList<int>{WynnEncore, Stations, WynnTowers, 3}) {
            if (siteIndex == 3)
                mode->setCurrentIndex(1);
            else
                tabs->setCurrentIndex(siteIndex);
            CHECK(imports->isEnabled());
            bool recognizedPreview = false;
            QTimer poll;
            QElapsedTimer elapsed;
            elapsed.start();
            QObject::connect(&poll, &QTimer::timeout, &window, [&] {
                auto *dialog = qobject_cast<QDialog *>(app.activeModalWidget());
                if (!dialog)
                    return;
                auto *apply = dialog->findChild<QPushButton *>("applyOrder");
                if (apply && apply->isEnabled()) {
                    auto *key = dialog->findChild<QLineEdit *>("importKey");
                    auto *choices = dialog->findChild<QComboBox *>("importCoverage");
                    recognizedPreview = key && key->echoMode() == QLineEdit::Normal &&
                                        key->displayText() == key->text() && key->text().size() >= 8 &&
                                        choices &&
                                        (siteIndex != WynnTowers || choices->findData("suggest") == -1);
                    dialog->reject();
                } else if (elapsed.elapsed() > 15000)
                    dialog->reject();
            });
            poll.start(30);
            ctrlV(siteIndex == 3 ? static_cast<QWidget *>(&window) : static_cast<QWidget *>(ssid));
            poll.stop();
            CHECK(recognizedPreview && ssid->text() == "TextPaste");
            CHECK(!deploy->isEnabled());
        }
        mode->setCurrentIndex(0);
        tabs->setCurrentIndex(WynnEncore);
        // Re-import the same order at different zoom levels without resetting.
        // Verify the actual review suggestion AND the resulting script each time.
        struct Capture {
            int width, height, pixels, margin;
            QString text;
        };
        const QList<Capture> captures{
            {1120, 280, 20, 25, avignonOrder},
            {800, 206, 15, 4, avignonOrder},
            {920, 300, 16, 35, avignonOrder.section('\n', 1)},
            {1290, 440, 19, 60, avignonOrder},
            {690, 205, 13, 8, avignonOrder},
            {1150, 290, 21, 10, QString(avignonOrder).replace(" - Avignon", " -\nAvignon")},
            {1100, 370, 18, 12,
             QString(avignonOrder).replace("Engineering Data", "Setup time: 10:00 AM\nEngineering Data")},
            {990, 330, 16, 17, QString(avignonOrder).replace(" - Avignon", "  Avignon")},
            {935, 300, 17, 15,
             QString(avignonOrder).replace(" - Avignon 2", " - Avignon 2 | Wireless Internet")},
            {1120, 280, 20, 25, avignonOrder}};
        int failures = 0;
        for (int index = 0; index < captures.size(); ++index) {
            const auto &capture = captures.at(index);
            QImage avignon(capture.width, capture.height, input.format());
            avignon.fill(Qt::white);
            QPainter roomPainter(&avignon);
            auto roomFont = font;
            roomFont.setPixelSize(capture.pixels);
            roomPainter.setFont(roomFont);
            roomPainter.drawText(avignon.rect().adjusted(capture.margin, capture.margin, -2, -2),
                                 Qt::AlignLeft | Qt::AlignTop, capture.text);
            roomPainter.end();
            QApplication::clipboard()->setImage(avignon);
            QTimer reviewRoom;
            QElapsedTimer started;
            started.start();
            bool matchedRoom = false;
            QObject::connect(&reviewRoom, &QTimer::timeout, &window, [&] {
                auto *dialog = qobject_cast<QDialog *>(app.activeModalWidget());
                if (!dialog)
                    return;
                auto *apply = dialog->findChild<QPushButton *>("applyOrder");
                auto *combo = dialog->findChild<QComboBox *>("importCoverage");
                if (apply && apply->isEnabled() && combo) {
                    matchedRoom = combo->currentData() == "suggest" && combo->currentText() == "Avignon";
                    if (index == 0)
                        dialog->grab().save("avignon.png");
                    if (matchedRoom)
                        apply->click();
                    else
                        dialog->reject();
                } else if (started.elapsed() > 15000)
                    dialog->reject();
            });
            reviewRoom.start(30);
            ctrlV(ssid);
            reviewRoom.stop();
            QApplication::clipboard()->clear();
            if (!matchedRoom || !out->toPlainText().contains("AP groups (1)")) {
                fprintf(stderr, "Coverage miss at capture %d (%dpx)\n", index, capture.pixels);
                ++failures;
                continue;
            }
            const auto roomScript = generate();
            CHECK(roomScript.count("\nap-group ") == 1 && roomScript.contains("\nap-group \"Avignon\""));
        }
        printf("%d/%d repeated Ctrl+V captures selected Avignon alone.\n", int(captures.size()) - failures,
               int(captures.size()));
        CHECK(failures == 0);
        // Repeat the identical capture on every tab. A hint from another
        // site must never select that site's group on the active controller.
        for (int target : QList<int>{Stations, WynnTowers, 3, WynnEncore}) {
            mode->setCurrentIndex(target == 3 ? 1 : 0);
            if (target != 3)
                tabs->setCurrentIndex(target);
            const bool shouldMatch = target == 3 || target == WynnEncore;
            QImage same(input.size(), input.format());
            same.fill(Qt::white);
            QPainter painter(&same);
            painter.setFont(font);
            painter.drawText(same.rect().adjusted(25, 20, -20, -20), Qt::AlignLeft | Qt::AlignTop,
                             avignonOrder);
            painter.end();
            QApplication::clipboard()->setImage(same);
            bool ok = false;
            QTimer timer;
            QElapsedTimer elapsed;
            elapsed.start();
            QObject::connect(&timer, &QTimer::timeout, &window, [&] {
                auto *dialog = qobject_cast<QDialog *>(app.activeModalWidget());
                if (!dialog)
                    return;
                auto *apply = dialog->findChild<QPushButton *>("applyOrder");
                auto *combo = dialog->findChild<QComboBox *>("importCoverage");
                if (apply && apply->isEnabled() && combo) {
                    bool hint = false;
                    for (const auto *label : dialog->findChildren<QLabel *>())
                        if (label->text().contains(
                                "Avignon is available under Aruba > Wynn & Encore or Cisco"))
                            hint = true;
                    ok = shouldMatch ? combo->currentText() == "Avignon" && !hint
                                     : combo->findData("suggest") == -1 && hint;
                    if (target == Stations)
                        dialog->grab().save("other-tab.png");
                    dialog->reject();
                } else if (elapsed.elapsed() > 15000)
                    dialog->reject();
            });
            timer.start(30);
            ctrlV(&window);
            timer.stop();
            CHECK(ok);
            CHECK(mode->currentIndex() == (target == 3 ? 1 : 0));
            if (target != 3)
                CHECK(tabs->currentIndex() == target);
        }
        QApplication::clipboard()->clear();
        puts(
            "PASS same screenshot on all four tabs, with group suggestions limited to Wynn & Encore and Cisco.");
        OrderImport::Order recognized;
        auto *worker = QThread::create([&] {
            recognized = OrderImport::recognize(input, catalog);
        });
        worker->start();
        worker->wait();
        delete worker;
        CHECK(recognized.error.isEmpty() && !recognized.ssid.isEmpty() && recognized.password.size() >= 8);
        CHECK(!recognized.company.isEmpty() && !recognized.removal.isEmpty() &&
              !recognized.devices.isEmpty());
        if (recognized.venueUncertain)
            CHECK(!OrderImport::matchCoverage(recognized, catalog).matched());
        else
            CHECK(OrderImport::matchCoverage(recognized, catalog).buyouts.join(",") == "Legacy,Expansion");
        puts(recognized.venueUncertain ? "PASS OCR, uncertain venue requires manual review."
                                       : "PASS OCR, Legacy and Expansion only.");
    }
    auto &w = window;
    auto *site = tabs;
    auto *output = out;
    reset->click();
    auto *import = w.findChild<QAction *>("importOrder");
    CHECK(import && import->isEnabled());
    auto *legacy = w.findChild<QCheckBox *>("chk_wynn_legacy");
    auto *expansion = w.findChild<QCheckBox *>("chk_wynn_exp");
    auto *encore = w.findChild<QCheckBox *>("chk_encore_conv");
    CHECK(legacy && expansion && encore);
    auto tryImport = [&](bool apply, bool cisco, QString room = QString(), QString choice = QString()) {
        bool ok = false;
        QApplication::clipboard()->setText(room.isEmpty() ? example : withNote("AP group: " + room));
        QTimer::singleShot(0, &w, [&] {
            auto *dialog = qobject_cast<QDialog *>(app.activeModalWidget());
            if (!dialog)
                return;
            auto *paste = dialog->findChild<QPushButton *>("pasteOrder");
            auto *fill = dialog->findChild<QPushButton *>("applyOrder");
            if (!paste || !fill) {
                dialog->reject();
                return;
            }
            paste->click();
            const auto *password = dialog->findChild<QLineEdit *>("importKey");
            ok = fill->isEnabled() && password && password->echoMode() == QLineEdit::Normal &&
                 password->displayText() == draft.password && password->text() == draft.password &&
                 (bool(dialog->findChild<QLineEdit *>("importDate")) == cisco);
            auto *combo = dialog->findChild<QComboBox *>("importCoverage");
            ok = ok && combo;
            if (ok && choice == "correct") {
                auto *correction = dialog->findChild<QLineEdit *>("correctRoom");
                ok = correction && correction->isVisible();
                if (ok) {
                    QApplication::clipboard()->setText("Avignon 2");
                    correction->paste();
                    ok = combo->currentData() == "suggest" && combo->currentText() == "Avignon";
                    dialog->grab().save("correct-room.png");
                }
            } else if (ok && !choice.isEmpty()) {
                combo->setCurrentIndex(combo->findData(choice));
                ok = combo->currentIndex() >= 0;
            }
            if (cisco && choice.isEmpty())
                dialog->grab().save(room.isEmpty() ? "import.png" : "import-room.png");
            if (apply && ok)
                fill->click();
            else
                dialog->reject();
        });
        import->trigger();
        QApplication::clipboard()->clear();
        return ok;
    };
    encore->setChecked(true);
    CHECK(tryImport(false, false) && ssid->text().isEmpty() && encore->isChecked());
    auto hasGroups = [&](int count) {
        return output->toPlainText().contains(QString("AP groups (%1)").arg(count));
    };
    for (int index : {WynnEncore, Stations}) {
        site->setCurrentIndex(index);
        CHECK(tryImport(true, false) && ssid->text() == draft.ssid);
        CHECK(w.findChild<QLineEdit *>("entry_psk")->text() == draft.password && !deploy->isEnabled());
        if (index == WynnEncore) {
            CHECK(legacy->isChecked() && expansion->isChecked() && !encore->isChecked() && hasGroups(59));
            CHECK(tryImport(true, false, "Avignon 2") && hasGroups(1) &&
                  output->toPlainText().contains("Avignon"));
            CHECK(tryImport(true, false, "Bach") && hasGroups(1) && output->toPlainText().contains("Bach"));
            CHECK(!legacy->isChecked() && !expansion->isChecked() && !encore->isChecked());
            CHECK(tryImport(true, false, "Missing", "keep") && hasGroups(1));
            CHECK(tryImport(true, false, "Missing") && hasGroups(0));
            CHECK(tryImport(true, false, "Missing", "correct") && hasGroups(1) &&
                  output->toPlainText().contains("Avignon"));
        } else {
            CHECK(hasGroups(0));
            stationRole->setCurrentIndex(1);
            CHECK(tryImport(true, false, "DUR-Cactus") && hasGroups(1));
            CHECK(stationRole->currentText() == "10mbps-Per-User");
            CHECK(generate().contains("initial-role \"10mbps-Per-User\""));
            CHECK(tryImport(true, false, "Boardroom") && hasGroups(0));
        }
        QMetaObject::invokeMethod(&w, "on_btn_reset_clicked");
    }
    site->setCurrentIndex(WynnTowers);
    CHECK(import->isEnabled());
    group->setText("Previous");
    CHECK(tryImport(true, false) && group->text().isEmpty() && hasGroups(0));
    CHECK(tryImport(true, false, "DigiValet-Villa-RM-60601") && hasGroups(0));
    action->setCurrentIndex(LinkWlan);
    CHECK(!import->isEnabled());
    action->setCurrentIndex(NewWlan);
    mode->setCurrentIndex(1);
    CHECK(import->isEnabled() && tryImport(true, true));
    CHECK(ciscoKey->displayText() == draft.password);
    CHECK(output->toPlainText().contains(draft.company) && output->toPlainText().contains(draft.removal) &&
          output->toPlainText().contains(draft.ssid) && !output->toPlainText().contains(draft.password));
    CHECK(!deploy->isEnabled());
    CHECK(hasGroups(59));
    snap("order-cisco", 860, 560);
    CHECK(tryImport(true, true, "Avignon 2") && hasGroups(1) && output->toPlainText().contains("Avignon"));
    CHECK(tryImport(true, true, "Latour 3") && hasGroups(1));
    CHECK(tryImport(true, true, {}, "clear") && hasGroups(0));
    QWizard wizard;
    wizard.addPage(new ArubaNetworkPage);
    auto *securityPage = new ArubaSecurityPage;
    wizard.addPage(securityPage);
    CiscoNetworkPage ciscoPage({}, "Cisco");
    for (auto *page : QList<QWizardPage *>{securityPage, &ciscoPage}) {
        auto *toggle = page->findChild<QAction *>("togglePasswordVisibility");
        CHECK(toggle && checkVisibility(qobject_cast<QLineEdit *>(toggle->parent()), true));
    }
    auto sitePage = new ArubaSitePage(false);
    wizard.addPage(sitePage);
    CHECK(sitePage->findChild<QComboBox *>()->count() == 2);
    auto groupPage = new ArubaCoveragePage(data);
    wizard.addPage(groupPage);
    auto target = new ControllerLoginPage(data);
    wizard.addPage(target);
    auto preview = new ArubaPreviewPage(groupPage, data);
    wizard.addPage(preview);
    wizard.setField("site", Stations);
    wizard.setField("ssid", "Sample");
    wizard.setField("auth", "Open");
    wizard.setField("vlan", "123");
    target->initializePage();
    preview->initializePage();
    CHECK(target->leIP->isReadOnly() && target->leIP->text() == data.stations.ip);
    CHECK(matchesArubaTarget(preview->configPreview->toPlainText(), Stations, data));
    auto *wizardRole = sitePage->findChild<QComboBox *>("stationsRole");
    CHECK(wizardRole && !wizardRole->isHidden() && !wizardRole->isEditable());
    CHECK(preview->configPreview->toPlainText().contains("initial-role \"50Mbps-Per-User\""));
    wizard.setField("stationsRole", "10mbps-Per-User");
    preview->initializePage();
    CHECK(preview->configPreview->toPlainText().contains("initial-role \"10mbps-Per-User\""));
    wizard.setField("site", WynnEncore);
    preview->initializePage();
    CHECK(wizardRole->isHidden() && !preview->configPreview->toPlainText().contains("10mbps-Per-User"));
    puts("PASS Stations dropdown, role isolation, reset, import, live preview and wizard.");
    printf(
        "PASS %d checks for Towers, deployment review, site isolation, screenshot import and coverage.\n",
        checks);
    return 0;
}
