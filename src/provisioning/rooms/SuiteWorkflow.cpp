#include <QRegularExpression>
#include "SuiteWorkflow.h"
#include "controllers/WlanConfig.h"
#include <algorithm>

namespace Rooms {
const QMap<QString, QString> &sources() {
    static const QMap<QString, QString> data{
        {"Wynn-Catwalk-Wireless", "WC"},   {"Wynn-Roof-Wireless-30Up", "WR"},
        {"Encore-Catwalk-Wireless", "EC"}, {"Encore-Roof-Wireless-30Up", "ER"},
        {"Fairway-Villa-Wireless", "FV"},  {officeGroup, "OF"}};
    return data;
}

const QStringList &roles() {
    static const QStringList choices{"10Mbps-Per-User", "25Mbps-Per-User", "50Mbps-Per-User",
                                     "100Mbps-Per-User"};
    return choices;
}

static bool safeName(const QString &s) {
    static const QRegularExpression rx(R"(^[A-Za-z0-9_.][A-Za-z0-9_. -]{0,95}\z)");
    return rx.match(s).hasMatch() && s.trimmed() == s;
}

static bool customerValid(const QString &s) {
    static const QRegularExpression rx(R"(^[A-Za-z0-9][A-Za-z0-9-]{0,15}\z)");
    return rx.match(s).hasMatch();
}

bool digi(const QString &group) {
    return group.contains("DigiValet", Qt::CaseInsensitive);
}

QString customerFor(const QString &group) {
    const QString id = group.section('_', 1, 1);
    return group.startsWith("ACS_") && group.count('_') == 2 && customerValid(id) &&
                   sources().values().contains(group.section('_', 2)) && !digi(group)
               ? id
               : QString();
}

QString original(const QString &group) {
    return customerFor(group).isEmpty() ? QString() : sources().key(group.section('_', 2));
}

QString destination(const Request &r) {
    if (r.action == Action::DirectDetach)
        return (r.source == officeGroup || digi(r.source)) ? r.source : QString();
    if (r.action == Action::OfficeAdd)
        return r.source == officeGroup ? officeGroup : QString();
    if (r.action == Action::Choose)
        return {};
    if (digi(r.source) || !original(r.source).isEmpty())
        return r.source;
    if (!sources().contains(r.source) || !customerValid(r.customer))
        return {};
    const auto name = "ACS_" + r.customer + "_" + sources().value(r.source);
    return digi(name) ? QString() : name;
}

QString roomNumber(QString name) {
    // Keep the property prefix. Strip only leading zero padding, never the leading 6.
    static const QRegularExpression token(R"((?:^|[-_])(?:RM-?|VILLA-)([0-9]{3,5})[A-Z]?(?=$|[-_]))",
                                          QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression villa(R"(^[A-Z]{3}-(88[0-9]{2})[A-Z]?(?:-|$))",
                                          QRegularExpression::CaseInsensitiveOption);
    auto match = token.match(name);
    if (!match.hasMatch())
        match = villa.match(name);
    if (!match.hasMatch() || token.match(name, match.capturedEnd()).hasMatch())
        return {};
    return QString::number(match.captured(1).toInt());
}

QStringList roomsIn(const QString &query, QString &error) {
    error.clear();
    QStringList result;
    static const QRegularExpression token(R"(^([0-9]{3,5})(?:\s*-\s*([0-9]{3,5}))?$)");
    for (const auto &part : query.split(',')) {
        auto m = token.match(part.trimmed());
        int first = m.captured(1).toInt(), last = m.captured(2).isEmpty() ? first : m.captured(2).toInt();
        if (!m.hasMatch() || first < 100 || last < first || last - first >= 100 ||
            result.size() + last - first + 1 > 100) {
            error = "Enter up to 100 rooms, for example 601, 60601 or 601-605.";
            return {};
        }
        for (int n = first; n <= last; ++n)
            result << QString::number(n);
    }
    result.removeDuplicates();
    return result;
}

RoomFilter roomFilter(const QString &query, QString &error) {
    static const QRegularExpression number(R"(^[0-9]{3,5}$)");
    const auto text = query.trimmed();
    error.clear();
    if (text.isEmpty())
        return {};
    if (number.match(text).hasMatch())
        return {text, {}};
    return {{}, roomsIn(text, error)};
}

static const QSet<QString> kinds = {"wlan virtual-ap", "wlan ssid-profile", "wlan ht-ssid-profile",
                                    "aaa authentication dot1x", "aaa profile"};
static const QSet<QString> edges = {"aaa-profile", "ssid-profile", "ht-ssid-profile",
                                    "authentication-dot1x"};
bool completeProfile(const Snapshot &s, const QString &profile) {
    return safeName(profile) && profile.compare("default", Qt::CaseInsensitive) != 0 &&
           s.ssids.value(profile) == profile && s.definitions.value(profile) == kinds &&
           s.links.value(profile) == edges && !s.outsideReferences.contains(profile);
}

// An order suffix identifies the expected source, not proof of ownership.
// Never offer a source WLAN or an association shared with another group for removal.
QString ownerOf(const Snapshot &s, const QString &group, const QString &profile) {
    const auto owner = customerFor(group);
    if (owner.isEmpty() || !completeProfile(s, profile) || !s.groups.value(group).wlans.contains(profile) ||
        s.groups.value(original(group)).wlans.contains(profile))
        return {};
    for (auto i = s.groups.cbegin(); i != s.groups.cend(); ++i)
        if (i.key() != group && i->wlans.contains(profile))
            return {};
    return owner;
}

Snapshot parseDatabase(const QString &database) {
    Snapshot s;
    auto fail = [&](QString problem) {
        s.error = problem;
        return s;
    };
    static const QRegularExpression total(R"(^Total APs:\s*(\d+)\s*$)",
                                          QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression row(
        R"(^(\S+)\s+(.+?)\s+\S+\s+(?:[0-9a-fA-F.:]+|N/A)\s+(Up|Down)(?:\s|$))");
    int count = -1;
    QSet<QString> seen;
    for (auto line : database.split('\n')) {
        line = line.trimmed();
        const auto footer = total.match(line);
        if (footer.hasMatch()) {
            if (count != -1)
                return fail("Repeated AP database. Read inventory again.");
            count = footer.captured(1).toInt();
            continue;
        }
        const auto m = row.match(line);
        if (!m.hasMatch())
            continue;
        const auto name = m.captured(1);
        if (count >= 0 || seen.contains(name.toLower()))
            return fail("Duplicate or ambiguous AP names. Review inventory.");
        seen.insert(name.toLower());
        s.aps[name] = {name, m.captured(2), roomNumber(name), m.captured(3) == "Up"};
    }
    if (count < 1 || count != s.aps.size() || database.contains("--More--"))
        return fail(QString("Incomplete inventory. Parsed %1 APs. Check the database total and paging.")
                        .arg(s.aps.size()));

    return s;
}

Snapshot parse(const QString &database, const QString &config) {
    auto s = parseDatabase(database);
    if (!s.error.isEmpty())
        return s;
    auto fail = [&](QString problem) {
        s.error = problem;
        return s;
    };
    static const QRegularExpression block(
        R"re(^(ap-group|wlan virtual-ap|wlan ssid-profile|wlan ht-ssid-profile|aaa authentication dot1x|aaa profile)\s+"([^"]+)"$)re");
    static const QRegularExpression setting(R"re(^\s+([\w-]+)\s+"([^"]+)"\s*$)re");
    QString type, name;
    for (auto raw : config.split('\n')) {
        if (raw.trimmed().isEmpty())
            continue;
        if (!raw.at(0).isSpace()) {
            const auto m = block.match(raw.trimmed());
            type = m.captured(1);
            name = m.captured(2);
            if (type == "ap-group") {
                if (s.groups.contains(name))
                    return fail("Duplicate AP group definition.");
                s.groups.insert(name, {});
            } else if (!type.isEmpty()) {
                if (s.definitions[name].contains(type))
                    return fail("Duplicate profile definition.");
                s.definitions[name].insert(type);
            }
            continue;
        }
        auto m = setting.match(raw);
        auto key = m.captured(1), value = m.captured(2);
        if (type == "ap-group") {
            if (key == "virtual-ap")
                s.groups[name].wlans.insert(value);
            else if (raw.trimmed().startsWith("virtual-ap"))
                return fail("Unrecognized WLAN reference in AP group.");
            else
                s.groups[name].settings << raw.trimmed();
        } else if (type == "wlan ssid-profile" && key == "essid")
            s.ssids[name] = value;
        else if (edges.contains(key)) {
            bool matching =
                (type == "wlan virtual-ap" && (key == "aaa-profile" || key == "ssid-profile")) ||
                (type == "wlan ssid-profile" && key == "ht-ssid-profile") ||
                (type == "aaa profile" && key == "authentication-dot1x");
            if (matching && value == name)
                s.links[name].insert(key);
            else
                s.outsideReferences.insert(value);
        } else if (key == "virtual-ap")
            s.outsideReferences.insert(value);
    }
    if (config.contains("--More--", Qt::CaseInsensitive))
        return fail("Incomplete group inventory.");
    for (auto it = s.groups.begin(); it != s.groups.end(); ++it)
        it->settings.sort();
    for (const auto &src : sources().keys())
        if (src != officeGroup && s.groups.value(src).wlans.isEmpty())
            return fail("Missing source WLANs. Verify the Towers node and read permissions.");
    return s;
}

bool unchanged(const Snapshot &a, const Snapshot &b) {
    if (!a.ready() || !b.ready() || a.groups != b.groups || a.definitions != b.definitions ||
        a.links != b.links || a.ssids != b.ssids || a.outsideReferences != b.outsideReferences ||
        a.aps.size() != b.aps.size())
        return false;
    for (auto i = a.aps.cbegin(); i != a.aps.cend(); ++i)
        if (!b.aps.contains(i.key()) || i->group != b.aps.value(i.key()).group)
            return false;
    return true;
}

bool eligible(const AP &ap, const QString &source) {
    if (source == officeGroup)
        return ap.up && safeName(ap.name) && !ap.name.contains(' ') && !digi(ap.name);
    if (ap.room.toInt() < 100 || roomNumber(ap.name) != ap.room || !safeName(ap.name) ||
        ap.name.contains(' ') || !ap.up || ap.room.isEmpty() || digi(ap.name))
        return false;
    if (source == sources().key("FV"))
        return ap.name.contains("-VILLA-", Qt::CaseInsensitive);
    if (!ap.name.contains("-RM", Qt::CaseInsensitive) || ap.name.contains("VILLA", Qt::CaseInsensitive))
        return false;
    const bool encore = ap.room.size() == 5 && ap.room.startsWith('6');
    const int floor = (encore ? ap.room.mid(1) : ap.room).toInt() / 100;
    return floor > 0 && (encore || ap.room.size() <= 4) &&
           sources().value(source) == QString(encore ? "E" : "W") + (floor >= 30 ? "R" : "C");
}

static QStringList moveReview(const Snapshot &s, const Request &r, const QString &from, const QString &to) {
    QStringList lines = {"From\t" + from, "To\t" + to, "",
                         "Each checked AP reboots and temporarily loses service."};
    for (const auto &name : r.selected)
        lines << ((from == officeGroup || to == officeGroup ? QString()
                                                            : "Room " + s.aps.value(name).room + "    ") +
                  name + "    Online");
    return lines;
}

Plan plan(const Snapshot &s, const Request &r) {
    Plan p;
    auto fail = [&](QString reason) {
        p.error = reason;
        return p;
    };
    if (!s.ready())
        return fail("Read a complete inventory first.");
    const bool officeAdd = r.action == Action::OfficeAdd;
    if (r.action == Action::Choose)
        return fail("Choose an action first.");
    if (officeAdd && r.source != officeGroup)
        return fail("Office actions require ACS_Office as the source.");
    const bool detach = r.action == Action::DirectDetach;
    const bool direct = digi(r.source) || officeAdd || detach;
    const bool managed = !original(r.source).isEmpty();
    p.group = destination(r);
    p.original = managed ? original(r.source) : r.source;
    if (!s.groups.contains(r.source) || !safeName(r.source))
        return fail("Choose a known group.");
    if (digi(r.source) &&
        !QRegularExpression(R"(^DigiValet-Villa-RM-[0-9]{3,5}\z)").match(r.source).hasMatch())
        return fail("Unknown DigiValet room group.");
    if (!officeAdd && !detach && !customerValid(r.customer))
        return fail("Use 1–16 letters, numbers or hyphens for the customer name.");
    if (p.group.isEmpty() || (managed && customerFor(r.source) != r.customer))
        return fail("Unsupported group or customer mismatch.");
    if (digi(r.source) && !detach && r.action != Action::Add && r.action != Action::Link)
        return fail("DigiValet uses direct WLAN links only.");
    if (!direct && !sources().contains(p.original))
        return fail("Unknown original group.");
    const bool office = p.original == officeGroup;
    if (!s.groups.contains(p.original))
        return fail("Original group missing. Read the controller again.");
    if (r.action == Action::Deploy) {
        if (managed || direct || r.selected.isEmpty())
            return fail("Select online APs from one original group.");
        auto prepare = r;
        prepare.action = Action::Prepare;
        prepare.selected.clear();
        const auto setup = plan(s, prepare);
        if (!setup.valid())
            return setup;
        auto future = s;
        simulate(future, prepare, setup);
        Request move;
        move.action = Action::Move;
        move.source = r.source;
        move.customer = r.customer;
        move.selected = r.selected;
        const auto transfer = plan(future, move);
        if (!transfer.valid())
            return transfer;
        p.profile = setup.profile;
        p.summary = "Create " + p.group + " and " + r.ssid;
        p.operations = moveReview(s, move, r.source, setup.group);
        p.operations << "" << "Create group and customer WLAN" << setup.operations << ""
                     << "Verify the group and WLANs, then move the checked APs.";
        p.steps = {prepare, move};
        return p;
    }
    if (office && r.action != Action::Move && r.action != Action::Restore && !r.selected.isEmpty())
        return fail("Clear the AP selection before managing WLANs.");
    if (office && (r.action == Action::Move || r.action == Action::Restore) &&
        (r.selected.size() != 1 || (r.action == Action::Move && managed) ||
         (r.action == Action::Restore && !managed)))
        return fail("Choose one online office AP and verify its current group.");
    if (r.action == Action::Prepare) {
        if (!sources().contains(r.source))
            return fail("Choose an original group first.");
        // Validate both halves against a private snapshot before offering a single review.
        auto next = r;
        next.action = Action::Create;
        auto create = plan(s, next);
        if (!create.valid())
            return create;
        auto future = s;
        simulate(future, next, create);
        next.source = create.group;
        next.action = Action::Add;
        auto add = plan(future, next);
        if (!add.valid())
            return add;
        create.profile = add.profile;
        create.summary = "Create " + create.group + " and add " + r.ssid;
        create.operations << "" << "New customer WLAN" << add.operations;
        return create;
    }
    const auto base = s.groups.value(p.original);
    const auto target = s.groups.value(p.group);
    if (base.wlans.isEmpty() && !office)
        return fail("No source WLANs found.");
    if (!direct && (r.action == Action::Create || r.action == Action::Move || r.action == Action::Restore ||
                    r.action == Action::Delete || r.action == Action::Cleanup)) {
        for (const auto &w : base.wlans)
            if (w.trimmed().isEmpty() || w.contains(QRegularExpression(R"(["\\\x00-\x1f\x7f])")))
                return fail("The source includes an unsupported virtual AP name. Review with HN.");
        // Only replay explicitly named profile references onto a new blank group.
        static const QRegularExpression binding(R"rx(^[a-zA-Z0-9-]+-profile\s+"[^"\\\x00-\x1f]+"$)rx");
        for (const auto &setting : base.settings)
            if (!binding.match(setting).hasMatch())
                return fail(
                    "This source has settings the room tool cannot reproduce safely. Review with HN.");
    }
    if (r.action == Action::Create) {
        if (managed || s.groups.keys().contains(p.group, Qt::CaseInsensitive))
            return fail("This group already exists. Review it before adding a WLAN.");
        p.summary = "Create " + p.group;
        p.operations << "Source group  " + p.original;
        for (const auto &setting : base.settings)
            p.operations << "Keep  " + setting;
        auto list = base.wlans.values();
        list.sort();
        for (const auto &w : list)
            p.operations << "Keep WLAN  " + w;
        return p;
    }
    if (!s.groups.contains(p.group))
        return fail("Create the ACS group before adding a WLAN or moving APs.");
    const auto extra = target.wlans - base.wlans;
    if (!direct) {
        if (!target.wlans.contains(base.wlans))
            return fail("WLANs differ from the original group. Verify the source before continuing.");
        for (const auto &w : extra)
            if (ownerOf(s, p.group, w) != r.customer)
                return fail("Unverified or shared profile. No changes allowed.");
    }
    QStringList members;
    for (const auto &ap : s.aps)
        if (ap.group == p.group)
            members << ap.name;
    const bool occupied = !members.isEmpty();
    if (office && !direct && (members.size() > 1 || (r.action == Action::Move && occupied)))
        return fail("The destination group must be empty before moving one AP into it.");
    switch (r.action) {
        case Action::Choose:
        case Action::Deploy:
        case Action::Prepare:
        case Action::Create:
            return fail("Unsupported operation.");
        case Action::OfficeAdd:
        case Action::Add: {
            if (!safeName(r.ssid) || r.ssid.toUtf8().size() > 32)
                return fail(
                    "Use 1-32 characters for the SSID. Use letters, numbers, spaces, dots, underscores or hyphens.");
            if (!roles().contains(r.role) ||
                (!r.vlan.isEmpty() && (!QRegularExpression("^[1-9][0-9]{0,3}$").match(r.vlan).hasMatch() ||
                                       r.vlan.toInt() > 4094)))
                return fail("Check the user role and VLAN (1-4094 or blank).");
            if (r.security != "Open" && r.security != "Splash page" && r.security != "WPA2-PSK")
                return fail("Select a security mode.");
            if (r.security == "WPA2-PSK" &&
                (!QRegularExpression(R"(^[ -~]{8,63}\z)").match(r.key).hasMatch() || r.key.contains('"') ||
                 r.key.contains('\\')))
                return fail("Enter 8-63 printable characters without double quotes or backslashes.");
            p.profile = r.ssid;
            if (p.profile.compare("default", Qt::CaseInsensitive) == 0)
                return fail("Default is reserved.");
            if (s.definitions.keys().contains(p.profile, Qt::CaseInsensitive) ||
                s.outsideReferences.contains(p.profile))
                return fail("Profile already exists or has other references.");
            for (const auto &w : target.wlans)
                if (!w.compare(p.profile, Qt::CaseInsensitive) ||
                    !s.ssids.value(w, w).compare(r.ssid, Qt::CaseInsensitive))
                    return fail("This WLAN already exists in the group.");
            for (auto it = s.groups.cbegin(); it != s.groups.cend(); ++it)
                for (const auto &existing : it->wlans)
                    if (existing.compare(p.profile, Qt::CaseInsensitive) == 0)
                        return fail("This profile is already in use. Check the order.");
            p.summary = "Add " + r.ssid + " to " + p.group;
            p.operations << ("New profile  " + p.profile) << (r.security + "  /  " + r.role + "  /  tunnel")
                         << ("VLAN  " + (r.vlan.isEmpty() ? QString("default") : r.vlan))
                         << (r.hidden ? "Hidden SSID" : "Broadcast SSID");
            if (officeAdd) {
                p.operations
                    << ""
                    << QString("All of ACS_Office (%1 APs, including offline APs)").arg(members.size())
                    << members << "Future group members also receive this WLAN. No APs will move.";
            } else if (direct)
                p.operations << "DigiValet applies to every AP in this group. No APs will move.";
            break;
        }
        case Action::Link: {
            p.profile = r.profile;
            if (!completeProfile(s, p.profile))
                return fail("Choose an unassigned WLAN with five matching profiles.");
            for (auto it = s.groups.cbegin(); it != s.groups.cend(); ++it)
                if (it->wlans.contains(p.profile))
                    return fail("That WLAN is already attached to another group.");
            for (const auto &w : target.wlans)
                if (!s.ssids.value(w, w).compare(p.profile, Qt::CaseInsensitive))
                    return fail("This SSID already exists in the destination group.");
            p.summary = "Link " + p.profile + " to " + p.group;
            p.operations << "Use the existing WLAN and AAA profiles."
                         << "Keep every existing group association.";
            if (direct)
                p.operations << "All APs in this DigiValet group will broadcast this WLAN.";
            break;
        }
        case Action::Move:
        case Action::Restore: {
            const bool restore = r.action == Action::Restore;
            if (!restore && extra.isEmpty())
                return fail("Add a customer WLAN before moving APs.");
            if (target.settings != base.settings)
                return fail("AP settings differ. Check radio and system profiles before moving.");
            if (r.selected.isEmpty())
                return fail("Check the individual APs first.");
            const auto from = restore ? p.group : p.original, to = restore ? p.original : p.group;
            QSet<QString> seen;
            for (const auto &name : r.selected) {
                const auto ap = s.aps.value(name);
                if (!eligible(ap, p.original) || ap.group != from || seen.contains(name))
                    return fail(
                        "An AP is offline, duplicated, ambiguous or in the wrong group. Check the selection.");
                seen.insert(name);
            }
            p.summary = QString("%1 %2 %3")
                            .arg(restore ? "Restore" : "Move")
                            .arg(r.selected.size())
                            .arg(r.selected.size() == 1 ? "AP" : "APs");
            p.operations = moveReview(s, r, from, to);
            auto wlans = base.wlans.values();
            wlans.sort();
            p.operations << " " << "Original WLANs retained" << wlans;
            auto additions = extra.values();
            additions.sort();
            p.operations << "" << (restore ? "Customer WLANs left behind" : "Customer WLANs added")
                         << additions;
            break;
        }
        case Action::DirectDetach:
            if (!r.selected.isEmpty() || !completeProfile(s, r.profile) ||
                !target.wlans.contains(r.profile))
                return fail("Enter the exact ACS WLAN name. All five profiles must match.");
            for (auto it = s.groups.cbegin(); it != s.groups.cend(); ++it)
                if (it.key() != p.group && it->wlans.contains(r.profile))
                    return fail("This WLAN is shared with another group.");
            p.profile = r.profile;
            p.summary = "Detach " + r.profile + " from " + p.group;
            p.operations << ("All APs in " + p.group + " lose this WLAN, including offline APs.") << members
                         << "Keep the group and all five profiles. No APs will move.";
            break;
        case Action::Remove:
            if (ownerOf(s, p.group, r.profile) != r.customer)
                return fail("Select a verified, unshared ACS WLAN for this customer.");
            if (!direct && occupied && extra.size() == 1)
                return fail("Restore all APs before removing the last customer WLAN.");
            p.profile = r.profile;
            p.summary = "Detach " + s.ssids.value(r.profile) + " from " + p.group;
            p.operations << "Keep all five profiles on the controller."
                         << "Keep hotel services and the AP group.";
            break;
        case Action::Cleanup: {
            if (!managed || !r.selected.isEmpty() || target.settings != base.settings)
                return fail("Choose the complete ACS group and verify its source settings.");
            // Preflight the entire order before rebooting the first AP. The same
            // individual actions are checked again against live inventory at each step.
            auto next = s;
            auto append = [&](Action action, const QString &profile = QString()) {
                Request step;
                step.action = action;
                step.source = p.group;
                step.customer = r.customer;
                step.profile = profile;
                if (action == Action::Restore)
                    step.selected = members;
                const auto part = plan(next, step);
                if (!part.valid()) {
                    p.error = part.error;
                    return false;
                }
                p.steps.append(step);
                simulate(next, step, part);
                return true;
            };
            p.summary = "Clean up " + p.group;
            p.operations << "Group\t" + p.group
                         << "Return to\t" + sources().value(p.original) + "   " + p.original << "";
            if (occupied) {
                if (!append(Action::Restore))
                    return p;
                p.operations << "Each listed AP reboots and temporarily loses service." << members;
            } else {
                p.operations << "No APs assigned. No reboots.";
            }
            auto customerWlans = extra.values();
            customerWlans.sort();
            if (!customerWlans.isEmpty()) {
                p.operations << "" << "Delete customer WLANs and all five profiles per WLAN"
                             << customerWlans;
                for (const auto &w : customerWlans)
                    if (!append(Action::Remove, w))
                        return p;
            }
            if (!append(Action::Delete))
                return p;
            p.operations << "" << "Delete empty group   " + p.group;
            return p;
        }
        case Action::Delete:
            if (!managed || occupied || !extra.isEmpty() || target.settings != base.settings)
                return fail("Restore all APs and remove customer WLANs first. Check for other settings.");
            p.summary = "Remove empty group " + p.group;
            p.operations << "No APs assigned. No hotel profiles will be deleted.";
            break;
    }
    return p;
}

QStringList commands(const Snapshot &s, const Request &r, const Plan &p) {
    if (!p.valid() || r.action == Action::Cleanup || r.action == Action::Deploy)
        return {};
    QStringList lines;
    if (r.action == Action::Move || r.action == Action::Restore) {
        for (const auto &name : r.selected)
            lines << "ap-regroup ap-name " + name + " " + (r.action == Action::Move ? p.group : p.original);
        return lines;
    }
    if (r.action == Action::Add || r.action == Action::OfficeAdd || r.action == Action::Prepare) {
        ApGroupData data;
        data.towers = {"room-preview", "/md/WYNN-ENCORE", "50Mbps-Per-User", "tunnel"};
        data.towersCategories.append({"Direct", QStringList{p.group}});
        const auto result =
            buildArubaConfig(r.ssid, r.vlan, r.security == "WPA2-PSK" ? "WPA2-PSK" : "Open", r.key, r.role,
                             r.hidden, r.security == "Splash page", WynnTowers, {p.group}, data, p.profile);
        if (result.startsWith("! ERROR"))
            return {};
        if (result.count("\nconfigure terminal\n") != 1 || !result.endsWith("\nend\nwrite memory"))
            return {};
        for (auto line : result.section("configure terminal\n", 1).split('\n')) {
            if (line.trimmed() == "!")
                line = "exit";
            lines << line.trimmed();
        }
        if (r.action == Action::Prepare) {
            // Add the source references inside the new group block only.
            int at = lines.indexOf("ap-group \"" + p.group + "\"");
            if (at < 0 || !sources().contains(p.original) || s.groups.contains(p.group) ||
                p.group != destination(r))
                return {};
            auto originalGroup = s.groups.value(p.original);
            for (const auto &setting : originalGroup.settings)
                lines.insert(++at, setting);
            auto list = originalGroup.wlans.values();
            list.sort();
            for (const auto &name : list)
                lines.insert(++at, "virtual-ap \"" + name + "\"");
        }
        lines.prepend("configure terminal");
        return lines;
    }
    auto quote = [](QString x) {
        return "\"" + x + "\"";
    };
    lines << "configure terminal";
    if (r.action == Action::Create) {
        lines << "ap-group " + quote(p.group);
        lines << s.groups.value(p.original).settings;
        auto list = s.groups.value(p.original).wlans.values();
        list.sort();
        for (const auto &v : list)
            lines << "virtual-ap " + quote(v);
        lines << "exit";
    } else if (r.action == Action::Remove || r.action == Action::DirectDetach || r.action == Action::Link) {
        lines << "ap-group " + quote(p.group)
              << (r.action == Action::Link ? "virtual-ap " : "no virtual-ap ") + quote(p.profile) << "exit";
    } else if (r.action == Action::Delete)
        lines << "no ap-group " + quote(p.group);
    lines << "end" << "write memory";
    return lines;
}

void eraseProfiles(Snapshot &s, const QString &profile) {
    s.definitions.remove(profile);
    s.links.remove(profile);
    s.ssids.remove(profile);
}

void simulate(Snapshot &s, const Request &r, const Plan &p) {
    if (!p.valid())
        return;
    switch (r.action) {
        case Action::Create:
            s.groups[p.group] = s.groups.value(p.original);
            break;
        case Action::Link:
            s.groups[p.group].wlans.insert(p.profile);
            break;
        case Action::Choose:
            return;
        case Action::Prepare:
            s.groups[p.group] = s.groups.value(p.original);
            [[fallthrough]];
        case Action::OfficeAdd:
        case Action::Add:
            s.groups[p.group].wlans.insert(p.profile);
            s.ssids[p.profile] = r.ssid;
            s.links[p.profile] = edges;
            s.definitions[p.profile] = kinds;
            break;
        case Action::Restore:
        case Action::Move:
            for (const auto &n : r.selected)
                s.aps[n].group = r.action == Action::Move ? p.group : p.original;
            break;
        case Action::DirectDetach:
        case Action::Remove:
            s.groups[p.group].wlans.remove(p.profile);
            break;
        case Action::Deploy:
        case Action::Cleanup:
            for (const auto &step : p.steps) {
                const auto part = plan(s, step);
                simulate(s, step, part);
                if (step.action == Action::Remove)
                    eraseProfiles(s, step.profile);
            }
            break;
        case Action::Delete:
            s.groups.remove(p.group);
            break;
    }
}
}
