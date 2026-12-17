#pragma once
#include <QMap>
#include <QStringList>
#include <functional>

class QWidget;

namespace Statistics {
struct Network {
    int clients = 0;
    int aps = -1;
    QStringList wlanIds;
};
struct Snapshot {
    int online = -1, offline = -1, clients = -1, wlans = -1;
    QMap<QString, Network> networks;
    QString error;
    bool hasAPs() const {
        return online >= 0 && offline >= 0;
    }
    bool hasNetworks() const {
        return clients >= 0 && wlans >= 0;
    }
    bool complete() const {
        return error.isEmpty() && hasAPs() && hasNetworks();
    }
    bool usable() const {
        return error.isEmpty() && (hasAPs() || hasNetworks());
    }
    double share(int count) const {
        return clients > 0 ? 100.0 * count / clients : 0.0;
    }
};
struct Target {
    QString name, ip;
    bool cisco = false;
    QString nodeCommand;
    bool stations = false;
    QString suggestedUser, activeUser;
    QString nodePath() const {
        return nodeCommand.section(' ', 1);
    }
};
QStringList commands(const Target &target);
int databaseTotal(const QString &reply);
Snapshot parse(bool cisco, const QStringList &responses);
enum class SignIn { Password, ActiveDeployment, Refresh };
using Reader = std::function<Snapshot(const Target &, const QString &, const QString &, SignIn)>;
using Trust = std::function<bool(QWidget *, const Target &, const QString &, QString *)>;
void show(QWidget *parent, const QList<Target> &targets, int initial, Trust trust, Reader read,
          std::function<void()> disconnectStations = {});
}
