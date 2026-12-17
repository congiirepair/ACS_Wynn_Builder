#pragma once
#include <QByteArray>
#include <QMap>
#include <QSet>
#include <QStringList>
#include <functional>

namespace Rooms {
struct AP {
    QString name, group, room;
    bool up = false;
};

struct Group {
    QSet<QString> wlans;
    QStringList settings;
    bool operator==(const Group &other) const {
        return wlans == other.wlans && settings == other.settings;
    }
};

struct Snapshot {
    QMap<QString, AP> aps;
    QMap<QString, Group> groups;
    QMap<QString, QString> ssids; // SSID profile -> broadcast name
    QMap<QString, QSet<QString>> definitions, links;
    QSet<QString> outsideReferences;
    QString error;
    bool ready() const {
        return error.isEmpty() && !aps.isEmpty() && !groups.isEmpty();
    }
};

inline const QString officeGroup = QStringLiteral("ACS_Office");
enum class Action {
    Create,
    Add,
    Move,
    Restore,
    Remove,
    Delete,
    Link,
    OfficeAdd,
    Prepare,
    Cleanup,
    Deploy,
    DirectDetach,
    Choose
};
struct Request {
    Action action = Action::Create;
    QString source, customer, ssid, vlan, role, security, key, profile;
    QStringList selected;
    bool hidden = false;
    bool cleanupConfirmed = false;
    bool rebootConfirmed = false;
    bool ownershipConfirmed = false;
};

struct Plan {
    QString error, group, original, profile, summary;
    QStringList operations; // Non-executable, safe for review. Never include the key.
    // Compound changes run as independently verified steps in review order.
    QList<Request> steps;
    bool valid() const {
        return error.isEmpty() && !operations.isEmpty();
    }
};

const QMap<QString, QString> &sources();
const QStringList &roles();
QString roomNumber(QString name);
QStringList roomsIn(const QString &query, QString &error);

// A single number is a lookup. Explicit lists and ranges are exact room sets.
struct RoomFilter {
    QString digits;
    QStringList exact;
    bool isEmpty() const {
        return digits.isEmpty() && exact.isEmpty();
    }
    bool matches(const AP &ap) const {
        return digits.isEmpty() ? exact.contains(ap.room)
                                : ap.room.contains(digits) || ap.name.contains(digits);
    }
};
RoomFilter roomFilter(const QString &query, QString &error);
bool eligible(const AP &ap, const QString &source);
bool digi(const QString &group);
QString original(const QString &group);
QString customerFor(const QString &group);
QString destination(const Request &r);
bool completeProfile(const Snapshot &s, const QString &profile);
QString ownerOf(const Snapshot &s, const QString &group, const QString &profile);
Snapshot parseDatabase(const QString &database);
Snapshot parse(const QString &database, const QString &config);
Plan plan(const Snapshot &s, const Request &r);
bool unchanged(const Snapshot &a, const Snapshot &b);
QStringList commands(const Snapshot &s, const Request &r, const Plan &p);
void eraseProfiles(Snapshot &s, const QString &profile);
void simulate(Snapshot &s, const Request &r, const Plan &p);

// Streaming projection of the effective configuration. Only named
// relationships belong in a snapshot, never the complete SSH transcript.
struct InventoryFilter {
    QString filtered;
    QByteArray pending;
    bool inGroup = false;
    bool consume(const QByteArray &part);
};

struct RoomPrompt {
    QString node;
    bool pending = false;
};
RoomPrompt roomPrompt(const QString &tail, bool opening);

// Only non-sensitive labels, byte counts and elapsed time reach the UI.
struct ControllerReply {
    explicit ControllerReply(const QString &command);
    bool append(const QByteArray &part, qint64 elapsed);
    bool complete(const QString &node, bool localEdit, qint64 elapsed);
    QString status(qint64 elapsed) const;
    bool opening = false, config = false, database = false;
    QString stage, error;
    QByteArray output;
    InventoryFilter filter;
    qint64 received = 0, lastData = 0;
};

struct Result {
    Snapshot inventory;
    QString message;
    bool ok = false;
};
struct Session {
    QString host, node, username, password;
    bool canDeploy() const;
};
using Report = std::function<void(QString)>;
Result refresh(const Session &session, Report progress = {});
Result execute(const Session &session, const Snapshot &reviewed, const Request &request, Report progress);
}
