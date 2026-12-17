#pragma once
#include "controllers/WlanConfig.h"
#include "networking/ControllerSession.h"
#include <QWizard>
#include <QCheckBox>
#include <QTreeWidget>
#include <QLineEdit>
#include <QLabel>
#include <QPushButton>
#include <QComboBox>
#include <QPlainTextEdit>
#include <QProgressBar>

class ArubaNetworkPage : public QWizardPage {
    Q_OBJECT
public:
    ArubaNetworkPage(QWidget *parent = nullptr);
};
class ArubaSecurityPage : public QWizardPage {
    Q_OBJECT
public:
    ArubaSecurityPage(QWidget *parent = nullptr);
    bool isComplete() const override;
};
class ArubaSitePage : public QWizardPage {
    Q_OBJECT
public:
    ArubaSitePage(bool towersAvailable, QWidget *parent = nullptr);
};
class CiscoConnectWizardPage : public QWizardPage {
    Q_OBJECT
public:
    CiscoConnectWizardPage(class ACS_Wynn_Builder *owner,
                           QString title = QString("Step 1: Cisco Controller Connection"),
                           QWidget *parent = nullptr);
    void initializePage() override;
    bool isComplete() const override;

private:
    class ACS_Wynn_Builder *wizardOwner = nullptr;
    QLineEdit *ipField = nullptr;
    QLineEdit *userField = nullptr;
    QLineEdit *passField = nullptr;
    QLabel *statusLabel = nullptr;
    QPushButton *connectButton = nullptr;
    QString pageTitle;
    void refreshState();
};
class CiscoNetworkPage : public QWizardPage {
    Q_OBJECT
public:
    CiscoNetworkPage(const QStringList &interfaces, QString title = QString("Step 1: Cisco WLAN Details"),
                     QWidget *parent = nullptr);
    bool isComplete() const override;
};
class CiscoCoveragePage : public QWizardPage {
    Q_OBJECT
public:
    CiscoCoveragePage(ApGroupData data, QString title = QString("Step 2: Cisco AP Group Selection"),
                      QWidget *parent = nullptr);
    void initializePage() override;
    QTreeWidget *apTreeWidget;
    QLineEdit *searchBox;
    QCheckBox *chkLegacy;
    QCheckBox *chkEncore;
    QCheckBox *chkExpansion;
    QStringList initialCheckedGroups;

private:
    void applyBulkSelections();
    ApGroupData apData;
};

class ArubaCoveragePage : public QWizardPage {
    Q_OBJECT
public:
    ArubaCoveragePage(ApGroupData data, QWidget *parent = nullptr);
    void initializePage() override;
    QTreeWidget *apTreeWidget;
    QLineEdit *searchBox;

private:
    ApGroupData apData;
};

class ControllerLoginPage : public QWizardPage {
    Q_OBJECT
public:
    ControllerLoginPage(ApGroupData data, QString explicitIp = QString(), QString explicitUser = QString(),
                        QString title = QString("Step 5: Controller Target"), QWidget *parent = nullptr);
    void initializePage() override;
    QLineEdit *leIP;
    QLineEdit *leUser;
    QLineEdit *lePass;
    QPushButton *btnCheckWlanIds = nullptr;
    QPlainTextEdit *wlanSummaryOutput = nullptr;

private:
    ApGroupData apData;
    QString configuredIp;
    QString configuredUser;
    QString pageTitle;
    bool enableCiscoTools = false;
};

class ArubaPreviewPage : public QWizardPage {
    Q_OBJECT
public:
    bool validatePage() override;
    ArubaPreviewPage(ArubaCoveragePage *apPage, ApGroupData data, QWidget *parent = nullptr);
    void initializePage() override;
    QPlainTextEdit *configPreview;

private:
    ArubaCoveragePage *p4;
    ApGroupData apData;
};

class CiscoPreviewPage : public QWizardPage {
    Q_OBJECT
public:
    CiscoPreviewPage(CiscoCoveragePage *apPage,
                     QString title = QString("Step 3: Cisco Configuration Preview"),
                     QWidget *parent = nullptr);
    void initializePage() override;
    QPlainTextEdit *configPreview;

private:
    CiscoCoveragePage *p2;
};

class DeploymentPage : public QWizardPage {
    Q_OBJECT
public:
    DeploymentPage(QPlainTextEdit *preview, class ACS_Wynn_Builder *owner = nullptr,
                   DeploymentOptions options = {}, QString title = QString("Step 7: Deployment"),
                   QWidget *parent = nullptr);
    bool validatePage() override;
    void initializePage() override;
    bool isComplete() const override;
    QPlainTextEdit *sshLogOutput;

private:
    void updateDeployProgress(int done, int total);
    class QProgressBar *deployProgressBar = nullptr;
    class ACS_Wynn_Builder *wizardOwner = nullptr;
    QPlainTextEdit *previewOutput;
    bool deployComplete;
    DeploymentOptions deployOptions;
    QString pageTitle;
    bool waitingForPersistentConnect = false;
    bool persistentDeployStarted = false;
    QString pendingScript;
    QMetaObject::Connection logConnection;
    QMetaObject::Connection progressConnection;
    QMetaObject::Connection connectFinishedConnection;
    QMetaObject::Connection deployFinishedConnection;
};
