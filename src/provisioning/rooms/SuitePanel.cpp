#include "SuitePanel.h"
#include "ui/PasswordField.h"
#include "ui/MidnightWorkspace.h"
#include <QtWidgets>
#include <algorithm>
#include <utility>
using namespace Rooms;

namespace {
const QString addWlanLabel = QStringLiteral("Add WLAN to Group");

QLabel *label(QString text, QString style = {}) {
    auto *l = new QLabel(text);
    l->setTextFormat(Qt::PlainText);
    if (!style.isEmpty())
        l->setObjectName(style);
    return l;
}

QLineEdit *field(QString name, QString placeholder) {
    auto *e = new QLineEdit;
    e->setObjectName(name);
    e->setPlaceholderText(placeholder);
    return e;
}

void input(QGridLayout *grid, int row, int column, QString title, QWidget *field) {
    auto *l = label(title, "fieldCaption");
    l->setBuddy(field);
    grid->addWidget(l, row, column);
    grid->addWidget(field, row + 1, column);
}

// Keep the three symbols legible on both graphite and amber backgrounds.
QIcon actionIcon(Action action, bool picker = false) {
    const bool remove = action == Action::Cleanup || action == Action::DirectDetach;
    QIcon icon;
    for (auto state : {QIcon::Off, QIcon::On}) {
        QPixmap pm(50, 40);
        pm.fill(Qt::transparent);
        QPainter pen(&pm);
        pen.setRenderHint(QPainter::Antialiasing);
        pen.scale(40. / 24, 40. / 24);
        pen.setPen(QPen(QColor(picker && state == QIcon::On ? "#09132a"
                               : remove                     ? "#ffb6ae"
                               : state == QIcon::On         ? "#a6dfff"
                                                            : "#e0e1e3"),
                        1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        if (remove) {
            pen.drawLine(3, 6, 21, 6);
            pen.drawPolyline(QPolygonF{{9, 5}, {9, 3}, {15, 3}, {15, 5}});
            pen.drawPolyline(QPolygonF{{6, 6}, {7, 21}, {17, 21}, {18, 6}});
            pen.drawLine(10, 10, 10, 17);
            pen.drawLine(14, 10, 14, 17);
        } else if (action == Action::Deploy) {
            pen.drawRoundedRect(QRectF(2, 3, 7, 7), 1.5, 1.5);
            pen.drawRoundedRect(QRectF(15, 14, 7, 7), 1.5, 1.5);
            pen.drawPolyline(QPolygonF{{13, 6}, {19, 6}, {19, 11}});
            pen.drawPolyline(QPolygonF{{16, 8}, {19, 11}, {22, 8}});
            pen.drawPolyline(QPolygonF{{5, 14}, {5, 18}, {11, 18}});
        } else {
            QPainterPath path;
            path.moveTo(2, 8);
            path.quadTo(11, 0, 21, 7);
            path.moveTo(5, 12);
            path.quadTo(11, 7, 16, 9);
            path.moveTo(9, 16);
            path.quadTo(11, 14, 14, 15);
            pen.drawPath(path);
            pen.drawPoint(11, 20);
            pen.drawLine(19, 12, 19, 20);
            pen.drawLine(15, 16, 23, 16);
        }
        pen.end();
        pm.setDevicePixelRatio(2);
        icon.addPixmap(pm, QIcon::Normal, state);
    }
    return icon;
}

class ActionPicker final : public QDialog {
    QLineEdit *filter;
    QLabel *empty;
    QList<QPushButton *> rows, matches;
    int index = 0, initial = 0;

    void highlight(int next) {
        if (matches.isEmpty())
            return;
        index = (next + matches.size()) % matches.size();
        for (auto *row : rows) {
            const bool active = row == matches.at(index);
            row->setChecked(active);
            row->findChild<QLabel *>("actionNumber")
                ->setStyleSheet(active ? "color: #221b0e; border-color: #907142;"
                                       : "color: #e0e1e3; border-color: #83868d;");
        }
    }
    void search(const QString &text) {
        matches.clear();
        for (auto *row : rows) {
            const bool found =
                row->property("terms").toString().contains(text.trimmed(), Qt::CaseInsensitive);
            row->setVisible(found);
            row->findChild<QLabel *>("actionNumber")->setVisible(text.isEmpty());
            if (found)
                matches << row;
        }
        empty->setVisible(matches.isEmpty());
        highlight(text.isEmpty() ? initial : 0);
    }
    bool eventFilter(QObject *obj, QEvent *event) override {
        if (obj == filter && event->type() == QEvent::KeyPress) {
            auto *key = static_cast<QKeyEvent *>(event);
            if (key->modifiers() == Qt::NoModifier) {
                const int k = key->key();
                if (k == Qt::Key_Up || k == Qt::Key_Down) {
                    highlight(index + (k == Qt::Key_Up ? -1 : 1));
                    return true;
                }
                const int number = k - Qt::Key_1;
                if (filter->text().isEmpty() && number >= 0 && number < matches.size()) {
                    matches.at(number)->click();
                    return true;
                }
            }
        }
        return QDialog::eventFilter(obj, event);
    }

public:
    int choice = -1;
    ActionPicker(QWidget *parent, const QString &group, const QButtonGroup *tabs)
        : QDialog(parent, Qt::Dialog | Qt::FramelessWindowHint) {
        setObjectName("roomActionPicker");
        setWindowTitle("Room WiFi actions");
        setFixedWidth(500);
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(14, 14, 14, 14);
        layout->setSpacing(6);
        auto *top = new QHBoxLayout;
        filter = field("actionSearch", "Find an action");
        filter->setAccessibleName("Find an action");
        filter->installEventFilter(this);
        auto *close = new QPushButton("Esc");
        close->setAccessibleName("Close action menu");
        close->setAutoDefault(false);
        connect(close, &QPushButton::clicked, this, &QDialog::reject);
        top->addWidget(filter, 1);
        top->addWidget(close);
        layout->addLayout(top);
        auto *source = label(group, "panelTitle");
        source->setMargin(6);
        layout->addWidget(source);
        for (auto *tab : tabs->buttons()) {
            if (tab->isHidden() || !tab->isEnabled())
                continue;
            const int id = tabs->id(tab);
            auto *row = new QPushButton(actionIcon(Action(id), true), tab->text());
            row->setObjectName("actionResult");
            row->setCheckable(true);
            row->setAutoDefault(false);
            row->setFocusPolicy(Qt::NoFocus);
            row->setIconSize(QSize(25, 20));
            const auto aliases = id == int(Action::Deploy)         ? " create group customer WLAN move AP"
                                 : id == int(Action::Cleanup)      ? " restore delete detach cleanup"
                                 : id == int(Action::DirectDetach) ? " detach"
                                                                   : " add SSID";
            row->setProperty("terms", tab->text() + aliases);
            if (tab->isChecked())
                initial = rows.size();
            rows << row;
            auto *key = label(QString::number(rows.size()), "actionNumber");
            key->setParent(row);
            key->setGeometry(432, 9, 25, 24);
            key->setAlignment(Qt::AlignCenter);
            key->setAttribute(Qt::WA_TransparentForMouseEvents);
            connect(row, &QPushButton::clicked, this, [this, id] {
                choice = id;
                accept();
            });
            layout->addWidget(row);
        }
        empty = label("No matching actions", "secondary");
        layout->addWidget(empty);
        layout->addStretch();
        auto *help = label("↑ ↓   Navigate        Enter   Select        Esc   Close", "secondary");
        help->setMargin(6);
        layout->addWidget(help);
        connect(filter, &QLineEdit::textChanged, this, [this](const QString &text) {
            search(text);
        });
        connect(filter, &QLineEdit::returnPressed, this, [this] {
            if (!matches.isEmpty())
                matches.at(index)->click();
        });
        search({});
        setFixedHeight(161 + rows.size() * 50);
        filter->setFocus();
    }
};
}

namespace {
class RoomWindow final : public QDialog {
public:
    RoomPanel *panel;
    RoomWindow(QWidget *parent, const QString &host, const QString &node) : QDialog(parent) {
        setObjectName("roomWindow");
        setWindowTitle("Wynn Towers | Room WiFi");
        setWindowFlag(Qt::WindowMaximizeButtonHint);
        resize(606, 316);
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        panel = new RoomPanel(host, node, this);
        layout->addWidget(panel);
    }
    void showEvent(QShowEvent *event) override {
        QDialog::showEvent(event);
        panel->focusSearch();
    }
    void reject() override {
        if (!panel->working())
            QDialog::reject();
    }
    void closeEvent(QCloseEvent *event) override {
        if (panel->working())
            event->ignore();
        else
            QDialog::closeEvent(event);
    }
};
}

void showRoomSuite(QWidget *parent, const QString &host, const QString &node) {
    auto *dialog = static_cast<RoomWindow *>(parent->findChild<QDialog *>("roomWindow"));
    if (!dialog)
        dialog = new RoomWindow(parent, host, node);
    dialog->exec();
    dialog->panel->endSession();
}

RoomPanel::RoomPanel(QString host, QString node, QWidget *parent) : QWidget(parent) {
    server.host = host;
    server.node = node;
    setObjectName("roomPanel");
    auto *root = new QVBoxLayout(this);
    root->setSpacing(0);
    root->setContentsMargins(0, 0, 0, 0);
    auto *shell = new MidnightWorkspace(this);
    root->addWidget(shell);
    auto *nav = shell->navigation;
    header = shell->header;
    header->setObjectName("roomHeader");
    shell->title->setText("Wynn Towers");
    mode = label(server.host, "secondary");
    mode->setWordWrap(true);
    shell->setHeaderAction(mode, Qt::AlignLeft);
    read = new QPushButton("Sign in");
    read->setAutoDefault(false);
    read->setEnabled(false);
    read->setObjectName("readInventory");
    read->setToolTip("Read current AP assignments and WLAN associations. No controller changes.");
    orders = new QPushButton("Manage orders", this);
    orders->setObjectName("manageOrders");
    refreshButton = new QPushButton("Refresh inventory");
    connect(refreshButton, &QPushButton::clicked, this, [this] {
        run(false);
    });
    quickActions = new QPushButton("Actions   Ctrl+K");
    quickActions->setObjectName("quickActions");
    quickActions->setAutoDefault(false);
    shell->setHeaderAction(refreshButton, Qt::AlignRight);
    auto *shortcut = new QShortcut(QKeySequence("Ctrl+K"), this);
    shortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(shortcut, &QShortcut::activated, this, [this] {
        showActions();
    });
    connect(quickActions, &QPushButton::clicked, this, [this] {
        showActions();
    });
    connect(orders, &QPushButton::clicked, this, [this] {
        manageOrders();
    });
    emptyState = new QWidget;
    emptyState->setObjectName("roomLogin");
    emptyState->setAttribute(Qt::WA_StyledBackground);
    auto *emptyLayout = new QVBoxLayout(emptyState);
    emptyLayout->setContentsMargins(26, 8, 26, 24);
    emptyLayout->setSpacing(8);
    emptyLayout->addStretch();
    auto *fields = new QWidget;
    fields->setFixedWidth(356);
    auto *signIn = new QGridLayout(fields);
    signIn->setContentsMargins(0, 0, 0, 0);
    signIn->setVerticalSpacing(6);
    emptyTitle = label("Wynn Towers", "signInTitle");
    emptyTitle->setAlignment(Qt::AlignCenter);
    signIn->addWidget(emptyTitle, 0, 0);
    emptyTitle->setToolTip(server.host + "   " + server.node);
    emptyDetails = label("", "signInError");
    emptyDetails->setWordWrap(true);
    emptyDetails->hide();
    signIn->addWidget(emptyDetails, 1, 0);
    loginUser = field("signInUsername", {});
    loginPassword = field("signInPassword", {});
    configurePasswordField(loginPassword, PasswordKind::Controller);
    input(signIn, 2, 0, "Username", loginUser);
    input(signIn, 4, 0, "Password", loginPassword);
    auto *actions = new QHBoxLayout;
    actions->setContentsMargins(0, 14, 0, 0);
    auto *cancel = new QPushButton("Cancel");
    cancel->setObjectName("cancelSignIn");
    cancel->setAutoDefault(false);
    actions->addStretch();
    actions->addWidget(cancel);
    read->setMinimumWidth(112);
    actions->addWidget(read);
    signIn->addLayout(actions, 6, 0);
    emptyLayout->addWidget(fields, 0, Qt::AlignHCenter);
    emptyLayout->addStretch();
    connect(cancel, &QPushButton::clicked, this, [this] {
        window()->close();
    });
    const auto validate = [this] {
        read->setEnabled(!task && !loginUser->text().trimmed().isEmpty() &&
                         !loginPassword->text().isEmpty());
    };
    connect(loginUser, &QLineEdit::textChanged, this, validate);
    connect(loginPassword, &QLineEdit::textChanged, this, validate);
    connect(loginUser, &QLineEdit::returnPressed, this, [this] {
        loginPassword->setFocus();
    });
    connect(loginPassword, &QLineEdit::returnPressed, read, &QPushButton::click);
    connect(read, &QPushButton::clicked, this, [this] {
        if (task || state.ready() || loginUser->text().trimmed().isEmpty() ||
            loginPassword->text().isEmpty())
            return;
        auto login = server;
        login.username = loginUser->text().trimmed();
        login.password = loginPassword->text();
        loginPassword->clear();
        startOperation(login, false, {});
    });
    shell->content->addWidget(emptyState, 1);
    editor = new QWidget;
    editor->setObjectName("roomEditor");
    editor->setAttribute(Qt::WA_StyledBackground);
    auto *workspace = new QVBoxLayout(editor);
    workspace->setContentsMargins(0, 0, 0, 0);
    workspace->setSpacing(0);
    actionBar = new QFrame;
    actionBar->setObjectName("roomActions");
    auto *tabs = new QVBoxLayout(actionBar);
    tabs->setContentsMargins(0, 0, 0, 0);
    tabs->setSpacing(5);
    operations = new QButtonGroup(this);
    operations->setObjectName("roomActionsGroup");
    auto tab = [&](Action action, const QString &text, bool removal = false) {
        auto *button = new QPushButton(text);
        button->setCheckable(true);
        button->setAutoDefault(false);
        button->setObjectName(removal ? "removeTab" : "actionTab");
        button->setIcon(actionIcon(action));
        button->setIconSize(QSize(18, 18));
        tabs->addWidget(button);
        operations->addButton(button, int(action));
    };
    tab(Action::OfficeAdd, addWlanLabel);
    tab(Action::Add, addWlanLabel);
    tab(Action::Deploy, "Provision");
    operations->button(int(Action::Deploy))
        ->setToolTip("Create the group and customer WLAN, then move the checked APs.");
    tab(Action::Cleanup, "Remove", true);
    tab(Action::DirectDetach, "Remove", true);
    nav->addWidget(actionBar);
    nav->addStretch();
    nav->addWidget(orders);
    nav->addWidget(quickActions);
    auto *columns = new QHBoxLayout;
    workspace->addLayout(columns, 1);
    columns->setContentsMargins(0, 0, 0, 0);
    columns->setSpacing(0);
    shell->content->addWidget(editor, 1);
    auto *left = new QVBoxLayout;
    left->setContentsMargins(20, 8, 16, 10);
    left->setSpacing(8);
    auto *find = new QHBoxLayout;
    query = field("roomSearch", "Rooms  601, 60601 or 601-603");
    query->setAccessibleName("Room or AP number");
    query->setToolTip(
        "Enter 3–5 digits to match part of a room or AP name. Lists and ranges match exact rooms.");
    query->setClearButtonEnabled(true);
    query->setMaxLength(1024);
    auto *lookup = new QPushButton("Find rooms");
    find->addWidget(query, 1);
    find->addWidget(lookup);
    left->addLayout(find);
    matches = label("", "secondary");
    matches->setWordWrap(true);
    left->addWidget(matches);
    table = new QTreeWidget;
    table->setObjectName("roomList");
    table->setAccessibleName("Room access points");
    table->setHeaderLabels({"Room", "Access point", "Current group", "Status"});
    table->setRootIsDecorated(false);
    table->setUniformRowHeights(true);
    table->header()->setStretchLastSection(false);
    table->setColumnWidth(0, 72);
    table->setColumnWidth(1, 148);
    table->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    table->setColumnWidth(3, 68);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    left->addWidget(table, 1);
    auto *choice = new QHBoxLayout;
    count = label("", "secondary");
    choice->addWidget(count, 1);
    selectAll = new QPushButton("Select all");
    selectAll->setObjectName("roomSelectAll");
    selectAll->setToolTip("Select all online APs eligible to move in the chosen group.");
    choice->addWidget(selectAll);
    left->addLayout(choice);
    assignment = label("", "secondary");
    assignment->setObjectName("roomAssignment");
    assignment->setWordWrap(true);
    assignment->setTextInteractionFlags(Qt::TextSelectableByMouse);
    left->addWidget(assignment);
    left->insertWidget(1, label("AP group", "fieldCaption"));
    group = new QComboBox;
    group->setObjectName("roomGroup");
    group->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    group->setAccessibleName("Source or existing group");
    left->insertWidget(2, group);
    inventory = label("", "secondary");
    inventory->setWordWrap(true);
    left->addWidget(inventory);
    columns->addLayout(left, 3);
    auto *panel = new QFrame;
    panel->setObjectName("outputPanel");
    auto *right = new QVBoxLayout(panel);
    right->setSpacing(6);
    right->setContentsMargins(0, 0, 0, 0);
    auto *scroll = new QScrollArea;
    scroll->setObjectName("orderScroll");
    scroll->setWidgetResizable(true);
    form = new QWidget;
    form->setObjectName("orderForm");
    auto *details = new QVBoxLayout(form);
    details->setContentsMargins(12, 10, 12, 2);
    details->setSpacing(6);
    formTitle = label("Choose an AP group", "panelTitle");
    details->addWidget(formTitle);
    customer = field("orderCustomer", "1–16 letters, digits or hyphens");
    customer->setAccessibleName("Customer Name");
    customer->setToolTip("Use a short customer name to create the group name.");
    details->addWidget(customer);
    target = label("", "location");
    target->setWordWrap(true);
    details->addWidget(target);
    codeLabel = label("Customer Name", "fieldCaption");
    codeLabel->setBuddy(customer);
    details->insertWidget(1, codeLabel);
    useOrder = new QCheckBox("Use existing group and WLANs");
    useOrder->setObjectName("useExistingOrder");
    details->addWidget(useOrder);
    linkExisting = new QCheckBox("Use an unassigned WLAN");
    linkExisting->setObjectName("linkExisting");
    details->addWidget(linkExisting);
    removeChoices = new QWidget;
    auto *choices = new QVBoxLayout(removeChoices);
    removeChoices->setStyleSheet(
        "QRadioButton { spacing: 8px; padding: 3px 0; }"
        "QRadioButton::indicator { width: 12px; height: 12px; border-radius: 7px; border: 1px solid #a1a1a6; background: #191a1d; }"
        "QRadioButton::indicator:checked { border-color: #a6dfff; background: #a6dfff; }"
        "QRadioButton:focus { color: #a6dfff; }");
    choices->setContentsMargins(0, 0, 0, 0);
    closeOrder = new QRadioButton("Restore APs and delete ACS group");
    closeOrder->setObjectName("closeOrder");
    returnAPs = new QRadioButton("Restore selected APs only");
    returnAPs->setObjectName("returnAPs");
    detachWlan = new QRadioButton("Detach one WLAN only");
    detachWlan->setObjectName("detachWlan");
    for (auto *option : {closeOrder, returnAPs, detachWlan}) {
        choices->addWidget(option);
        connect(option, &QRadioButton::clicked, this, [this] {
            describe();
        });
    }
    details->addWidget(removeChoices);
    detachName = field("detachName", "Exact ACS WLAN name");
    detachName->setAccessibleName("ACS WLAN to detach");
    details->addWidget(detachName);
    networks = new QWidget;
    auto *grid = new QGridLayout(networks);
    grid->setContentsMargins(0, 3, 0, 0);
    grid->setVerticalSpacing(4);
    grid->setHorizontalSpacing(8);
    ssid = field("orderSSID", "Broadcast name");
    vlan = field("orderVlan", "Optional");
    vlan->setValidator(new QIntValidator(1, 4094, this));
    key = field("orderKey", "8-63 characters");
    configurePasswordField(key, PasswordKind::Wifi);
    speed = new QComboBox;
    speed->addItems(roles());
    speed->setCurrentIndex(2);
    security = new QComboBox;
    security->addItems({"WPA2-PSK", "Open", "Splash page"});
    hidden = new QCheckBox("Hide SSID");
    input(grid, 0, 0, "SSID", ssid);
    input(grid, 0, 1, "VLAN", vlan);
    input(grid, 2, 0, "Security", security);
    input(grid, 2, 1, "User role", speed);
    input(grid, 4, 0, "Passphrase", key);
    grid->addWidget(hidden, 5, 1);
    grid->setColumnStretch(0, 1);
    grid->setColumnStretch(1, 1);
    details->addWidget(networks);
    profile = new QComboBox;
    profile->setObjectName("roomProfiles");
    profile->setAccessibleName("Customer WLAN to remove");
    details->addWidget(profile);
    context = label("", "roomSummary");
    context->setWordWrap(true);
    context->setTextFormat(Qt::RichText);
    context->setTextInteractionFlags(Qt::TextSelectableByMouse);
    details->addWidget(context);
    message = label("");
    message->setWordWrap(true);
    message->setMaximumHeight(78);
    details->addStretch();
    scroll->setWidget(form);
    form->setAutoFillBackground(false);
    scroll->viewport()->setAutoFillBackground(false);
    right->addWidget(scroll, 1);
    buttons = new QWidget;
    auto *foot = new QVBoxLayout(buttons);
    foot->setContentsMargins(18, 4, 18, 14);
    foot->setSpacing(8);
    foot->addWidget(message);
    review = new QPushButton("Review change");
    review->setObjectName("reviewOrder");
    foot->addWidget(review);
    right->addWidget(buttons);
    panel->setMinimumWidth(320);
    columns->addWidget(panel, 2);

    connect(useOrder, &QCheckBox::toggled, this, [this] {
        key->clear();
        ssid->clear();
        vlan->clear();
        describe();
    });
    connect(linkExisting, &QCheckBox::toggled, this, [this] {
        key->clear();
        ssid->clear();
        vlan->clear();
        describe();
    });
    connect(detachName, &QLineEdit::textChanged, this, [this] {
        describe();
    });
    connect(lookup, &QPushButton::clicked, this, [this] {
        search(true);
    });
    connect(query, &QLineEdit::returnPressed, this, [this] {
        search(true);
    });
    connect(query, &QLineEdit::textChanged, this, [this] {
        search(false);
    });
    connect(group, &QComboBox::currentIndexChanged, this, [this] {
        key->clear();
        ssid->clear();
        vlan->clear();
        {
            QSignalBlocker guard(customer);
            customer->clear();
        }
        if (roomSearch.isEmpty() && group->currentIndex() > 0) {
            QSignalBlocker guard(query);
            query->clear();
        }
        display();
    });
    // Explicitly choosing the office includes APs with no room number.
    // Automatic group selection during a search must keep the filter intact.
    connect(group, &QComboBox::activated, this, [this](int index) {
        if (group->itemData(index) != officeGroup || roomSearch.isEmpty())
            return;
        QSignalBlocker guard(query);
        query->clear();
        roomSearch = {};
        display();
    });
    connect(customer, &QLineEdit::textChanged, this, [this] {
        QSignalBlocker guard(useOrder);
        useOrder->setChecked(false);
        describe();
    });
    connect(operations, &QButtonGroup::idToggled, this, [this, scroll](int, bool active) {
        if (!active)
            return;
        scroll->verticalScrollBar()->setValue(0);
        key->clear();
        ssid->clear();
        vlan->clear();
        detachName->clear();
        linkExisting->setChecked(false);
        useOrder->setChecked(false);
        clearRemovalChoice();
        describe();
    });
    connect(security, &QComboBox::currentTextChanged, this, [this](QString text) {
        key->setEnabled(text == "WPA2-PSK");
        if (!key->isEnabled())
            key->clear();
    });
    connect(table, &QTreeWidget::currentItemChanged, this, [this] {
        describe();
    });
    connect(table, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem *item) {
        auto src = group->currentData().toString();
        if ((src == officeGroup || original(src) == officeGroup) && item->checkState(0) == Qt::Checked) {
            QSignalBlocker block(table);
            for (int i = 0; i < table->topLevelItemCount(); ++i) {
                auto *other = table->topLevelItem(i);
                if (other != item && other->checkState(0) == Qt::Checked)
                    other->setCheckState(0, Qt::Unchecked);
            }
            table->setCurrentItem(item);
        }
        describe();
    });
    connect(selectAll, &QPushButton::clicked, this, [this] {
        bool check = false;
        for (int i = 0; i < table->topLevelItemCount(); ++i) {
            auto *row = table->topLevelItem(i);
            if ((row->flags() & Qt::ItemIsUserCheckable) && row->checkState(0) != Qt::Checked) {
                check = true;
                break;
            }
        }
        QSignalBlocker guard(table);
        for (int i = 0; i < table->topLevelItemCount(); ++i) {
            auto *item = table->topLevelItem(i);
            if (item->flags() & Qt::ItemIsUserCheckable)
                item->setCheckState(0, check ? Qt::Checked : Qt::Unchecked);
        }
        describe();
    });
    connect(review, &QPushButton::clicked, this, [this] {
        preview();
    });
    populate();
}

RoomPanel::~RoomPanel() {
    if (task) {
        task->requestInterruption();
        task->wait();
    }
}

void RoomPanel::focusSearch() {
    if (!state.ready()) {
        loginUser->setFocus();
        return;
    }
    query->setFocus();
    query->selectAll();
}

void RoomPanel::endSession() {
    loginUser->clear();
    loginPassword->clear();
    key->clear();
    ssid->clear();
    vlan->clear();
    customer->clear();
    security->setCurrentIndex(0);
    speed->setCurrentIndex(2);
    hidden->setChecked(false);
    observed.clear();
    roomSearch = {};
    state = {};
    query->clear();
    emptyTitle->setText("Wynn Towers");
    emptyDetails->hide();
    emptyDetails->setStyleSheet({});
    populate();
    window()->setWindowState(Qt::WindowNoState);
    window()->resize(606, 316);
}

void RoomPanel::signInError(const QString &text, bool write) {
    emptyTitle->setText(write ? "Deployment stopped" : "Wynn Towers");
    emptyDetails->setStyleSheet("color:#ffb6ae;");
    emptyDetails->setText(text);
    emptyDetails->show();
    if (loginUser->text().trimmed().isEmpty())
        loginUser->setFocus();
    else
        loginPassword->setFocus();
}

void RoomPanel::setMessage(const QString &text, bool error) {
    message->setStyleSheet(error ? "color:#ffb6ae;" : "color:#ceced0;");
    message->setText(text);
    message->setToolTip(text);
    message->setVisible(!text.isEmpty());
}

void RoomPanel::populate(QString preferred) {
    QSignalBlocker block(group);
    const bool ready = state.ready();
    const bool firstRead = ready && !emptyState->isHidden();
    header->setVisible(ready);
    emptyState->setVisible(!ready);
    if (firstRead) {
        loginUser->clear();
        loginPassword->clear();
    }
    editor->setVisible(ready);
    if (firstRead && !window()->isMaximized()) {
        auto *dialog = window();
        const auto area = dialog->screen()->availableGeometry();
        const auto size = QSize(1220, 740).boundedTo(area.size() - QSize(24, 60));
        auto center = dialog->frameGeometry().center();
        QRect rect(QPoint(), size);
        rect.moveCenter(center);
        rect.moveLeft(qBound(area.left(), rect.left(), area.right() - rect.width() + 1));
        rect.moveTop(qBound(area.top() + 32, rect.top(), area.bottom() - rect.height() + 1));
        dialog->setGeometry(rect);
    }
    orders->setVisible(ready);
    orders->setEnabled(ready && !task);
    refreshButton->setVisible(ready);
    refreshButton->setEnabled(ready && !task);
    mode->setText(!ready ? server.host + "   ·   " + server.node
                  : server.canDeploy()
                      ? "LIVE   ·   " + server.host + "\n" + QTime::currentTime().toString("h:mm AP")
                      : "Controller inventory   ·   Read only");
    mode->setStyleSheet(ready ? "color:#c7e6ff; font-weight:600;" : "color:#ceced0;");
    group->clear();
    group->addItem("Choose a group");
    QStringList managed, base, direct;
    for (auto i = state.groups.cbegin(); i != state.groups.cend(); ++i) {
        if (digi(i.key()))
            direct << i.key();
        else if (sources().contains(i.key()))
            base << i.key();
        else if (!original(i.key()).isEmpty())
            managed << i.key();
    }
    for (auto g : managed + base + direct)
        group->addItem(g, g);
    group->setCurrentIndex(qMax(0, group->findData(preferred)));
    display();
}

void RoomPanel::search(bool submitted) {
    QString error;
    roomSearch = roomFilter(query->text(), error);
    QSet<QString> groups;
    if (!roomSearch.isEmpty()) {
        for (const auto &ap : std::as_const(state.aps)) {
            if (roomSearch.matches(ap))
                groups.insert(ap.group);
        }
    }
    // Changing the group clears the previous order and redraws the results.
    // Rebuild even for the same group so checks never survive a query edit.
    const int index = groups.size() == 1 ? qMax(0, group->findData(*groups.begin())) : 0;
    if (group->currentIndex() != index)
        group->setCurrentIndex(index);
    else
        display();
    if (submitted && !error.isEmpty())
        setMessage(error, true);
}

void RoomPanel::display() {
    QSignalBlocker block(table);
    table->clear();
    const QString src = group->currentData().toString();
    const auto owner = customerFor(src);
    const bool office = src == officeGroup || original(src) == officeGroup;
    if (!owner.isEmpty()) {
        QSignalBlocker guard(customer);
        customer->setText(owner);
    } else if (customer->isReadOnly()) {
        QSignalBlocker guard(customer);
        customer->clear();
    }
    customer->setReadOnly(!owner.isEmpty());
    QSet<QString> groups;
    QStringList missing = roomSearch.exact;
    for (const auto &ap : std::as_const(state.aps)) {
        if (roomSearch.isEmpty() ? (src.isEmpty() || ap.group != src) : !roomSearch.matches(ap))
            continue;
        missing.removeAll(ap.room);
        groups.insert(ap.group);
        auto *row = new QTreeWidgetItem(table, {ap.room.isEmpty() ? QString("—") : ap.room, ap.name,
                                                ap.group, ap.up ? "Online" : "Offline"});
        row->setToolTip(1, ap.name);
        row->setToolTip(2, ap.group);
        const auto base = owner.isEmpty() ? src : original(src);
        const bool canMove = ap.group == src && (office || !roomSearch.isEmpty() || !owner.isEmpty()) &&
                             sources().contains(base) && eligible(ap, base);
        row->setData(0, Qt::UserRole, canMove);
        row->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        if (!canMove)
            row->setToolTip(0, digi(ap.group) ? "Direct WLAN only"
                                              : "Check the AP name, group and online status");
        row->setForeground(3, QColor(ap.up ? "#abdfc0" : "#ffbf9a"));
    }
    // Only omit the column when the group selector already identifies every row.
    const bool commonGroup = groups.size() == 1 && groups.contains(src) && !src.isEmpty();
    table->setColumnHidden(2, commonGroup);
    table->header()->setSectionResizeMode(1, commonGroup ? QHeaderView::Stretch : QHeaderView::Interactive);
    if (!commonGroup)
        table->setColumnWidth(1, 138);
    QString hint;
    if (groups.size() > 1)
        hint = "Multiple groups. Select one at a time.";
    else if (groups.isEmpty() && !roomSearch.isEmpty())
        hint = "No matching APs.";
    else if (digi(src))
        hint = "DigiValet applies to the whole group. AP moves are disabled.";
    else if (!groups.isEmpty() && src.isEmpty())
        hint = "Unknown group. Check with HN.";
    if (!missing.isEmpty())
        hint += " Missing rooms: " + missing.mid(0, 5).join(", ") + (missing.size() > 5 ? " ..." : "");
    matches->setText(hint.trimmed());
    matches->setVisible(!hint.isEmpty());
    if (table->topLevelItemCount()) {
        auto *focus = table->topLevelItem(0);
        for (int i = 0; i < table->topLevelItemCount(); ++i) {
            if (table->topLevelItem(i)->text(2) == src) {
                focus = table->topLevelItem(i);
                break;
            }
        }
        table->setCurrentItem(focus);
    }
    options();
}

Request RoomPanel::request() const {
    Request r;
    r.source = group->currentData().toString();
    r.customer = customer->text().trimmed();
    r.action = currentAction();
    if (r.action == Action::Deploy && useOrder->isChecked() && state.groups.contains(destination(r)))
        r.action = Action::Move;
    if (r.action == Action::Add && linkExisting->isChecked())
        r.action = Action::Link;
    if (r.action == Action::Cleanup) {
        if (returnAPs->isChecked())
            r.action = Action::Restore;
        else if (detachWlan->isChecked())
            r.action = Action::Remove;
        else if (!closeOrder->isChecked())
            r.action = Action::Choose;
    }
    if (r.action == Action::OfficeAdd)
        r.customer.clear();
    if (digi(r.source))
        r.customer = "Direct";
    r.ssid = ssid->text().trimmed();
    r.security = security->currentText();
    r.vlan = vlan->text().trimmed();
    r.role = speed->currentText();
    r.hidden = hidden->isChecked();
    if ((r.action == Action::Add || r.action == Action::Deploy || r.action == Action::OfficeAdd) &&
        key->isEnabled())
        r.key = key->text();
    r.profile =
        r.action == Action::DirectDetach ? detachName->text().trimmed() : profile->currentData().toString();
    for (int i = 0; i < table->topLevelItemCount(); ++i) {
        auto *row = table->topLevelItem(i);
        if (row->checkState(0) == Qt::Checked)
            r.selected << row->text(1);
    }
    return r;
}

void RoomPanel::clearRemovalChoice() {
    for (auto *option : {closeOrder, returnAPs, detachWlan}) {
        option->setAutoExclusive(false);
        option->setChecked(false);
        option->setAutoExclusive(true);
    }
}

Action RoomPanel::currentAction() const {
    auto *active = operations->checkedButton();
    return active && !active->isHidden() ? Action(operations->checkedId()) : Action::Choose;
}

void RoomPanel::showActions() {
    if (task || !state.ready() || !quickActions->isEnabled() || currentAction() == Action::Choose)
        return;
    if (auto *modal = QApplication::activeModalWidget(); modal && modal != window())
        return;
    const auto source = group->currentData().toString();
    ActionPicker picker(this, source, operations);
    if (picker.exec() != QDialog::Accepted || task || source != group->currentData().toString())
        return;
    auto *tab = operations->button(picker.choice);
    if (tab && tab->isVisible() && tab->isEnabled())
        tab->setChecked(true);
}

void RoomPanel::options() {
    QSignalBlocker block(operations), linkBlock(linkExisting), reuseBlock(useOrder), nameBlock(detachName);
    const auto src = group->currentData().toString();
    const bool managed = !original(src).isEmpty();
    const bool direct = digi(src) || src == officeGroup;
    profile->clear();
    linkExisting->setChecked(false);
    useOrder->setChecked(false);
    clearRemovalChoice();
    detachName->clear();
    operations->button(int(Action::OfficeAdd))->setVisible(src == officeGroup);
    operations->button(int(Action::Add))->setVisible(digi(src) || managed);
    operations->button(int(Action::Deploy))->setVisible(sources().contains(src));
    operations->button(int(Action::Cleanup))->setVisible(managed);
    operations->button(int(Action::DirectDetach))->setVisible(direct);
    const bool available = managed || direct || sources().contains(src);
    actionBar->setVisible(available);
    quickActions->setVisible(available);
    if (available) {
        const auto first = src == officeGroup  ? Action::OfficeAdd
                           : managed || direct ? Action::Add
                                               : Action::Deploy;
        operations->button(int(first))->setChecked(true);
    }
    describe();
}

void RoomPanel::describe() {
    auto r = request();
    const auto dest = destination(r);
    const bool direct = digi(r.source);
    const bool office = r.source == officeGroup || original(r.source) == officeGroup;
    const bool prepare = r.action == Action::Deploy;
    const bool moving = prepare || r.action == Action::Move || r.action == Action::Restore;
    const bool officeAdd = r.action == Action::OfficeAdd;
    const bool cleanup = r.action == Action::Cleanup;
    const bool detach = r.action == Action::DirectDetach;
    const auto action = currentAction();
    const bool create = action == Action::Deploy;
    formTitle->setText(action == Action::Choose    ? "Choose an AP group"
                       : create                    ? (prepare ? "Provision" : "Move APs")
                       : action == Action::Cleanup ? "Remove"
                       : detach                    ? "Detach WLAN"
                                                   : addWlanLabel);
    const bool existing = create && state.groups.contains(dest);
    codeLabel->setVisible(create);
    customer->setVisible(create);
    useOrder->setVisible(existing);
    linkExisting->setVisible(action == Action::Add);
    removeChoices->setVisible(action == Action::Cleanup);
    detachName->setVisible(detach);
    {
        QSignalBlocker guard(table);
        for (int i = 0; i < table->topLevelItemCount(); ++i) {
            auto *row = table->topLevelItem(i);
            bool checked = moving && row->data(0, Qt::UserRole).toBool();
            if (checked == bool(row->flags() & Qt::ItemIsUserCheckable))
                continue;
            row->setFlags(row->flags().setFlag(Qt::ItemIsUserCheckable, checked));
            row->setData(0, Qt::CheckStateRole, checked ? QVariant(int(Qt::Unchecked)) : QVariant());
        }
    }
    if (!moving)
        r.selected.clear();
    const auto focused = table->currentItem();
    QString focusBase;
    bool showOriginal = false;
    if (focused) {
        const auto ap = state.aps.value(focused->text(1));
        const auto inferred = original(ap.group);
        const auto known = observed.value(ap.name) == inferred ? inferred : QString();
        const auto base = known.isEmpty() ? (inferred.isEmpty() ? ap.group : inferred) : known;
        const auto label = known.isEmpty() ? "Original (from group code)" : "Original (observed)";
        auto names = state.groups.value(base).wlans.values();
        names.sort();
        const auto source = sources().contains(base) || digi(base);
        if (source)
            focusBase = base;
        QString info = ap.name + "   ·   " + (ap.up ? "Online" : "Offline");
        if (!source)
            info += "\nOriginal group unknown";
        else if (base != ap.group)
            info += "\n" + QString(label) + "   " + base;
        info +=
            "\n" + QString(source && base == ap.group ? "Source group   " : "Current group   ") + ap.group;
        showOriginal = !source || base != ap.group;
        assignment->setText(info);
        assignment->setToolTip(names.join("\n"));
    }
    assignment->setVisible(showOriginal);
    const auto n = r.selected.size();
    int eligibleRows = 0;
    for (int i = 0; i < table->topLevelItemCount(); ++i)
        if (table->topLevelItem(i)->flags() & Qt::ItemIsUserCheckable)
            ++eligibleRows;
    const int rows = table->topLevelItemCount();
    const auto total = QString::number(rows) + (rows == 1 ? " AP" : " APs");
    count->setText(total + QString("    %1 selected").arg(n));
    selectAll->setProperty("destructive", n && n == eligibleRows);
    selectAll->setText(n && n == eligibleRows ? "Clear selection" : "Select all");
    selectAll->setEnabled(eligibleRows > 0);
    selectAll->setVisible(moving && !office);
    if (!moving)
        count->setText(total);
    count->setVisible(rows > 0);
    const bool add = r.action == Action::Add || officeAdd || prepare;
    networks->setVisible(add);
    const bool choose = r.action == Action::Remove || r.action == Action::Link;
    profile->setVisible(choose);
    if (choose) {
        QSignalBlocker guard(profile);
        const auto prior = profile->currentData();
        profile->clear();
        profile->addItem(r.action == Action::Link ? "Choose an unassigned WLAN" : "Choose an order WLAN");
        QSet<QString> linked;
        for (auto i = state.groups.cbegin(); i != state.groups.cend(); ++i)
            linked.unite(i->wlans);
        for (const auto &name : state.ssids.keys()) {
            const bool ok = r.action == Action::Link
                                ? (!linked.contains(name) && completeProfile(state, name))
                                : (!r.customer.isEmpty() && ownerOf(state, dest, name) == r.customer);
            if (ok)
                profile->addItem(name, name);
        }
        profile->setCurrentIndex(qMax(0, profile->findData(prior)));
    }
    target->setVisible(!r.source.isEmpty() && !dest.isEmpty());
    target->setText(detach      ? "Detach from   " + r.source
                    : officeAdd ? "All APs in ACS_Office"
                    : direct    ? "Direct WLAN   " + dest
                    : (r.action == Action::Restore || cleanup)
                        ? "Return to   " + sources().value(original(r.source)) + "   " + original(r.source)
                        : "Destination   " + dest);
    QStringList wlans;
    auto active = state.groups.value(r.source);
    for (auto w : active.wlans) {
        const auto owner = ownerOf(state, dest, w);
        wlans << (owner.isEmpty() ? w : owner + " / " + state.ssids.value(w));
    }
    wlans.sort();
    // Only repeat a WLAN list if the current and original groups differ.
    inventory->setVisible(!cleanup && !original(r.source).isEmpty());
    inventory->setText(wlans.isEmpty()
                           ? "No WLANs in this group."
                           : QString("%1 WLANs    %2").arg(wlans.size()).arg(wlans.mid(0, 5).join(", ")) +
                                 (wlans.size() > 5 ? " ..." : ""));
    inventory->setToolTip(wlans.join("\n"));
    const auto base = original(r.source).isEmpty() ? r.source : original(r.source);
    QStringList hotel = state.groups.value(base).wlans.values();
    hotel.sort();
    // Controller and user strings are always text, including in section headings.
    QStringList reviewLines;
    auto heading = [&](const QString &title) {
        reviewLines << "<b>" + title.toHtmlEscaped() + "</b>";
    };
    auto names = [&](const QStringList &items) {
        for (const auto &item : items)
            reviewLines << item.toHtmlEscaped();
    };
    if (cleanup) {
        QStringList members;
        for (const auto &ap : std::as_const(state.aps))
            if (ap.group == r.source)
                members << ap.name;
        heading(members.isEmpty()     ? "No APs to restore"
                : members.size() == 1 ? "Restore and reboot 1 AP"
                                      : QString("Restore and reboot all %1 APs").arg(members.size()));
        names(members);
        auto customerWlans = (active.wlans - state.groups.value(base).wlans).values();
        customerWlans.sort();
        if (!customerWlans.isEmpty()) {
            reviewLines << "";
            heading("Delete WLANs and their five profiles");
            names(customerWlans);
        }
        reviewLines << "";
        heading("Delete empty group");
        names({r.source});
    }
    if (!cleanup && !focusBase.isEmpty() && focusBase != base) {
        QStringList focusedWlans = state.groups.value(focusBase).wlans.values();
        focusedWlans.sort();
        heading("Focused AP   ·   " + focused->text(1));
        heading("Source WLANs   ·   " + focusBase);
        names(focusedWlans);
        reviewLines << "";
    }
    if (!cleanup && !r.source.isEmpty()) {
        if (moving) {
            reviewLines << "Current group &nbsp; " + r.source.toHtmlEscaped();
            if (n == 1)
                heading("One AP will reboot and temporarily lose service.");
            else if (n > 1)
                heading(QString("%1 APs will reboot, one at a time.").arg(n));
            reviewLines << "";
            heading(QString("Selected APs (%1)").arg(n));
            if (n)
                names(r.selected);
            reviewLines << "";
        }
        if (prepare)
            heading(
                QString("Copy %1 from %2")
                    .arg(QString::number(hotel.size()) + (hotel.size() == 1 ? " WLAN" : " WLANs"), base));
        else
            heading((direct || officeAdd || detach) ? "Current WLANs" : "Original WLANs   ·   " + base);
        names(hotel);
        const auto extra = state.groups.value(dest).wlans - state.groups.value(base).wlans;
        if (!extra.isEmpty()) {
            auto order = extra.values();
            order.sort();
            reviewLines << "";
            heading("Additional WLANs");
            names(order);
        }
    }
    context->setText(reviewLines.join("<br>"));
    context->setVisible(r.action != Action::Choose && !reviewLines.isEmpty());
    bool inResult = roomSearch.isEmpty();
    for (int i = 0; i < table->topLevelItemCount(); ++i)
        if (table->topLevelItem(i)->text(2) == r.source)
            inResult = true;
    const bool available = state.ready() && !task && inResult;
    review->setEnabled(available && !dest.isEmpty() && (!moving || n > 0) &&
                       (!detach || !r.profile.isEmpty()) && !(existing && prepare));
    form->setEnabled(available || r.source.isEmpty());
    actionBar->setEnabled(available);
    quickActions->setEnabled(available);
    const auto verb =
        QMap<Action, QString>{{Action::Deploy, "changes"},      {Action::DirectDetach, "WLAN removal"},
                              {Action::OfficeAdd, "new WLAN"},  {Action::Create, "group creation"},
                              {Action::Add, "new WLAN"},        {Action::Link, "WLAN link"},
                              {Action::Remove, "WLAN removal"}, {Action::Cleanup, "cleanup"},
                              {Action::Move, "AP move"},        {Action::Restore, "AP restore"}}
            .value(r.action);
    review->setProperty("destructive", r.action == Action::DirectDetach || r.action == Action::Remove ||
                                           r.action == Action::Cleanup);
    review->setText(!server.canDeploy()          ? "Preview only"
                    : r.action == Action::Choose ? "Review changes"
                                                 : QString("Review ") + verb);
    if (r.source.isEmpty())
        setMessage({});
    else if (!inResult)
        setMessage("This group does not match the rooms shown. Clear the search to manage another group.",
                   true);
    else if (officeAdd) {
        int members = 0;
        for (const auto &ap : state.aps)
            if (ap.group == officeGroup)
                ++members;
        setMessage(QString("Applies to all %1, including offline APs.")
                       .arg(QString::number(members) + (members == 1 ? " AP" : " APs")));
    } else if (existing && prepare)
        setMessage("This group exists. Use it as shown or enter another customer name.");
    else if (create && !office && roomSearch.isEmpty())
        setMessage("Find rooms to select APs.");
    else if (create && !n)
        setMessage(office ? "Select one online office AP." : "Select the APs to move.");
    else if (detach)
        setMessage("Every AP in this group loses the WLAN. All five profiles stay on the controller.");
    else if (r.action == Action::Restore)
        setMessage("Verify the original group against the order.");
    else if (cleanup && !roomSearch.isEmpty()) {
        review->setEnabled(false);
        setMessage("Open the full group in Manage orders to review every AP.");
    } else if (cleanup)
        setMessage({});
    else if (r.action == Action::Remove)
        setMessage("Detaches the WLAN without deleting its profiles.");
    else if (r.action == Action::Link)
        setMessage("Unassigned WLANs with five matching profiles only.");
    else
        setMessage({});
}

void RoomPanel::preview() {
    auto r = request();
    if (r.action == Action::Cleanup && !roomSearch.isEmpty())
        return;
    auto p = plan(state, r);
    if (!p.valid()) {
        setMessage(p.error, true);
        return;
    }
    const bool deploy = r.action == Action::Deploy;
    const bool moving = deploy || r.action == Action::Move || r.action == Action::Restore;
    const bool detach = r.action == Action::DirectDetach;
    const bool cleanup = r.action == Action::Cleanup;
    const bool canApply = server.canDeploy();
    QDialog dialog(this);
    dialog.setWindowTitle("Review order");
    dialog.resize(540, 440);
    auto *layout = new QVBoxLayout(&dialog);
    auto *heading = label(p.summary, "panelTitle");
    heading->setWordWrap(true);
    layout->addWidget(heading);
    auto *steps = new QPlainTextEdit;
    steps->setReadOnly(true);
    if (moving || cleanup) {
        steps->setTabStopDistance(cleanup ? 86 : 56);
        QTextCursor cursor(steps->document());
        for (int i = 0; i < p.operations.size(); ++i) {
            if (i)
                cursor.insertBlock();
            QTextCharFormat format;
            const auto &line = p.operations.at(i);
            if (i < 2 || p.operations.at(i - 1).trimmed().isEmpty())
                format.setFontWeight(QFont::Bold);
            if (line == "Each checked AP reboots and temporarily loses service." ||
                line == "Each listed AP reboots and temporarily loses service.")
                format.setForeground(QColor("#acdfff"));
            cursor.insertText(line, format);
        }
    } else {
        steps->setPlainText(p.operations.join("\n"));
    }
    layout->addWidget(steps, 1);
    auto *hint = label(canApply ? "LIVE   " + server.host + "   " + server.node
                                : "Read-only controller. Changes are disabled.");
    hint->setWordWrap(true);
    layout->addWidget(hint);
    auto *box = new QDialogButtonBox(QDialogButtonBox::Cancel);
    if (canApply) {
        auto *apply = box->addButton(cleanup                       ? "Confirm cleanup"
                                     : deploy                      ? "Create and reboot"
                                     : detach                      ? "Detach WLAN"
                                     : r.action == Action::Restore ? "Restore and reboot"
                                     : moving                      ? "Move and reboot"
                                     : (r.action == Action::OfficeAdd || r.action == Action::Add)
                                         ? addWlanLabel
                                         : QStringLiteral("Apply to Towers"),
                                     QDialogButtonBox::AcceptRole);
        apply->setObjectName("confirmOrder");
        apply->setProperty("destructive", cleanup || detach || r.action == Action::Remove);
        auto *confirm =
            new QCheckBox(cleanup ? "I verified the return group, all APs and the reboot impact."
                          : r.action == Action::OfficeAdd ? "I want this WLAN on every AP in ACS_Office."
                          : deploy ? "I verified the group, WLANs, selected APs and reboot impact."
                          : detach ? "I confirm ACS owns this WLAN and all APs in this group can lose it."
                          : moving ? "I verified each AP, its original group and the reboot impact."
                          : r.action == Action::Remove || r.action == Action::Link
                              ? "I verified ACS owns this WLAN and the selected destination."
                              : "I verified the order, group and listed changes.");
        confirm->setObjectName("verifyOrder");
        layout->addWidget(confirm);
        apply->setEnabled(false);
        if (cleanup) {
            auto *owner = new QCheckBox("I confirm ACS owns this group and all WLANs marked for deletion.");
            owner->setObjectName("confirmOwnership");
            layout->addWidget(owner);
            auto validate = [=] {
                apply->setEnabled(confirm->isChecked() && owner->isChecked());
            };
            connect(confirm, &QCheckBox::toggled, apply, validate);
            connect(owner, &QCheckBox::toggled, apply, validate);
        } else
            connect(confirm, &QCheckBox::toggled, apply, &QPushButton::setEnabled);
    }
    layout->addWidget(box);
    box->button(QDialogButtonBox::Cancel)->setDefault(true);
    connect(box, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted || !canApply)
        return;
    auto *confirmation = dialog.findChild<QCheckBox *>("verifyOrder");
    if (!confirmation || !confirmation->isChecked())
        return;
    if (cleanup) {
        auto *owner = dialog.findChild<QCheckBox *>("confirmOwnership");
        if (!owner || !owner->isChecked())
            return;
        r.cleanupConfirmed = true;
    }
    r.rebootConfirmed = deploy;
    r.ownershipConfirmed = detach;
    run(true, r);
}

void RoomPanel::afterChange(const Request &r, const Plan &p) {
    if (r.action == Action::Move || r.action == Action::Deploy)
        for (const auto &name : r.selected)
            observed[name] = p.original;
    if (r.action == Action::Restore)
        for (const auto &name : r.selected)
            observed.remove(name);
    if (r.action == Action::Cleanup)
        for (const auto &step : p.steps)
            for (const auto &name : step.selected)
                observed.remove(name);
    if (r.action == Action::Add || r.action == Action::OfficeAdd || r.action == Action::Deploy) {
        key->clear();
        ssid->clear();
        vlan->clear();
        hidden->setChecked(false);
        security->setCurrentIndex(0);
        speed->setCurrentIndex(2);
    }
    populate((r.action == Action::Move || r.action == Action::Deploy)
                 ? p.group
                 : (r.action == Action::Cleanup || r.action == Action::Restore ? p.original : r.source));
}

void RoomPanel::manageOrders() {
    if (task)
        return;
    QDialog dialog(this);
    dialog.setWindowTitle("Manage orders");
    dialog.resize(690, 420);
    auto *layout = new QVBoxLayout(&dialog);
    layout->addWidget(label(mode->text(), "secondary"));
    auto *filter = field("filterOrders", "Filter customer, group or SSID");
    filter->setAccessibleName("Find order");
    layout->addWidget(filter);
    auto *list = new QTreeWidget;
    list->setObjectName("orderList");
    list->setRootIsDecorated(false);
    list->setHeaderLabels({"Customer", "AP group", "APs", "Customer WLANs"});
    list->setColumnWidth(0, 125);
    list->setColumnWidth(1, 212);
    list->setColumnWidth(2, 50);
    layout->addWidget(list, 1);
    QMap<QString, int> counts;
    for (const auto &a : state.aps)
        ++counts[a.group];
    for (auto i = state.groups.cbegin(); i != state.groups.cend(); ++i) {
        const auto name = i.key(), owner = customerFor(name);
        if (!digi(name) && owner.isEmpty())
            continue;
        QMap<QString, QStringList> orders;
        if (!owner.isEmpty())
            orders.insert(owner, {});
        for (const auto &w : i->wlans) {
            const auto verified = ownerOf(state, name, w);
            if (!verified.isEmpty())
                orders[verified] << state.ssids.value(w);
        }
        for (auto it = orders.begin(); it != orders.end(); ++it) {
            it->sort();
            auto *row = new QTreeWidgetItem(list, {it.key(), name, QString::number(counts.value(name)),
                                                   it->isEmpty() ? "No verified WLANs" : it->join(", ")});
            row->setToolTip(3, row->text(3));
        }
    }
    auto *hint = label(list->topLevelItemCount() ? "Verify the customer and group before restoring APs."
                                                 : "No ACS orders found in this inventory.");
    layout->addWidget(hint);
    auto *box = new QDialogButtonBox(QDialogButtonBox::Open | QDialogButtonBox::Cancel);
    layout->addWidget(box);
    box->button(QDialogButtonBox::Open)->setEnabled(false);
    connect(filter, &QLineEdit::textChanged, &dialog, [list](QString text) {
        list->setCurrentItem(nullptr);
        for (int i = 0; i < list->topLevelItemCount(); ++i) {
            auto *row = list->topLevelItem(i);
            row->setHidden(!(row->text(0) + " " + row->text(1) + " " + row->text(3))
                                .contains(text, Qt::CaseInsensitive));
        }
    });
    connect(list, &QTreeWidget::currentItemChanged, &dialog, [box](QTreeWidgetItem *item) {
        box->button(QDialogButtonBox::Open)->setEnabled(item && !item->isHidden());
    });
    connect(list, &QTreeWidget::itemDoubleClicked, &dialog, &QDialog::accept);
    connect(box, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted || !list->currentItem() || list->currentItem()->isHidden())
        return;
    auto *item = list->currentItem();
    query->clear();
    roomSearch = {};
    key->clear();
    ssid->clear();
    vlan->clear();
    group->setCurrentIndex(group->findData(item->text(1)));
    customer->setText(item->text(0));
    display();
}

#ifndef ACS_ROOM_CHECKS
void RoomPanel::run(bool write, Request r) {
    if (task || !state.ready() || (write && (!server.canDeploy() || !plan(state, r).valid())))
        return;
    QDialog dialog(this);
    dialog.setWindowTitle(write ? "Confirm live deployment" : "Read Towers inventory");
    auto *layout = new QFormLayout(&dialog);
    layout->addRow(label(server.host + "  /  " + server.node));
    auto *user = field("inventoryUser", {});
    auto *password = field("inventoryPassword", {});
    configurePasswordField(password, PasswordKind::Controller);
    layout->addRow("User", user);
    layout->addRow("Password", password);
    auto *box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    box->button(QDialogButtonBox::Ok)
        ->setText(!write                             ? "Read inventory"
                  : r.action == Action::Cleanup      ? "Delete ACS group"
                  : r.action == Action::Deploy       ? "Create and reboot"
                  : r.action == Action::DirectDetach ? "Detach WLAN"
                                                     : "Deploy to Towers");
    box->button(QDialogButtonBox::Ok)
        ->setProperty("destructive",
                      write && (r.action == Action::Cleanup || r.action == Action::DirectDetach ||
                                r.action == Action::Remove));
    box->button(QDialogButtonBox::Cancel)->setDefault(true);
    layout->addRow(box);
    connect(box, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted)
        return;
    auto login = server;
    login.username = user->text().trimmed();
    login.password = password->text();
    password->clear();
    startOperation(login, write, r);
}

void RoomPanel::startOperation(const Session &login, bool write, Request r) {
    auto result = std::make_shared<Result>();
    emptyState->setEnabled(false);
    emptyDetails->setStyleSheet({});
    quickActions->setEnabled(false);
    actionBar->setEnabled(false);
    read->setEnabled(false);
    refreshButton->setEnabled(false);
    orders->setEnabled(false);
    editor->setEnabled(false);
    emptyTitle->setText("Reading Wynn Towers inventory…");
    emptyDetails->hide();
    mode->setText(write ? "LIVE   Checking assignments..." : "Reading controller inventory...");
    if (!write)
        setMessage({});
    const auto change = write ? plan(state, r) : Plan{};
    auto report = [this](QString status) {
        QMetaObject::invokeMethod(
            this,
            [this, status] {
                mode->setText(status);
            },
            Qt::QueuedConnection);
    };
    task = QThread::create([login, r, write, result, report, prior = state] {
        *result = write ? execute(login, prior, r, report) : refresh(login, report);
    });
    connect(task, &QThread::finished, this, [this, result, r, write, change] {
        task->deleteLater();
        task = nullptr;
        emptyState->setEnabled(true);
        editor->setEnabled(true);
        state = result->ok ? result->inventory : Snapshot();
        for (auto it = observed.begin(); it != observed.end();) {
            if (original(state.aps.value(it.key()).group) != it.value())
                it = observed.erase(it);
            else
                ++it;
        }
        key->clear();
        if (write && result->ok)
            afterChange(r, change);
        else {
            ssid->clear();
            customer->clear();
            query->clear();
            roomSearch = {};
            populate();
        }
        if (!result->ok)
            signInError(result->message, write);
        else if (!write)
            focusSearch();
        if (write && !result->ok)
            QMessageBox::warning(this, "Towers change stopped", result->message);
        if (write && result->ok)
            setMessage(r.action == Action::Cleanup ? "Cleanup verified. Removed " + change.group + "."
                                                   : "Change verified. " + message->text());
        else if (!result->ok)
            setMessage(result->message, true);
    });
    task->start();
}
#endif
