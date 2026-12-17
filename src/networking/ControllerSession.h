#pragma once
#include "networking/DeploymentOptions.h"
#include "statistics/ControllerStatistics.h"
#include <QThread>
#include <libssh/libssh.h>

class SshWorker : public QThread {
    Q_OBJECT
public:
    SshWorker(QString ip, QString user, QString pass, QString script, DeploymentOptions options = {},
              QObject *parent = nullptr);
    void run() override;
signals:
    void updateLog(QString message);
    // done/total counted in real commands (script comments are excluded).
    void progressChanged(int done, int total);
    void deployFinished();

private:
    QString targetIp, username, password, configScript;
    DeploymentOptions deployOptions;
};

class ControllerSessionManager : public QObject {
    Q_OBJECT
public:
    explicit ControllerSessionManager(QObject *parent = nullptr);
    ~ControllerSessionManager();
    Statistics::Snapshot readStatistics(const Statistics::Target &target, const QString &user,
                                        const QString &pass, Statistics::SignIn signIn, QThread *request,
                                        ControllerSessionManager *deployment = nullptr);
public slots:
    void connectPersistent(QString ip, QString user, QString pass, bool isCiscoMode,
                           bool keyboardInteractive = false);
    void disconnectPersistent();
    void deployPersistent(QString script);
    void checkWlanIdsPersistent();
signals:
    void logMessage(QString message);
    void connectionStateChanged(bool connected, bool isCiscoMode, QString ip, QString user);
    void connectFinished(bool success, QString message);
    // done/total counted in real commands (script comments are excluded).
    void progressChanged(int done, int total);
    void deployFinished(bool success, QString message);
    void wlanIdCheckFinished(bool success, QString message, QString output);

private:
    ssh_session session = nullptr;
    ssh_channel channel = nullptr;
    bool connected = false;
    bool currentCiscoMode = false;
    bool currentKeyboardInteractive = false;
    QString currentIp;
    QString currentUser;
    QString currentPassword;
    void closeSession();
    void deployPersistentInternal(QString script);
    void checkWlanIdsPersistentInternal(bool allowReconnect);
};
