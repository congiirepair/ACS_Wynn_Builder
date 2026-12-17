#ifndef ACS_ROOM_PROVISIONING
#error Build only as a room test
#endif
#include "application/ACS_Wynn_Builder.h"
#include "controllers/Sites.h"
#ifdef ACS_ROOM_PROVISIONING
#include "provisioning/rooms/SuitePanel.h"
#endif
#ifdef ACS_AIRWAVE
#include "reporting/AirWaveReports.h"
#endif

#include "WorkspaceChecks.h"
#include <QtWidgets>
#include "provisioning/rooms/SuiteExecution.h"
#include "provisioning/rooms/SuiteAudit.h"
using namespace Rooms;
static int checks;
#define CHECK(x)                                                                                           \
    do {                                                                                                   \
        ++checks;                                                                                          \
        if (!(x)) {                                                                                        \
            fprintf(stderr, "FAIL %d %s\n", __LINE__, #x);                                                 \
            return 1;                                                                                      \
        }                                                                                                  \
    } while (false)

#ifndef ACS_ROOM_CHECKS
#error The room checks must use the isolated controller fixture
#endif
static Snapshot sample() {
    Snapshot s;
    for (auto i = sources().cbegin(); i != sources().cend(); ++i) {
        s.groups[i.key()].wlans = {"Hotel-Guest-" + i.value(), "Hotel-Services", "Hotel-Safety"};
        if (i.value().startsWith("W"))
            s.groups[i.key()].wlans.insert("Hotel-Minibar");
    }
    auto add = [&](QString token, QString group, bool online = true) {
        QString name = "LAB-" + token;
        s.aps[name] = {name, group, roomNumber(name), online};
        if (digi(group))
            s.groups[group].wlans = {"Hotel-Villa", "Hotel-Services"};
    };
    add("RM0601A", sources().key("WC"));
    add("RM0601B", sources().key("WC"));
    add("RM0602", sources().key("WC"));
    add("RM0603", sources().key("WC"), false);
    add("RM2901", sources().key("WC"));
    add("RM3001", sources().key("WR"));
    add("RM60602", sources().key("EC"));
    add("RM63002", sources().key("ER"));
    add("RM60601A", "DigiValet-Villa-RM-60601");
    add("RM60601B", "DigiValet-Villa-RM-60601");
    add("VILLA-205-LR", "DigiValet-Villa-RM-205");
    add("VILLA-205-HALL", sources().key("FV"));
    add("RM0604", "Unclassified");
    s.groups[officeGroup].wlans = {"Office-Staff", "Office-Devices"};
    add("OFFICE-01", officeGroup);
    add("OFFICE-02", officeGroup);
    add("OFFICE-03", officeGroup, false);
    return s;
}

// The test runner supplies its own controller instead of linking the deployment UI transport.
static int inventoryAttempts = 0;
void RoomPanel::startOperation(const Session &login, bool write, Request) {
    if (write || login.username != "operator" || login.password != "fixture-only")
        return;
    if (++inventoryAttempts == 1) {
        signInError("Controller sign-in failed.", false);
        return;
    }
    state = sample();
    populate();
    focusSearch();
}

void RoomPanel::run(bool write, Request r) {
    if (!write) {
        state = sample();
        populate();
        return;
    }
    auto p = plan(state, r);
    if (!p.valid() || (r.action == Action::Deploy && !r.rebootConfirmed) ||
        (r.action == Action::DirectDetach && !r.ownershipConfirmed))
        return;
    simulate(state, r, p);
    afterChange(r, p);
}

static QString fixture(const Snapshot &state) {
    QStringList result;
    for (auto i = state.groups.cbegin(); i != state.groups.cend(); ++i) {
        result << "ap-group \"" + i.key() + "\"";
        for (auto w : i->wlans)
            result << "  virtual-ap \"" + w + "\"";
        result << "!";
    }
    for (auto i = state.ssids.cbegin(); i != state.ssids.cend(); ++i) {
        const auto q = "\"" + i.key() + "\"";
        result << "wlan virtual-ap " + q << "  aaa-profile " + q << "  ssid-profile " + q << "!"
               << "aaa profile " + q << "  authentication-dot1x " + q << "!"
               << "aaa authentication dot1x " + q << "!"
               << "wlan ssid-profile " + q << "  essid \"" + i.value() + "\"" << "  ht-ssid-profile " + q
               << "!"
               << "wlan ht-ssid-profile " + q << "!";
    }
    return result.join("\n");
}

static QString inventory(const Snapshot &state) {
    QStringList lines;
    for (auto a : state.aps)
        lines << a.name + "   " + a.group + "   505H 192.0.2.1  " + (a.up ? "Up" : "Down") +
                     " 1d 2 192.0.2.3";
    lines << "Total APs:" + QString::number(state.aps.size());
    return lines.join("\n");
}

struct MockShell {
    QList<Snapshot> reads;
    QStringList writes;
    QString error = "Command rejected";
    int failAt = 0;
    int audits = 0, blockAudit = 0;
    bool exclusive(const Session &, const QString &, const QSet<QString> &) {
        return ++audits != blockAudit;
    }
    Snapshot read(const Session &) {
        return reads.isEmpty() ? Snapshot{} : reads.takeFirst();
    }
    Snapshot poll(const Session &session, const Snapshot &) {
        return read(session);
    }
    bool command(QString cmd, QString *, QString, bool = false) {
        writes << cmd;
        return writes.size() != failAt;
    }
    void pause() {}
    bool interrupted() {
        return false;
    }
};

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QTemporaryDir isolated;
    CHECK(isolated.isValid());
    CHECK(QGuiApplication::platformName() == "offscreen");
    QStandardPaths::setTestModeEnabled(true);
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, isolated.path());
    const Session live{"172.25.121.132", "/md/WYNN-ENCORE", {}, {}};
    CHECK(live.canDeploy());
    auto other = live;
    other.node = "/mm";
    CHECK(!other.canDeploy());
    other = live;
    other.host = "192.0.2.7";
    CHECK(!other.canDeploy());
    CHECK(!execute(other, {}, {}, {}).ok);
    CHECK(roomNumber("LAB-RM0601A") == "601" && roomNumber("LAB-RM60601A") == "60601");
    CHECK(roomNumber("LAB-RM0601-RM0301").isEmpty());
    QString error;
    CHECK(roomsIn("601,60601", error).size() == 2 && roomsIn("601-750", error).isEmpty());
    const auto lookup601 = roomFilter(" 601 ", error);
    CHECK(error.isEmpty() && lookup601.matches({"AP-RM0601A", "WC", "601", true}));
    CHECK(lookup601.matches({"AP-RM60601", "EC", "60601", false}));
    CHECK(lookup601.matches({"AP-RM16012", "WC", "16012", true}));
    CHECK(lookup601.matches({"AP-601-NORTH", "OTHER", {}, false}));
    CHECK(!lookup601.matches({"AP-RM60602", "601", "60602", true}));
    CHECK(roomFilter("60", error).isEmpty() && !error.isEmpty());
    CHECK(roomFilter("", error).isEmpty() && error.isEmpty());
    CHECK(!roomFilter("601,602", error).matches({"AP-RM60601", "EC", "60601", true}));
    CHECK(!roomFilter("601-603", error).matches({"AP-RM60601", "EC", "60601", true}));
    auto s = sample();
    CHECK(unchanged(s, parse(inventory(s), fixture(s))));
    CHECK(!parse(inventory(s).section('\n', 1), fixture(s)).ready());
    CHECK(!parse(inventory(s) + inventory(s), fixture(s)).ready());
    CHECK(!parse(inventory(s), "").ready());
    CHECK(!parse("--More--\n" + inventory(s), fixture(s)).ready());
    auto scale = s;
    for (int n = 0; n < 5600; ++n) {
        auto name = "TEST-RM" + QString::number(n + 1000);
        scale.aps[name] = {name, sources().key("WC"), roomNumber(name), true};
    }
    int matching = 0;
    for (const auto &ap : scale.aps)
        if (lookup601.matches(ap))
            ++matching;
    CHECK(matching == 19); // Four fixtures, five x601 rooms and 6010 through 6019.
    CHECK(unchanged(scale, parse(inventory(scale), fixture(scale))));
    CHECK(!Session().canDeploy());
    CHECK(!execute({}, s, {}, {}).ok);
    Request r;
    r.source = sources().key("WC");
    r.customer = "Summit";
    auto create = plan(s, r);
    CHECK(create.valid() && create.group == "ACS_Summit_WC");
    CHECK(!commands(s, r, create).contains("ap-group \"" + r.source + "\""));
    simulate(s, r, create);
    CHECK(!plan(s, r).valid());
    auto quiet = [](QString) {};
    MockShell createLab{{sample(), s}};
    CHECK(runVerified(createLab, live, sample(), r, quiet).ok);
    CHECK(createLab.writes.last() == "write memory");
    MockShell faulty{{sample()}};
    faulty.failAt = 2;
    CHECK(!runVerified(faulty, live, sample(), r, quiet).ok && faulty.writes.size() == 2);
    auto empty = s;
    r.action = Action::Move;
    r.selected = {"LAB-RM0601A"};
    CHECK(!plan(s, r).valid());
    r.action = Action::Add;
    r.ssid = "Summit Guest";
    r.vlan = "207";
    r.security = "WPA2-PSK";
    r.key = "synthetic";
    r.role = roles().at(2);
    for (const auto &role : roles()) {
        r.role = role;
        auto p = plan(s, r);
        CHECK(p.valid() && !p.operations.join("\n").contains(r.key));
        auto lines = commands(s, r, p).join("\n");
        CHECK(lines.contains("initial-role \"" + role + "\"") && lines.contains("essid \"Summit Guest\""));
        CHECK(lines.contains("forward-mode tunnel") && lines.contains("vlan 207"));
        CHECK(lines.contains("wlan virtual-ap \"Summit Guest\"") &&
              !lines.contains("ap-group \"" + r.source + "\""));
    }
    auto add = plan(s, r);
    simulate(s, r, add);
    CHECK(!plan(s, r).valid());
    CHECK(ownerOf(s, create.group, add.profile) == r.customer);
    InventoryFilter filter;
    const auto raw = (fixture(s) + "\r\n  wpa-passphrase \"do-not-retain\"\r\n!\n").toUtf8();
    bool complete = true;
    for (int i = 0; i < raw.size(); i += 7)
        complete = complete && filter.consume(raw.mid(i, 7));
    CHECK(complete);
    CHECK(!filter.filtered.contains("do-not-retain"));
    CHECK(unchanged(parse(inventory(s), filter.filtered), s));
    InventoryFilter bare;
    CHECK(bare.consume("ap-group Test\n  ap-system-profile default\n  virtual-ap Staff\n  !\n"));
    CHECK(bare.filtered ==
          "ap-group \"Test\"\n  ap-system-profile \"default\"\n  virtual-ap \"Staff\"\n!\n");
    CHECK(!bare.consume("wlan virtual-ap \"broken\n"));
    InventoryFilter incomplete;
    CHECK(!incomplete.consume("ap-group \"test\"\n--More--\n"));
    CHECK(!refresh(other).ok);

    // Simulated SSH chunks exercise the same completion policy as live reads.
    ControllerReply hello("");
    CHECK(hello.append("\x1b[0m(LAB) [mynode] #\b", 1600));
    CHECK(hello.complete({}, false, 1900));
    ControllerReply pagingReply("no paging");
    CHECK(pagingReply.append("(LAB) [mm] #", 100));
    CHECK(!pagingReply.complete("mm", false, 450) && pagingReply.error.isEmpty());
    CHECK(pagingReply.append("no paging\r(LAB) [mm] # #\b", 510));
    CHECK(pagingReply.complete("mm", false, 800));
    ControllerReply silent("cd /mm");
    CHECK(!silent.complete("mm", false, 45000) && silent.error.contains("Selecting /mm") &&
          silent.error.contains("No data"));
    ControllerReply partial("show ap database");
    CHECK(partial.append("show ap database\r\nTotal APs:0\r\n", 10000));
    CHECK(!partial.complete("mm", false, 55000) && partial.error.contains("idle"));
    ControllerReply slow("show ap database");
    CHECK(slow.append("show ap database\r\n", 12000));
    CHECK(!slow.complete("mm", false, 49000) && slow.error.isEmpty());
    CHECK(slow.append(inventory(scale).toUtf8(), 51000));
    CHECK(slow.append("\r\n(LAB) [mm] ", 52000));
    CHECK(!slow.complete("mm", false, 52500) && slow.error.isEmpty());
    CHECK(slow.append("#", 53000) && !slow.complete("mm", false, 53100));
    CHECK(slow.append(" \b# ", 53200) && slow.complete("mm", false, 53500));
    CHECK(parseDatabase(QString::fromUtf8(slow.output)).aps.size() == scale.aps.size());
    ControllerReply configReply("show configuration effective");
    CHECK(configReply.append("show configuration effective\r\n", 5000));
    CHECK(configReply.append(raw, 47000));
    CHECK(configReply.append("\r(LAB) [WYNN-ENCORE] # # ", 76000));
    CHECK(configReply.complete("WYNN-ENCORE", false, 76500));
    CHECK(unchanged(parse(inventory(s), configReply.filter.filtered), s));
    ControllerReply never("show ap database");
    CHECK(never.append("AP Database", 299990));
    CHECK(!never.complete("mm", false, 300000) && never.error.contains("five minutes"));
    ControllerReply pager("show ap database");
    CHECK(pager.append("show ap database\r\n--Mo", 100) && !pager.append("re--", 120));
    CHECK(pager.error.contains("paging"));
    ControllerReply wrong("cd /md/WYNN-ENCORE");
    CHECK(wrong.append("cd /md/WYNN-ENCORE\n(LAB) [mm] #", 100));
    CHECK(!wrong.complete("WYNN-ENCORE", false, 400) && wrong.error.contains("unexpected node"));
    ControllerReply pending("cd /mm");
    CHECK(pending.append("cd /mm\n(LAB) ^[mm] # #", 100));
    CHECK(!pending.complete("mm", false, 400) && pending.error.contains("outstanding"));
    ControllerReply sensitive("wpa-passphrase \"example-only\"");
    CHECK(!sensitive.complete("WYNN-ENCORE", true, 45000));
    CHECK(!sensitive.error.contains("example-only") && !sensitive.status(900).contains("example-only"));
    r.ssid = "Summit Staff";
    r.security = "Open";
    r.vlan = "";
    auto second = plan(s, r);
    CHECK(second.valid() && second.profile != add.profile &&
          !commands(s, r, second).join("\n").contains(r.key));
    simulate(s, r, second);
    r.action = Action::Move;
    for (auto name : {"LAB-RM0603", "LAB-RM60601A", "LAB-VILLA-205-LR", "missing", "LAB-RM3001"}) {
        r.selected = {name};
        CHECK(!plan(s, r).valid());
    }
    r.selected = {"LAB-RM0601A", "LAB-RM0601A"};
    CHECK(!plan(s, r).valid());
    r.selected = {"LAB-RM0601B"};
    auto conflict = s;
    conflict.groups[create.group].wlans.remove("Hotel-Safety");
    CHECK(!plan(conflict, r).valid() && !unchanged(s, conflict));
    conflict = s;
    conflict.groups[r.source].settings << "radio-profile other";
    CHECK(!plan(conflict, r).valid());
    auto move = plan(s, r);
    CHECK(move.valid() && commands(s, r, move).size() == 1);
    const auto before = s;
    simulate(s, r, move);
    auto down = s;
    down.aps["LAB-RM0601B"].up = false;
    auto both = s;
    both.aps["LAB-RM0601A"].group = create.group;
    auto batch = r;
    batch.selected << "LAB-RM0601A";
    MockShell lab{{before, down, s, s, s, s, both, both, both}};
    CHECK(runVerified(lab, live, before, batch, quiet).ok);
    CHECK(lab.writes.filter("ap-regroup").size() == 2 && lab.reads.isEmpty());
    CHECK(!lab.writes.contains("cd /mm") && lab.writes.count("cd /md/WYNN-ENCORE") == 2);
    CHECK(lab.writes.at(1) == "ap-regroup ap-name LAB-RM0601B ACS_Summit_WC");
    MockShell stale{{both}};
    CHECK(!runVerified(stale, {}, before, batch, quiet).ok && stale.writes.isEmpty());
    MockShell lost{{before, down}};
    CHECK(!runVerified(lost, {}, before, batch, quiet).ok && lost.writes.filter("ap-regroup").size() == 1);
    MockShell reassigned{{before, s, s, both}};
    CHECK(!runVerified(reassigned, {}, before, batch, quiet).ok &&
          reassigned.writes.filter("ap-regroup").size() == 1);
    CHECK(s.aps["LAB-RM0601A"].group == r.source && s.aps["LAB-RM0601B"].group == create.group);
    {
        // No deployment history or AP selections on the second laptop.
        auto secondPC = parse(inventory(both), fixture(both));
        Request finish;
        finish.source = create.group;
        finish.action = Action::Cleanup;
        finish.customer = "Summit";
        auto cleanup = plan(secondPC, finish);
        CHECK(cleanup.valid() && cleanup.steps.size() == 4 && cleanup.steps.first().selected.size() == 2);
        CHECK(cleanup.original == sources().key("WC") && cleanup.operations.join(" ").contains("WC"));
        CHECK(commands(secondPC, finish, cleanup).isEmpty());
        MockShell unconfirmed;
        CHECK(!runVerified(unconfirmed, live, secondPC, finish, quiet).ok && unconfirmed.writes.isEmpty());
        finish.cleanupConfirmed = true;
        auto reviewed = secondPC;
        auto next = secondPC;
        MockShell complete;
        QStringList removed;
        for (const auto &part : cleanup.steps) {
            if (part.action == Action::Restore) {
                complete.reads << next;
                for (const auto &ap : part.selected) {
                    complete.reads << next;
                    next.aps[ap].group = cleanup.original;
                    complete.reads << next << next << next;
                }
            } else {
                complete.reads << next << next;
                auto change = plan(next, part);
                CHECK(change.valid());
                simulate(next, part, change);
                if (part.action == Action::Remove) {
                    removed << part.profile;
                    eraseProfiles(next, part.profile);
                }
                complete.reads << next;
            }
        }
        CHECK(unchanged(next, sample()));
        CHECK(removed.size() == 2);
        auto blocked = complete;
        blocked.blockAudit = 1;
        CHECK(!runVerified(blocked, live, reviewed, finish, quiet).ok && blocked.writes.isEmpty());
        auto newReference = complete;
        newReference.blockAudit = 2;
        CHECK(!runVerified(newReference, live, reviewed, finish, quiet).ok);
        CHECK(newReference.writes.filter("ap-regroup").size() == 2 &&
              !newReference.writes.contains("configure terminal"));
        auto firstOffline = complete;
        firstOffline.reads[1].aps["LAB-RM0601B"].up = false;
        CHECK(!runVerified(firstOffline, live, reviewed, finish, quiet).ok &&
              firstOffline.writes.isEmpty());
        auto badReturn = complete;
        badReturn.reads[4].aps["LAB-RM0601A"].up = false;
        CHECK(!runVerified(badReturn, live, reviewed, finish, quiet).ok &&
              !badReturn.writes.contains("configure terminal"));
        auto failedPurge = complete;
        failedPurge.reads[11] = failedPurge.reads[10];
        CHECK(!runVerified(failedPurge, live, reviewed, finish, quiet).ok &&
              failedPurge.writes.filter("no ap-group").isEmpty());
        auto done = runVerified(complete, live, reviewed, finish, quiet);
        CHECK(done.ok && unchanged(done.inventory, sample()) && complete.reads.isEmpty());
        CHECK(complete.writes.filter("ap-regroup").size() == 2 && complete.audits == 4);
        for (const auto &wlan : removed) {
            for (const auto &kind : {"wlan virtual-ap", "wlan ssid-profile", "wlan ht-ssid-profile",
                                     "aaa profile", "aaa authentication dot1x"})
                CHECK(complete.writes.count(QString("no ") + kind + " \"" + wlan + "\"") == 1);
        }
        CHECK(complete.writes.filter("Hotel-").isEmpty());
        CHECK(complete.writes.at(complete.writes.size() - 3) == "no ap-group \"" + create.group + "\"");
        auto neverMoved = parse(inventory(before), fixture(before));
        CHECK(plan(neverMoved, finish).steps.size() == 3 &&
              plan(neverMoved, finish).steps.first().action == Action::Remove);
        MockShell noAPs;
        auto after = neverMoved;
        for (const auto &step : plan(neverMoved, finish).steps) {
            noAPs.reads << after << after;
            auto part = plan(after, step);
            simulate(after, step, part);
            if (step.action == Action::Remove)
                eraseProfiles(after, step.profile);
            noAPs.reads << after;
        }
        CHECK(runVerified(noAPs, live, neverMoved, finish, quiet).ok);
        CHECK(noAPs.writes.filter("ap-regroup").isEmpty() && unchanged(after, sample()));
        auto wrong = reviewed;
        wrong.aps["LAB-RM0601B"].up = false;
        CHECK(!plan(wrong, finish).valid());
        wrong = reviewed;
        wrong.groups[officeGroup].wlans.insert(add.profile);
        CHECK(!plan(wrong, finish).valid());
        wrong = reviewed;
        wrong.outsideReferences.insert(add.profile);
        CHECK(!plan(wrong, finish).valid());
        wrong = reviewed;
        wrong.definitions[add.profile].remove("aaa profile");
        CHECK(!plan(wrong, finish).valid());
        wrong = reviewed;
        wrong.groups[create.group].settings << "unknown-setting";
        CHECK(!plan(wrong, finish).valid());
        for (const auto &site : sources().keys()) {
            auto originalRequest = finish;
            originalRequest.source = site;
            CHECK(!plan(reviewed, originalRequest).valid());
        }
        auto villa = finish;
        villa.source = "DigiValet-Villa-RM-60601";
        CHECK(!plan(reviewed, villa).valid());
        const auto text = fixture(reviewed).toUtf8() + "\n";
        const QSet<QString> owned{add.profile, second.profile};
        CleanupAudit good(create.group, owned);
        for (int i = 0; i < text.size(); i += 11)
            CHECK(good.consume(text.mid(i, 11)));
        CHECK(good.complete());
        CleanupAudit sharedRef(create.group, owned);
        CHECK(sharedRef.consume(text) &&
              !sharedRef.consume("  unknown-reference \"" + add.profile.toUtf8() + "\"\n"));
        CleanupAudit missingProfile(create.group, owned);
        CHECK(missingProfile.consume("ap-group \"" + create.group.toUtf8() + "\"\n") &&
              !missingProfile.complete());
        CleanupAudit child(create.group, owned, "md1");
        CHECK(child.consume("hostname \"MD1\"\n!\n") && child.complete());
        CHECK(!child.consume("  virtual-ap \"" + second.profile.toUtf8() + "\"\n"));
        CleanupAudit unreadable(create.group, owned, "md1");
        CHECK(!unreadable.complete() && !unreadable.consume("% permission denied\n"));
        const QString tree = "/md/WYNN-ENCORE Group\n/md/WYNN-ENCORE/ab:01:02:03:04:05 Device MD1\n";
        const QString devices =
            "192.0.2.1 None Master Bldg conductor Model 8 up\n192.0.2.2 None MD1 Bldg MD Model 8 up\nTotal Switches:2\n";
        CHECK(towersDevices(tree, devices).size() == 1);
        CHECK(towersDevices(tree, {}).isEmpty() && towersDevices({}, devices).isEmpty());
        CHECK(towersDevices(tree + "/md/WYNN-ENCORE/other Group\n", devices).isEmpty());
        CHECK(towersDevices(tree, QString(devices).replace("MD1", "MD2")).isEmpty());
        CHECK(towersDevices(tree, QString(devices).replace("up", "down")).isEmpty());
    }
    // The second operator sees only controller output, without an order history.
    s = parse(inventory(s), fixture(s));
    CHECK(ownerOf(s, create.group, add.profile) == r.customer);
    r.source = create.group;
    r.action = Action::Remove;
    r.profile = second.profile;
    auto remove = plan(s, r);
    CHECK(remove.valid());
    simulate(s, r, remove);
    auto relink = r;
    relink.action = Action::Link;
    relink.profile = second.profile;
    CHECK(plan(s, relink).valid());
    CHECK(!commands(s, r, remove).join(" ").contains("no wlan"));
    r.profile = add.profile;
    CHECK(!plan(s, r).valid());
    r.action = Action::Delete;
    CHECK(!plan(s, r).valid());
    r.action = Action::Restore;
    auto restore = plan(s, r);
    CHECK(restore.valid() && restore.original == create.original);
    simulate(s, r, restore);
    r.action = Action::Remove;
    conflict = s;
    conflict.groups["HN"].wlans.insert(add.profile);
    CHECK(!plan(conflict, r).valid());
    conflict = s;
    conflict.outsideReferences.insert(add.profile);
    CHECK(!plan(conflict, r).valid());
    conflict = s;
    conflict.links.remove(add.profile);
    CHECK(!plan(conflict, r).valid());
    r.customer = "Other";
    CHECK(!plan(s, r).valid());
    r.customer = "Summit";
    remove = plan(s, r);
    CHECK(remove.valid());
    simulate(s, r, remove);
    CHECK(s.groups == empty.groups && s.ssids.contains(add.profile) && s.ssids.contains(second.profile));
    r.action = Action::Delete;
    auto drop = plan(s, r);
    CHECK(drop.valid());
    simulate(s, r, drop);
    CHECK(s.groups == sample().groups);
    r.source = "DigiValet-Villa-RM-60601";
    for (auto a : {Action::Create, Action::Delete, Action::Move, Action::Restore}) {
        r.action = a;
        CHECK(!plan(s, r).valid());
    }
    r.action = Action::Add;
    r.ssid = "Villa Staff";
    auto direct = plan(s, r);
    CHECK(direct.valid() && direct.group == r.source);
    simulate(s, r, direct);
    r.profile = direct.profile;
    r.action = Action::Remove;
    CHECK(!plan(s, r).valid());
    {
        auto detach = r;
        detach.action = Action::DirectDetach;
        detach.selected.clear();
        auto d = plan(s, detach);
        CHECK(d.valid() && d.group == r.source);
        CHECK(commands(s, detach, d).filter("no ") == QStringList{"no virtual-ap \"Villa Staff\""});
        auto future = s;
        simulate(future, detach, d);
        CHECK(completeProfile(future, detach.profile) &&
              future.groups[r.source] == sample().groups[r.source]);
        MockShell blocked{{s}};
        CHECK(!runVerified(blocked, live, s, detach, quiet).ok && blocked.writes.isEmpty());
        detach.ownershipConfirmed = true;
        MockShell audited{{s, s, future}};
        CHECK(runVerified(audited, live, s, detach, quiet).ok && audited.audits == 1);
        MockShell unknown{{s}};
        unknown.blockAudit = 1;
        CHECK(!runVerified(unknown, live, s, detach, quiet).ok && unknown.writes.isEmpty());
        auto shared = s;
        shared.groups[officeGroup].wlans.insert(detach.profile);
        CHECK(!plan(shared, detach).valid());
        detach.source = sources().key("WC");
        CHECK(!plan(s, detach).valid());
        detach.source = r.source;
        detach.profile = "Hotel-Services";
        CHECK(!plan(s, detach).valid());
        detach.action = Action::Deploy;
        detach.selected = {"LAB-RM60601A"};
        CHECK(!plan(s, detach).valid());
    }
    for (auto site : sources().keys()) {
        r.action = Action::Create;
        r.source = site;
        r.selected.clear();
        auto p = plan(s, r);
        CHECK(p.valid() && original(p.group) == site);
        auto area = sample();
        auto order = r;
        simulate(area, order, p);
        order.action = Action::Add;
        order.ssid = "Guest";
        auto wlan = plan(area, order);
        CHECK(wlan.valid());
        simulate(area, order, wlan);
        order.action = Action::Move;
        order.selected.clear();
        for (auto ap : area.aps)
            if (ap.group == site && ap.up) {
                order.selected << ap.name;
                break;
            }
        auto forward = plan(area, order);
        CHECK(forward.valid());
        auto unsafe = area;
        unsafe.groups[site].settings << "[unsupported setting]";
        unsafe.groups[p.group].settings = unsafe.groups[site].settings;
        CHECK(!plan(unsafe, order).valid());
        const auto start = area;
        simulate(area, order, forward);
        order.source = p.group;
        order.action = Action::Restore;
        auto recovery = plan(area, order);
        CHECK(recovery.valid() && recovery.original == site);
        MockShell restoreLab{{area, start, start, start}};
        CHECK(runVerified(restoreLab, live, area, order, quiet).ok);
        CHECK(restoreLab.writes.last() == "ap-regroup ap-name " + order.selected.first() + " " + site);
        simulate(area, order, recovery);
        CHECK(unchanged(area, start));
    }
    for (auto invalid :
         {"", "A_", "X\n123", "ACS DigiValet", "DigiValet", "DigiValet-X", "ExcessivelyLongName"}) {
        r.customer = invalid;
        CHECK(!plan(s, r).valid());
    }

    auto office = sample();
    Request seed;
    seed.source = officeGroup;
    seed.action = Action::OfficeAdd;
    seed.role = roles().at(2);
    seed.security = "Open";
    seed.vlan = "205";
    for (auto name : {"Office First", "Office Second"}) {
        seed.ssid = name;
        auto addOffice = plan(office, seed);
        CHECK(addOffice.valid() && addOffice.group == officeGroup);
        auto script = commands(office, seed, addOffice);
        CHECK(script.contains("ap-group \"ACS_Office\"") && !script.join("\n").contains("ap-regroup"));
        simulate(office, seed, addOffice);
    }
    seed.source = sources().key("WC");
    CHECK(!plan(office, seed).valid());
    seed.source = officeGroup;
    for (auto source : sources().keys()) {
        auto prep = seed;
        prep.customer = "Lab";
        prep.action = Action::Prepare;
        prep.ssid = "New Customer";
        prep.source = source;
        auto before = office;
        before.groups[source].settings << "ap-system-profile \"Lab System\"";
        auto combined = plan(before, prep);
        CHECK(combined.valid() && combined.group == "ACS_Lab_" + sources().value(source));
        auto script = commands(before, prep, combined);
        CHECK(script.count("configure terminal") == 1 && script.count("write memory") == 1);
        CHECK(script.last() == "write memory" && script.contains("ap-system-profile \"Lab System\""));
        CHECK(script.contains("wlan virtual-ap \"New Customer\"") &&
              script.contains("virtual-ap \"New Customer\""));
        CHECK(script.filter(QRegularExpression("^ap-group ")).size() == 1 &&
              script.contains("ap-group \"" + combined.group + "\""));
        CHECK(!script.contains("ap-group \"" + source + "\"") && script.filter("ap-regroup").isEmpty());
        for (const auto &w : before.groups[source].wlans)
            CHECK(script.count("virtual-ap \"" + w + "\"") == 1);
        auto after = before;
        simulate(after, prep, combined);
        CHECK(after.groups[source] == before.groups[source]);
        CHECK(after.groups[combined.group].wlans ==
              before.groups[source].wlans + QSet<QString>{"New Customer"});
        CHECK(!plan(after, prep).valid());
        MockShell verified{{before, after}};
        CHECK(runVerified(verified, live, before, prep, quiet).ok);
        CHECK(verified.writes.first() == "cd /md/WYNN-ENCORE" && verified.writes.mid(1) == script);
        auto newer = before;
        newer.groups[source].wlans.insert("Changed");
        MockShell changed{{newer}};
        CHECK(!runVerified(changed, live, before, prep, quiet).ok && changed.writes.isEmpty());
        MockShell partialWrite{{before}};
        partialWrite.failAt = 5;
        CHECK(!runVerified(partialWrite, live, before, prep, quiet).ok && partialWrite.writes.size() == 5);
        auto deploy = prep;
        deploy.action = Action::Deploy;
        CHECK(!plan(before, deploy).valid());
        for (const auto &ap : before.aps)
            if (ap.group == source && eligible(ap, source)) {
                deploy.selected << ap.name;
                if (deploy.selected.size() == (source == officeGroup ? 1 : 2))
                    break;
            }
        auto full = plan(before, deploy);
        CHECK(full.valid() && full.steps.size() == 2 && full.steps.first().action == Action::Prepare &&
              full.steps.first().selected.isEmpty() && full.steps.last().action == Action::Move);
        CHECK(full.operations.contains("Each checked AP reboots and temporarily loses service.") &&
              full.operations.contains("New profile  New Customer") &&
              full.operations.contains("Keep  ap-system-profile \"Lab System\""));
        CHECK(commands(before, deploy, full).isEmpty());
        MockShell cancelled{{before}};
        CHECK(!runVerified(cancelled, live, before, deploy, quiet).ok && cancelled.writes.isEmpty());
        deploy.rebootConfirmed = true;
        auto stopped = before;
        stopped.aps[deploy.selected.last()].up = false;
        MockShell offline{{stopped}};
        CHECK(!runVerified(offline, live, before, deploy, quiet).ok && offline.writes.isEmpty());
        auto wrong = after;
        wrong.groups[combined.group].wlans.remove("New Customer");
        MockShell incomplete{{before, wrong}};
        CHECK(!runVerified(incomplete, live, before, deploy, quiet).ok &&
              incomplete.writes.filter("ap-regroup").isEmpty());
        auto drift = after;
        drift.aps[deploy.selected.first()].up = false;
        MockShell gone{{before, after, drift}};
        CHECK(!runVerified(gone, live, before, deploy, quiet).ok &&
              gone.writes.filter("ap-regroup").isEmpty());
        MockShell order{{before, after}};
        auto current = after;
        for (const auto &ap : deploy.selected) {
            order.reads << current;
            current.aps[ap].group = combined.group;
            order.reads << current << current << current;
        }
        auto complete = runVerified(order, live, before, deploy, quiet);
        CHECK(complete.ok && unchanged(complete.inventory, current) && order.reads.isEmpty());
        CHECK(order.writes.count("write memory") == 1 &&
              order.writes.filter("ap-regroup").size() == deploy.selected.size());
        CHECK(order.writes.indexOf("write memory") <
              order.writes.indexOf("ap-regroup ap-name " + deploy.selected.first() + " " + combined.group));
        auto simulation = before;
        simulate(simulation, deploy, full);
        CHECK(unchanged(simulation, current) && !plan(current, deploy).valid());
        deploy.selected << deploy.selected.first();
        CHECK(!plan(before, deploy).valid());
        if (source == officeGroup) {
            deploy.selected = {"LAB-OFFICE-01", "LAB-OFFICE-02"};
            CHECK(!plan(before, deploy).valid());
            prep.action = Action::Move;
            prep.selected = {"LAB-OFFICE-01", "LAB-OFFICE-02"};
            CHECK(!plan(after, prep).valid());
            prep.selected = {"LAB-OFFICE-03"};
            CHECK(!plan(after, prep).valid());
            prep.selected = {"LAB-RM0601A"};
            CHECK(!plan(after, prep).valid());
            prep.selected = {"LAB-OFFICE-01"};
            auto change = plan(after, prep);
            CHECK(change.valid());
            simulate(after, prep, change);
            prep.selected = {"LAB-OFFICE-02"};
            CHECK(!plan(after, prep).valid());
            prep.selected = {"LAB-OFFICE-01"};
            prep.action = Action::Restore;
            prep.source = combined.group;
            auto undo = plan(after, prep);
            CHECK(undo.valid() && undo.original == officeGroup);
            simulate(after, prep, undo);
            CHECK(after.aps["LAB-OFFICE-01"].group == officeGroup);
        }
    }
    auto noOffice = sample();
    noOffice.groups.remove(officeGroup);
    CHECK(!plan(noOffice, seed).valid() && parse(inventory(noOffice), fixture(noOffice)).ready());
    ACS_Wynn_Builder w;
    w.show();
    app.processEvents();
    auto *site = w.findChild<QTabWidget *>("siteTabs");
    auto *button = w.findChild<QPushButton *>("roomWifiButton");
    CHECK(site && button && !button->isVisible());
    site->setCurrentIndex(WynnTowers);
    CHECK(button->isVisible());
    bool loginFirst = false;
    QTimer::singleShot(0, &w, [&] {
        if (auto *dialog = qobject_cast<QDialog *>(app.activeModalWidget())) {
            auto *user = dialog->findChild<QLineEdit *>("signInUsername");
            auto *password = dialog->findChild<QLineEdit *>("signInPassword");
            auto *cancel = dialog->findChild<QPushButton *>("cancelSignIn");
            loginFirst = user && password && cancel && user->isVisible() && password->isVisible();
            if (!loginFirst) {
                dialog->reject();
                return;
            }
            user->setText("discard");
            password->setText("fixture-only");
            cancel->click();
        }
    });
    button->click();
    CHECK(loginFirst && inventoryAttempts == 0 && site->currentIndex() == WynnTowers);
    auto *room = w.findChild<QDialog *>("roomWindow");
    CHECK(room);
    room->show();
    auto snap = [&](QString name, int width = 1100, int height = 710) {
        room->resize(width, height);
        app.processEvents();
        app.processEvents();
        room->grab().save(name + ".png");
    };
#ifdef ACS_BUNDLED_SATOSHI
    for (const char *name : {"signInUsername", "readInventory", "roomList", "roomSummary"}) {
        const auto *widget = room->findChild<QWidget *>(name);
        CHECK(widget && QFontInfo(widget->font()).family().startsWith("Satoshi"));
    }
#endif
    auto *table = w.findChild<QTreeWidget *>("roomList");
    auto *query = w.findChild<QLineEdit *>("roomSearch");
    auto *cust = w.findChild<QLineEdit *>("orderCustomer");
    auto *op = w.findChild<QButtonGroup *>("roomActionsGroup");
    auto *actions = w.findChild<QPushButton *>("quickActions");
    CHECK(op && actions && !actions->isVisible() && !w.findChild<QComboBox *>("roomAction"));
    auto availableTabs = [&] {
        QStringList names;
        for (auto *t : op->buttons())
            if (t->isVisible())
                names << t->text();
        return names;
    };
    auto tab = [&](Action action) {
        return op->button(int(action));
    };
    auto keyEvent = [](QWidget *widget, Qt::Key key, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
        QKeyEvent press(QEvent::KeyPress, key, modifiers);
        QApplication::sendEvent(widget, &press);
        QKeyEvent release(QEvent::KeyRelease, key, modifiers);
        QApplication::sendEvent(widget, &release);
    };
    auto *review = w.findChild<QPushButton *>("reviewOrder");
    auto *groups = w.findChild<QComboBox *>("roomGroup");
    auto *read = w.findChild<QPushButton *>("readInventory");
    CHECK(read && read->isVisible() && table && table->topLevelItemCount() == 0);
    CHECK(!review->isEnabled() && !w.findChild<QPushButton *>("officeButton"));
    CHECK(!room->windowTitle().contains("Testing"));
    auto *user = w.findChild<QLineEdit *>("signInUsername");
    auto *password = w.findChild<QLineEdit *>("signInPassword");
    CHECK(user && password && user->text().isEmpty() && password->text().isEmpty());
    CHECK(password->echoMode() == QLineEdit::Password && !read->isEnabled() && read->text() == "Sign in");
    auto *signInError = room->findChild<QLabel *>("signInError");
    auto *roomHeader = room->findChild<QWidget *>("roomHeader");
    CHECK(signInError && roomHeader && !signInError->isVisible() && !roomHeader->isVisible());
    snap("signin", 438, 296);
    CHECK(checkWorkspace(*room, "Wynn Towers", true));
    CHECK(user->width() >= 300 && room->focusWidget() == user);
    user->setText("   ");
    password->setText("fixture-only");
    CHECK(!read->isEnabled());
    user->setText(" operator ");
    CHECK(read->isEnabled());
    password->returnPressed();
    CHECK(inventoryAttempts == 1 && password->text().isEmpty() && !read->isEnabled());
    CHECK(user->text().trimmed() == "operator" && !review->isEnabled() && !table->isVisible());
    CHECK(signInError->isVisible() && !signInError->text().isEmpty());
    snap("signinError", 438, 296);
    password->setText("fixture-only");
    read->click();
    app.processEvents();
    CHECK(roomHeader->isVisible() && !signInError->isVisible());
    CHECK(!actions->isVisible() && availableTabs().isEmpty());
    auto palette = [&](const QString &term, Qt::Key key, int expected, bool shortcut = false) {
        bool ok = false;
        if (shortcut) {
            // Deliver the focus return from the previous modal before sending another shortcut.
            room->activateWindow();
            query->setFocus();
            app.processEvents();
            if (app.focusWidget() != query)
                return false;
        }
        QObject lifetime;
        QTimer::singleShot(0, &lifetime, [&] {
            auto *dlg = qobject_cast<QDialog *>(app.activeModalWidget());
            if (!dlg || dlg->objectName() != "roomActionPicker")
                return;
            auto *input = dlg->findChild<QLineEdit *>("actionSearch");
            if (!input) {
                dlg->reject();
                return;
            }
            const auto entries = dlg->findChildren<QPushButton *>("actionResult");
            QStringList choices;
            for (auto *item : entries)
                choices << item->text();
            ok = choices == availableTabs();
            input->setText(term);
            int shown = 0;
            for (auto *item : entries)
                if (item->isVisible())
                    ++shown;
            ok = ok && shown == expected;
            if (shortcut) {
                dlg->grab().save("actionPicker.png");
                for (auto *entry : entries)
                    ok = ok && (entry->isChecked() == (entry->text() == op->checkedButton()->text()));
            }
            if (!shown) {
                keyEvent(input, Qt::Key_Return);
                ok = ok && dlg->isVisible();
            }
            if (key == Qt::Key_Down || key == Qt::Key_Up) {
                keyEvent(input, key);
                keyEvent(input, Qt::Key_Return);
            } else
                keyEvent(input, key);
            if (dlg->isVisible()) {
                ok = false;
                dlg->reject();
            }
        });
        if (shortcut) {
            keyEvent(query, Qt::Key_K, Qt::ControlModifier);
        } else
            actions->click();
        return ok;
    };
    CHECK(inventoryAttempts == 2 && user->text().isEmpty() && password->text().isEmpty() &&
          !user->isVisible());
    CHECK(table->isVisible() && table->topLevelItemCount() == 0 && query->text().isEmpty());
    auto find = [&](QString rooms) {
        query->setText(rooms);
        query->returnPressed();
        app.processEvents();
    };
    query->clear();
    groups->setCurrentIndex(groups->findData(sources().key("WC")));
    CHECK(!(table->topLevelItem(0)->flags() & Qt::ItemIsUserCheckable));
    query->setText("601");
    app.processEvents();
    CHECK(table->topLevelItemCount() == 4 && groups->currentIndex() == 0 && !review->isEnabled());
    for (int i = 0; i < 4; ++i) {
        auto *row = table->topLevelItem(i);
        CHECK(row->text(0) == (i < 2 ? "601" : "60601") && row->checkState(0) != Qt::Checked);
    }
    snap("partialRoom", 860, 560);
    groups->setCurrentIndex(groups->findData(sources().key("WC")));
    CHECK(query->text() == "601" && table->topLevelItemCount() == 4);
    query->setText("602");
    CHECK(table->topLevelItemCount() == 2 && groups->currentIndex() == 0 && !review->isEnabled());
    CHECK(table->topLevelItem(1)->text(0) == "60602");
    find("99999");
    CHECK(!table->topLevelItemCount() && !review->isEnabled());
    find("601,602");
    CHECK(table->topLevelItemCount() == 3 && groups->currentData().toString() == sources().key("WC"));
    find("205");
    CHECK(groups->currentIndex() == 0 && !review->isEnabled());
    find("60601");
    CHECK(table->topLevelItemCount() == 2 && !(table->topLevelItem(0)->flags() & Qt::ItemIsUserCheckable));
    CHECK(availableTabs().size() == 2 && op->checkedId() == int(Action::Add));
    CHECK(availableTabs().first() == "Add WLAN to Group" && availableTabs().last() == "Remove");
    CHECK(palette("Provision", Qt::Key_Escape, 0) && op->checkedId() == int(Action::Add));
    CHECK(palette("Add WLAN to Group", Qt::Key_Return, 1) && op->checkedId() == int(Action::Add));
    CHECK(!tab(Action::Deploy)->isVisible());
    snap("digi", 860, 560);
    find("601-603");
    cust->setText("Summit");
    CHECK(!review->isEnabled() && table->topLevelItemCount() == 4);
    auto apply = [&](bool accept) {
        bool opened = false;
        QTimer::singleShot(0, &w, [&] {
            auto dialog = qobject_cast<QDialog *>(app.activeModalWidget());
            if (!dialog)
                return;
            auto *button = dialog->findChild<QPushButton *>("confirmOrder");
            if (auto *b = dialog->findChild<QCheckBox *>("verifyOrder")) {
                if (!button || button->isEnabled()) {
                    dialog->reject();
                    return;
                }
                auto *box = dialog->findChild<QDialogButtonBox *>();
                if (!box || !box->button(QDialogButtonBox::Cancel)->isDefault()) {
                    dialog->reject();
                    return;
                }
                b->setChecked(true);
                if (auto *owner = dialog->findChild<QCheckBox *>("confirmOwnership")) {
                    if (button->isEnabled()) {
                        dialog->reject();
                        return;
                    }
                    owner->setChecked(true);
                    dialog->grab().save("cleanup.png");
                } else
                    dialog->grab().save("confirm.png");
            }
            if (button && button->text() == "Create and reboot")
                dialog->grab().save("combined.png");
            opened = button && button->isEnabled();
            if (accept && opened)
                button->click();
            else
                dialog->reject();
        });
        review->click();
        app.processEvents();
        return opened;
    };
    CHECK(availableTabs().size() == 1 && op->checkedId() == int(Action::Deploy));
    CHECK(availableTabs().first() == "Provision");
    CHECK(palette("move", Qt::Key_Return, 1) && cust->text() == "Summit");
    query->setText("601");
    CHECK(groups->currentIndex() == 0 && !review->isEnabled());
    groups->setCurrentIndex(groups->findData(sources().key("WC")));
    cust->setText("Summit");
    w.findChild<QPushButton *>("roomSelectAll")->click();
    for (int i = 0; i < 4; ++i)
        CHECK((table->topLevelItem(i)->checkState(0) == Qt::Checked) == (i < 2));
    query->setText("601-603");
    CHECK(!review->isEnabled() && table->topLevelItemCount() == 4);
    for (int i = 0; i < 4; ++i)
        CHECK(table->topLevelItem(i)->checkState(0) != Qt::Checked);
    table->topLevelItem(0)->setCheckState(0, Qt::Checked);
    table->topLevelItem(1)->setCheckState(0, Qt::Checked);
    auto *all = w.findChild<QPushButton *>("roomSelectAll");
    CHECK(all && all->text() == "Select all");
    all->click();
    CHECK(table->topLevelItem(2)->checkState(0) == Qt::Checked &&
          table->topLevelItem(3)->checkState(0) != Qt::Checked);
    table->topLevelItem(2)->setCheckState(0, Qt::Unchecked);
    w.findChild<QLineEdit *>("orderSSID")->setText("Summit Guest");
    w.findChild<QLineEdit *>("orderVlan")->setText("205");
    w.findChild<QLineEdit *>("orderKey")->setText("sampleOnly");
    snap("order");
    CHECK(checkWorkspace(*room, "Wynn Towers"));
    snap("small", 860, 560);
    CHECK(checkWorkspace(*room, "Wynn Towers"));
    CHECK(tab(Action::Deploy)->width() >
          tab(Action::Deploy)->fontMetrics().horizontalAdvance("Provision") + 18);
    snap("move");
    CHECK(apply(false) && groups->currentData().toString() == sources().key("WC") &&
          groups->findData("ACS_Summit_WC") == -1);
    CHECK(apply(true) && groups->currentData().toString() == "ACS_Summit_WC");
    CHECK(w.findChild<QLabel *>("roomAssignment")->text().contains("Original (observed)"));
    CHECK(table->topLevelItem(0)->text(2) == "ACS_Summit_WC");
    bool listed = false;
    QTimer::singleShot(0, &w, [&] {
        auto *dialog = qobject_cast<QDialog *>(app.activeModalWidget());
        if (!dialog)
            return;
        auto *list = dialog->findChild<QTreeWidget *>("orderList");
        listed = list && list->topLevelItemCount() == 1 && list->topLevelItem(0)->text(3) == "Summit Guest";
        dialog->grab().save("manage.png");
        dialog->reject();
    });
    w.findChild<QPushButton *>("manageOrders")->click();
    CHECK(listed);
    CHECK(availableTabs().size() == 2 && availableTabs().first() == "Add WLAN to Group" &&
          availableTabs().last() == "Remove");
    CHECK(palette("Add WLAN to Group", Qt::Key_Return, 1) && op->checkedId() == int(Action::Add));
    CHECK(palette("restore", Qt::Key_Return, 1) && op->checkedId() == int(Action::Cleanup));
    auto *restoreChoice = w.findChild<QRadioButton *>("returnAPs");
    auto *detachChoice = w.findChild<QRadioButton *>("detachWlan");
    auto *closeChoice = w.findChild<QRadioButton *>("closeOrder");
    CHECK(restoreChoice && detachChoice && closeChoice);
    tab(Action::Cleanup)->click();
    CHECK(!review->isEnabled() && !closeChoice->isChecked() && !restoreChoice->isChecked() &&
          !detachChoice->isChecked());
    closeChoice->click();
    CHECK(!review->isEnabled()); // The result is filtered by a room search.
    CHECK(restoreChoice->isVisible());
    restoreChoice->click();
    table->topLevelItem(0)->setCheckState(0, Qt::Checked);
    table->topLevelItem(1)->setCheckState(0, Qt::Checked);
    snap("restore");
    CHECK(apply(true));
    groups->setCurrentIndex(groups->findData("ACS_Summit_WC"));
    CHECK(!review->isEnabled()); // The restored rooms no longer belong to this group.
    query->clear();
    groups->setCurrentIndex(groups->findData("ACS_Summit_WC"));
    tab(Action::Cleanup)->click();
    detachChoice->click();
    auto *profiles = w.findChild<QComboBox *>("roomProfiles");
    CHECK(profiles && profiles->count() == 2);
    profiles->setCurrentIndex(1);
    CHECK(apply(true));
    tab(Action::Cleanup)->click();
    CHECK(!review->isEnabled() && !closeChoice->isChecked());
    closeChoice->click();
    CHECK(apply(true) && groups->findData("ACS_Summit_WC") == -1);
    CHECK(!w.findChild<QPushButton *>("officeButton"));
    const int officeIndex = groups->findText("ACS_Office", Qt::MatchExactly);
    CHECK(officeIndex > 0 && groups->itemData(officeIndex) == officeGroup);
    find("601-603");
    CHECK(query->text() == "601-603" && groups->currentData().toString() == sources().key("WC"));
    groups->setCurrentIndex(officeIndex);
    groups->activated(officeIndex);
    CHECK(query->text().isEmpty());
    for (int i = 0; i < table->topLevelItemCount(); ++i)
        CHECK(table->topLevelItem(i)->text(2) == officeGroup &&
              table->topLevelItem(i)->checkState(0) != Qt::Checked);
    CHECK(groups->currentData().toString() == officeGroup && table->topLevelItemCount() == 3);
    CHECK(op->checkedId() == int(Action::OfficeAdd) && !cust->isVisible());
    room->activateWindow();
    app.processEvents();
    CHECK(palette("", Qt::Key_Down, 3, true) && op->checkedId() == int(Action::Deploy));
    CHECK(palette("", Qt::Key_Return, 3, true) && op->checkedId() == int(Action::Deploy));
    CHECK(palette("", Qt::Key_3, 3) && op->checkedId() == int(Action::DirectDetach));
    CHECK(!review->isEnabled() && !closeChoice->isVisible());
    CHECK(palette("", Qt::Key_1, 3) && op->checkedId() == int(Action::OfficeAdd));
    CHECK(palette("provision", Qt::Key_Return, 1) && op->checkedId() == int(Action::Deploy));
    CHECK(palette("", Qt::Key_Up, 3) && op->checkedId() == int(Action::OfficeAdd));
    auto enter = [&](QString ssid) {
        w.findChild<QLineEdit *>("orderSSID")->setText(ssid);
        w.findChild<QLineEdit *>("orderVlan")->setText("205");
        w.findChild<QLineEdit *>("orderKey")->setText("sampleOnly");
    };
    CHECK(palette("Add WLAN to Group", Qt::Key_Return, 1) && op->checkedId() == int(Action::OfficeAdd));
    enter("Office First");
    snap("office");
    CHECK(palette("create", Qt::Key_Escape, 1) && op->checkedId() == int(Action::OfficeAdd));
    CHECK(w.findChild<QLineEdit *>("orderSSID")->text() == "Office First" &&
          w.findChild<QLineEdit *>("orderKey")->text() == "sampleOnly");
    CHECK(apply(true) && groups->currentData().toString() == officeGroup);
    enter("Office Second");
    CHECK(apply(true));
    CHECK(availableTabs() == QStringList({"Add WLAN to Group", "Provision", "Remove"}));
    tab(Action::DirectDetach)->click();
    auto *typed = w.findChild<QLineEdit *>("detachName");
    CHECK(typed && typed->isVisible() && !review->isEnabled() && !closeChoice->isVisible());
    typed->setText("Office Second");
    CHECK(apply(false));
    CHECK(apply(true));
    CHECK(groups->currentData().toString() == officeGroup && table->topLevelItemCount() == 3);
    tab(Action::Deploy)->click();
    CHECK(cust->isVisible());
    cust->setText("Summit");
    enter("Summit Guest 2");
    snap("officeOrder");
    snap("officeSmall", 860, 560);
    CHECK(checkWorkspace(*room, "Wynn Towers"));
    CHECK(tab(Action::OfficeAdd)->width() >= tab(Action::OfficeAdd)->sizeHint().width());
    CHECK(!tab(Action::Move));
    CHECK(!all->isVisible() && !review->isEnabled());
    table->topLevelItem(0)->setCheckState(0, Qt::Checked);
    table->topLevelItem(1)->setCheckState(0, Qt::Checked);
    CHECK(table->topLevelItem(0)->checkState(0) != Qt::Checked && review->isEnabled());
    snap("officeMove");
    CHECK(apply(false) && groups->findData("ACS_Summit_OF") == -1);
    CHECK(apply(true) && groups->currentData().toString() == "ACS_Summit_OF");
    CHECK(table->topLevelItemCount() == 1 && table->topLevelItem(0)->text(1) == "LAB-OFFICE-02");
    tab(Action::Cleanup)->click();
    CHECK(restoreChoice->isVisible());
    restoreChoice->click();
    table->topLevelItem(0)->setCheckState(0, Qt::Checked);
    CHECK(apply(true) && groups->currentData().toString() == officeGroup);
    tab(Action::Deploy)->click();
    cust->setText("Summit");
    auto *reuse = w.findChild<QCheckBox *>("useExistingOrder");
    CHECK(reuse && reuse->isVisible() && !reuse->isChecked());
    table->topLevelItem(1)->setCheckState(0, Qt::Checked);
    CHECK(!review->isEnabled());
    reuse->click();
    CHECK(apply(true));
    tab(Action::Cleanup)->click();
    CHECK(!review->isEnabled() && !closeChoice->isChecked() && !restoreChoice->isChecked() &&
          !detachChoice->isChecked());
    snap("removeChoice");
    closeChoice->click();
    snap("cleanupPanel");
    CHECK(apply(false) && groups->findData("ACS_Summit_OF") >= 0);
    CHECK(table->topLevelItemCount() == 1 && table->topLevelItem(0)->text(2) == "ACS_Summit_OF");
    CHECK(apply(true) && groups->currentData().toString() == officeGroup &&
          groups->findData("ACS_Summit_OF") == -1);
    CHECK(table->topLevelItemCount() == 3);
    room->reject();
    site->setCurrentIndex(WynnEncore);
    CHECK(!button->isVisible());
    printf("PASS %d Towers room, inventory, verification, reboot and UI checks.\n", checks);
    return 0;
}
