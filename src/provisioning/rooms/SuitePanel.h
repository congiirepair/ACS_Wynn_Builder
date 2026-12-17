#pragma once
#include <QWidget>
#include "SuiteWorkflow.h"

class QComboBox;
class QButtonGroup;
class QCheckBox;
class QRadioButton;
class QTreeWidget;
class QLineEdit;
class QLabel;
class QPushButton;
class QThread;

void showRoomSuite(QWidget *parent, const QString &host, const QString &node);

class RoomPanel final : public QWidget {
public:
    RoomPanel(QString host, QString node, QWidget *parent);
    ~RoomPanel() override;
    void focusSearch();
    void endSession();
    bool working() const {
        return task != nullptr;
    }

private:
    Rooms::Snapshot state;
    Rooms::Session server;
    QThread *task = nullptr;
    Rooms::RoomFilter roomSearch;
    QComboBox *group, *security, *speed, *profile;
    QButtonGroup *operations;
    QWidget *actionBar;
    QPushButton *quickActions;
    QLabel *formTitle;
    Rooms::Action currentAction() const;
    void showActions();
    QCheckBox *hidden, *linkExisting, *useOrder;
    QRadioButton *closeOrder, *returnAPs, *detachWlan;
    QWidget *removeChoices;
    QLineEdit *detachName;
    QTreeWidget *table;
    QLineEdit *loginUser, *loginPassword;
    QLineEdit *query, *customer, *ssid, *key, *vlan;
    QPushButton *read, *refreshButton, *orders, *review, *selectAll;
    QMap<QString, QString> observed;
    QLabel *emptyTitle, *emptyDetails;
    QLabel *assignment, *codeLabel;
    QLabel *mode, *message, *count, *target, *inventory, *matches, *context;
    QWidget *header, *emptyState, *editor, *form, *buttons, *networks;
    void setMessage(const QString &, bool error = false);
    void populate(QString selected = {});
    void search(bool submitted);
    void display();
    void describe();
    void clearRemovalChoice();
    void options();
    void preview();
    void manageOrders();
    void afterChange(const Rooms::Request &r, const Rooms::Plan &p);
    void startOperation(const Rooms::Session &login, bool write, Rooms::Request request);
    void signInError(const QString &text, bool write);
    void run(bool write, Rooms::Request request = {});
    Rooms::Request request() const;
};
