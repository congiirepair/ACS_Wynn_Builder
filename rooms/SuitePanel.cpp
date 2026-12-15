#include "SuitePanel.h"
#include "PasswordField.h"
#include <QtWidgets>
#include <algorithm>
using namespace Rooms;

namespace {
QLabel *label(QString text,QString style={}) {
    auto *l=new QLabel(text);
    l->setTextFormat(Qt::PlainText);
    if (!style.isEmpty()) l->setObjectName(style);
    return l;
}
QLineEdit *field(QString name,QString placeholder) {
    auto *e=new QLineEdit;
    e->setObjectName(name);
    e->setPlaceholderText(placeholder);
    return e;
}
void input(QGridLayout *grid,int row,int column,QString title,QWidget *field) {
    auto *l=label(title);
    l->setBuddy(field);
    grid->addWidget(l,row,column);
    grid->addWidget(field,row+1,column);
}
}

namespace {
class RoomWindow final : public QDialog {
public:
    RoomPanel *panel;
    RoomWindow(QWidget *parent,const QString &host,const QString &node):QDialog(parent) {
        setObjectName("roomWindow");
        setWindowTitle("Wynn Towers | Room WiFi");
        setWindowFlag(Qt::WindowMaximizeButtonHint);
        resize(478,362);
        auto *layout=new QVBoxLayout(this);
        layout->setContentsMargins(0,0,0,0);
        panel=new RoomPanel(host,node,this);
        layout->addWidget(panel);
    }
    void showEvent(QShowEvent *event) override {
        QDialog::showEvent(event);
        panel->focusSearch();
    }
    void reject() override { if (!panel->working()) QDialog::reject(); }
    void closeEvent(QCloseEvent *event) override {
        if (panel->working()) event->ignore(); else QDialog::closeEvent(event);
    }
};
}

void showRoomSuite(QWidget *parent,const QString &host,const QString &node) {
    auto *dialog=static_cast<RoomWindow*>(parent->findChild<QDialog*>("roomWindow"));
    if (!dialog) dialog=new RoomWindow(parent,host,node);
    dialog->exec();
    dialog->panel->endSession();
}

RoomPanel::RoomPanel(QString host,QString node,QWidget *parent):QWidget(parent) {
    server.host=host;
    server.node=node;
    setObjectName("roomPanel");
    setStyleSheet(R"(
      QTreeWidget#roomList {padding:0; border:1px solid #36414e; background:#14191f;}
      QHeaderView {background:#242b34; border:0;}
      QHeaderView::section {background:#242b34; color:#c5d2e0; padding:5px 3px; border:0;}
      QTreeWidget#roomList::item {height:30px; padding:1px 2px;}
      QLabel#location {color:#90c5ff; font-weight:600; font-size:14px;}
      QWidget#orderForm,QScrollArea#orderScroll {background:#14191f; border:none;}
      QPushButton#readInventory:enabled, QPushButton#reviewOrder:enabled {background:#86c1ff;color:#102339;border:1px solid #86c1ff;}
      QPushButton#readInventory:enabled:hover, QPushButton#reviewOrder:hover {background:#afd7ff;}
      QLabel#signInTitle {color:#f2f5fa; font-weight:600; font-size:19px;}
      QLineEdit#signInUsername,QLineEdit#signInPassword {min-height:24px;}
      QPushButton#reviewOrder:focus {border-color:white;}
    )");
    auto *root=new QVBoxLayout(this);
    root->setSpacing(0); root->setContentsMargins(0,0,0,0);
    auto *bar=new QHBoxLayout;
    bar->setContentsMargins(20,8,20,10); bar->setSpacing(8);
    bar->addWidget(label("Room WiFi","panelTitle"));
    bar->addSpacing(8);
    mode=label(server.host,"secondary");
    mode->setWordWrap(true);
    bar->addWidget(mode,1);
    read=new QPushButton("Sign in");
    read->setAutoDefault(false);
    read->setEnabled(false);
    read->setObjectName("readInventory");
    read->setToolTip("Read current AP assignments and WLAN associations. No controller changes.");
    orders=new QPushButton("Manage orders",this);
    orders->setObjectName("manageOrders");
    refreshButton=new QPushButton("Refresh inventory");
    connect(refreshButton,&QPushButton::clicked,this,[this]{run(false);});
    bar->addWidget(orders); bar->addWidget(refreshButton);
    connect(orders,&QPushButton::clicked,this,[this]{manageOrders();});
    root->addLayout(bar);
    emptyState=new QWidget;
    auto *emptyLayout=new QVBoxLayout(emptyState);
    emptyLayout->setContentsMargins(26,8,26,24);
    emptyLayout->setSpacing(8);
    emptyLayout->addStretch();
    auto *fields=new QWidget;
    fields->setFixedWidth(356);
    auto *signIn=new QGridLayout(fields);
    signIn->setContentsMargins(0,0,0,0);
    signIn->setVerticalSpacing(6);
    emptyTitle=label("Sign in to Wynn Towers","signInTitle");
    signIn->addWidget(emptyTitle,0,0);
    emptyDetails=label("Signing in loads rooms, AP groups and WLANs.","secondary");
    emptyDetails->setWordWrap(true);
    emptyDetails->setMinimumHeight(36);
    signIn->addWidget(emptyDetails,1,0);
    loginUser=field("signInUsername",{});
    loginPassword=field("signInPassword",{});
    configurePasswordField(loginPassword,PasswordKind::Controller);
    input(signIn,2,0,"Username",loginUser);
    input(signIn,4,0,"Password",loginPassword);
    auto *actions=new QHBoxLayout;
    actions->setContentsMargins(0,14,0,0);
    auto *cancel=new QPushButton("Cancel");
    cancel->setObjectName("cancelSignIn");
    cancel->setAutoDefault(false);
    actions->addStretch();
    actions->addWidget(cancel);
    read->setMinimumWidth(112);
    actions->addWidget(read);
    signIn->addLayout(actions,6,0);
    emptyLayout->addWidget(fields,0,Qt::AlignHCenter);
    emptyLayout->addStretch();
    connect(cancel,&QPushButton::clicked,this,[this]{ window()->close(); });
    const auto validate=[this]{
        read->setEnabled(!task && !loginUser->text().trimmed().isEmpty() && !loginPassword->text().isEmpty());
    };
    connect(loginUser,&QLineEdit::textChanged,this,validate);
    connect(loginPassword,&QLineEdit::textChanged,this,validate);
    connect(loginUser,&QLineEdit::returnPressed,this,[this]{loginPassword->setFocus();});
    connect(loginPassword,&QLineEdit::returnPressed,read,&QPushButton::click);
    connect(read,&QPushButton::clicked,this,[this]{
        if (task || state.ready() || loginUser->text().trimmed().isEmpty() || loginPassword->text().isEmpty()) return;
        auto login=server;
        login.username=loginUser->text().trimmed();
        login.password=loginPassword->text();
        loginPassword->clear();
        startOperation(login,false,{});
    });
    root->addWidget(emptyState,1);
    editor=new QWidget;
    auto *columns=new QHBoxLayout(editor);
    columns->setContentsMargins(0,0,0,0); columns->setSpacing(0);
    root->addWidget(editor,1);
    auto *left=new QVBoxLayout;
    left->setContentsMargins(20,8,16,10);
    left->setSpacing(8);
    auto *find=new QHBoxLayout;
    query=field("roomSearch","Rooms, e.g. 601, 60601 or 601-603");
    query->setAccessibleName("Room numbers");
    query->setClearButtonEnabled(true);
    query->setMaxLength(1024);
    auto *lookup=new QPushButton("Find rooms");
    find->addWidget(query,1); find->addWidget(lookup);
    officeButton=new QPushButton("ACS Office");
    officeButton->setObjectName("officeButton");
    officeButton->setToolTip("Show all APs in ACS_Office, including those without room numbers");
    find->addWidget(officeButton);
    left->addLayout(find);
    matches=label("","secondary"); matches->setWordWrap(true);
    left->addWidget(matches);
    table=new QTreeWidget;
    table->setObjectName("roomList");
    table->setAccessibleName("Room access points");
    table->setHeaderLabels({"Room","Access point","Current group","Status"});
    table->setRootIsDecorated(false);
    table->setUniformRowHeights(true);
    table->header()->setStretchLastSection(false);
    table->setColumnWidth(0,82); table->setColumnWidth(1,202);
    table->header()->setSectionResizeMode(2,QHeaderView::Stretch);
    table->setColumnWidth(3,68);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    left->addWidget(table,1);
    auto *choice=new QHBoxLayout;
    count=label("","secondary");
    choice->addWidget(count,1);
    selectAll=new QPushButton("Select all");
    selectAll->setObjectName("roomSelectAll");
    selectAll->setToolTip("Select all online APs eligible to move in the chosen group.");
    choice->addWidget(selectAll);
    left->addLayout(choice);
    assignment=label("","secondary");
    assignment->setObjectName("roomAssignment");
    assignment->setWordWrap(true);
    assignment->setTextInteractionFlags(Qt::TextSelectableByMouse);
    left->addWidget(assignment);
    left->insertWidget(1,label("AP group"));
    group=new QComboBox; group->setObjectName("roomGroup");
    group->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    group->setAccessibleName("Source or existing group");
    left->insertWidget(2,group);
    inventory=label("","secondary");
    inventory->setWordWrap(true);
    inventory->setMinimumHeight(40);
    left->addWidget(inventory);
    columns->addLayout(left,3);
    auto *panel=new QFrame; panel->setObjectName("outputPanel");
    auto *right=new QVBoxLayout(panel);
    right->setSpacing(6); right->setContentsMargins(0,0,0,0);
    auto *scroll=new QScrollArea;
    scroll->setObjectName("orderScroll"); scroll->setWidgetResizable(true);
    form=new QWidget; form->setObjectName("orderForm");
    auto *details=new QVBoxLayout(form); details->setContentsMargins(18,10,18,2); details->setSpacing(6);
    details->addWidget(label("What do you want to do?","panelTitle"));
    customer=field("orderCustomer","1–16 letters, digits or hyphens");
    customer->setAccessibleName("Customer Name");
    customer->setToolTip("Use a short customer name to create the group name.");
    details->addWidget(customer);
    target=label("","location"); target->setWordWrap(true);
    details->addWidget(target);
    operation=new QComboBox; operation->setObjectName("roomAction");
    operation->setAccessibleName("Action");
    details->insertWidget(1,operation);
    codeLabel=label("Customer Name");
    codeLabel->setBuddy(customer);
    details->insertWidget(2,codeLabel);
    locationLabel=label("Destination group");
    officeDest=new QComboBox;
    officeDest->setObjectName("officeDestination");
    locationLabel->setBuddy(officeDest);
    details->insertWidget(2,locationLabel);
    details->insertWidget(3,officeDest);
    networks=new QWidget;
    auto *grid=new QGridLayout(networks);
    grid->setContentsMargins(0,3,0,0); grid->setVerticalSpacing(4); grid->setHorizontalSpacing(8);
    ssid=field("orderSSID","Broadcast name");
    vlan=field("orderVlan","Optional");
    vlan->setValidator(new QIntValidator(1,4094,this));
    key=field("orderKey","8-63 characters");
    configurePasswordField(key,PasswordKind::Wifi);
    speed=new QComboBox; speed->addItems(roles()); speed->setCurrentIndex(2);
    security=new QComboBox; security->addItems({"WPA2-PSK","Open","Splash page"});
    hidden=new QCheckBox("Hide SSID");
    input(grid,0,0,"SSID",ssid); input(grid,0,1,"VLAN",vlan);
    input(grid,2,0,"Security",security); input(grid,2,1,"User role",speed);
    input(grid,4,0,"Passphrase",key); grid->addWidget(hidden,5,1);
    grid->setColumnStretch(0,1); grid->setColumnStretch(1,1);
    details->addWidget(networks);
    profile=new QComboBox; profile->setObjectName("roomProfiles"); profile->setAccessibleName("Customer WLAN to remove");
    details->addWidget(profile);
    context=label("","secondary"); context->setWordWrap(true);
    context->setTextInteractionFlags(Qt::TextSelectableByMouse);
    details->addWidget(context);
    message=label(""); message->setWordWrap(true);
    message->setMaximumHeight(78);
    details->addStretch();
    scroll->setWidget(form);
    right->addWidget(scroll,1);
    buttons=new QWidget;
    auto *foot=new QVBoxLayout(buttons); foot->setContentsMargins(18,4,18,14); foot->setSpacing(8);
    foot->addWidget(message);
    review=new QPushButton("Review change"); review->setObjectName("reviewOrder");
    foot->addWidget(review);
    right->addWidget(buttons);
    panel->setMinimumWidth(352);
    columns->addWidget(panel,2);

    connect(officeButton,&QPushButton::clicked,this,[this]{
        query->clear(); found.clear();
        group->setCurrentIndex(group->findData(officeGroup));
        operation->setCurrentIndex(operation->findData(int(Action::OfficeAdd)));
    });
    connect(officeDest,&QComboBox::currentIndexChanged,this,[this]{describe();});
    connect(lookup,&QPushButton::clicked,this,[this]{search();});
    connect(query,&QLineEdit::returnPressed,this,[this]{search();});
    connect(query,&QLineEdit::textChanged,this,[this] {
        found.clear();
        group->setCurrentIndex(0);
        display();
        matches->setText("Find rooms or choose a group below to see its APs.");
    });
    connect(group,&QComboBox::currentIndexChanged,this,[this] {
        key->clear(); ssid->clear(); vlan->clear();
        { QSignalBlocker guard(customer); customer->clear(); }
        if (found.isEmpty() && group->currentIndex()>0) {
            QSignalBlocker guard(query); query->clear();
        }
        display();
    });
    connect(customer,&QLineEdit::textChanged,this,[this]{ options(); });
    connect(operation,&QComboBox::currentIndexChanged,this,[this]{
        key->clear(); ssid->clear(); vlan->clear(); describe();
    });
    connect(security,&QComboBox::currentTextChanged,this,[this](QString text){
        key->setEnabled(text=="WPA2-PSK");
        if (!key->isEnabled()) key->clear();
    });
    connect(table,&QTreeWidget::currentItemChanged,this,[this]{describe();});
    connect(table,&QTreeWidget::itemChanged,this,[this](QTreeWidgetItem *item){
        auto src=group->currentData().toString();
        if ((src==officeGroup || original(src)==officeGroup) && item->checkState(0)==Qt::Checked) {
            QSignalBlocker block(table);
            for (int i=0;i<table->topLevelItemCount();++i) {
                auto *other=table->topLevelItem(i);
                if (other!=item && other->checkState(0)==Qt::Checked) other->setCheckState(0,Qt::Unchecked);
            }
            table->setCurrentItem(item);
        }
        describe();
    });
    connect(selectAll,&QPushButton::clicked,this,[this]{
        bool check=false;
        for (int i=0;i<table->topLevelItemCount();++i) {
            auto *row=table->topLevelItem(i);
            if ((row->flags() & Qt::ItemIsUserCheckable) && row->checkState(0)!=Qt::Checked) {
                check=true;
                break;
            }
        }
        QSignalBlocker guard(table);
        for (int i=0;i<table->topLevelItemCount();++i) {
            auto *item=table->topLevelItem(i);
            if (item->flags() & Qt::ItemIsUserCheckable)
                item->setCheckState(0,check?Qt::Checked:Qt::Unchecked);
        }
        describe();
    });
    connect(review,&QPushButton::clicked,this,[this]{preview();});
    populate();
}

RoomPanel::~RoomPanel() {
    if (task) { task->requestInterruption(); task->wait(); }
}
void RoomPanel::focusSearch() {
    if (!state.ready()) { loginUser->setFocus(); return; }
    query->setFocus(); query->selectAll();
}

void RoomPanel::endSession() {
    loginUser->clear(); loginPassword->clear();
    key->clear(); ssid->clear(); vlan->clear(); customer->clear();
    security->setCurrentIndex(0); speed->setCurrentIndex(2); hidden->setChecked(false);
    observed.clear(); found.clear(); state={};
    query->clear();
    emptyTitle->setText("Sign in to Wynn Towers");
    emptyDetails->setText("Signing in loads rooms, AP groups and WLANs.");
    emptyDetails->setStyleSheet({});
    populate();
    window()->setWindowState(Qt::WindowNoState);
    window()->resize(478,362);
}

void RoomPanel::signInError(const QString &text,bool write) {
    emptyTitle->setText(write?"Deployment stopped":"Sign in to Wynn Towers");
    emptyDetails->setStyleSheet("color:#ffafa3;");
    emptyDetails->setText(text);
    if (loginUser->text().trimmed().isEmpty()) loginUser->setFocus();
    else loginPassword->setFocus();
}

void RoomPanel::setMessage(const QString &text,bool error) {
    message->setStyleSheet(error?"color:#ffafa3;":"color:#bdcbd9;");
    message->setText(text);
    message->setToolTip(text);
}

void RoomPanel::populate(QString preferred) {
    QSignalBlocker block(group);
    const bool ready=state.ready();
    const bool firstRead=ready && !emptyState->isHidden();
    emptyState->setVisible(!ready);
    if (firstRead) {
        loginUser->clear();
        loginPassword->clear();
    }
    editor->setVisible(ready);
    if (firstRead && !window()->isMaximized()) {
        auto *dialog=window();
        const auto area=dialog->screen()->availableGeometry();
        const auto size=QSize(1100,710).boundedTo(area.size()-QSize(24,60));
        auto center=dialog->frameGeometry().center();
        QRect rect(QPoint(),size);
        rect.moveCenter(center);
        rect.moveLeft(qBound(area.left(),rect.left(),area.right()-rect.width()+1));
        rect.moveTop(qBound(area.top()+32,rect.top(),area.bottom()-rect.height()+1));
        dialog->setGeometry(rect);
    }
    orders->setVisible(ready);
    orders->setEnabled(ready && !task);
    refreshButton->setVisible(ready);
    refreshButton->setEnabled(ready && !task);
    mode->setText(!ready ? server.host+"   ·   "+server.node :
        server.canDeploy()?"LIVE   ·   "+server.host+"   ·   "+QTime::currentTime().toString("h:mm AP"):"Controller inventory   ·   Read only");
    mode->setStyleSheet(ready?"color:#ffcb80; font-weight:600;":"color:#bdcbd9;");
    group->clear(); group->addItem("Choose a group");
    QStringList managed,base,direct;
    for (auto i=state.groups.cbegin();i!=state.groups.cend();++i) {
        if (digi(i.key())) direct<<i.key();
        else if (sources().contains(i.key())) base<<i.key();
        else if (!original(i.key()).isEmpty()) managed<<i.key();
    }
    officeButton->setEnabled(state.ready() && state.groups.contains(officeGroup));
    {
        QSignalBlocker guard(officeDest);
        officeDest->clear(); officeDest->addItem("Choose a destination group");
        for (const auto &g:managed) if (original(g)==officeGroup) officeDest->addItem(g,customerFor(g));
    }
    for (auto g:managed+base+direct) group->addItem(g,g);
    group->setCurrentIndex(qMax(0,group->findData(preferred)));
    display();
}

void RoomPanel::search() {
    QString error;
    found=roomsIn(query->text(),error);
    QSet<QString> groups;
    for (const AP &a:state.aps) if (found.contains(a.room)) groups.insert(a.group);
    QSignalBlocker block(group);
    group->setCurrentIndex(groups.size()==1?qMax(0,group->findData(*groups.begin())):0);
    display();
    if (!error.isEmpty()) setMessage(error,true);
}

void RoomPanel::display() {
    QSignalBlocker block(table);
    table->clear();
    const QString src=group->currentData().toString();
    const auto owner=customerFor(src);
    const bool office=src==officeGroup || original(src)==officeGroup;
    if (!owner.isEmpty()) { QSignalBlocker guard(customer); customer->setText(owner); }
    else if (customer->isReadOnly()) { QSignalBlocker guard(customer); customer->clear(); }
    customer->setReadOnly(!owner.isEmpty());
    QSet<QString> groups;
    QStringList missing=found;
    for (const auto &ap:state.aps) {
        if (found.isEmpty() ? (src.isEmpty() || ap.group!=src) : !found.contains(ap.room)) continue;
        missing.removeAll(ap.room);
        groups.insert(ap.group);
        auto *row=new QTreeWidgetItem(table,{ap.room.isEmpty()?QString("—"):ap.room,ap.name,ap.group,ap.up?"Online":"Offline"});
        row->setToolTip(1,ap.name); row->setToolTip(2,ap.group);
        const auto base=owner.isEmpty()?src:original(src);
        const bool canMove=ap.group==src && (office || !found.isEmpty() || !owner.isEmpty())
            && sources().contains(base) && eligible(ap,base);
        row->setData(0,Qt::UserRole,canMove);
        row->setFlags(Qt::ItemIsEnabled|Qt::ItemIsSelectable);
        if (!canMove) row->setToolTip(0,digi(ap.group)?"Direct WLAN only":"Check the AP name, group and online status");
        row->setForeground(3,QColor(ap.up?"#a5d9c1":"#ffc490"));
    }
    QString hint=office?"Office APs are listed by name. Only a move or restore requires a checkmark.":
        groups.size()>1?"Mixed groups. Choose one below and review its APs separately.":
        groups.isEmpty()?(found.isEmpty()?"Find rooms or select an existing ACS group below.":"No matching room APs."):
        digi(src)?"DigiValet applies to the whole group. AP moves are disabled.":
        src.isEmpty()?"Unrecognized group. Review with HN.":"Check the AP names and current group for this order.";
    if (!missing.isEmpty()) hint+=" Missing rooms: "+missing.mid(0,5).join(", ")+(missing.size()>5?" ...":"");
    matches->setText(hint);
    if (table->topLevelItemCount()) {
        auto *focus=table->topLevelItem(0);
        for (int i=0;i<table->topLevelItemCount();++i) {
            if (table->topLevelItem(i)->text(2)==src) { focus=table->topLevelItem(i); break; }
        }
        table->setCurrentItem(focus);
    }
    options();
}

Request RoomPanel::request() const {
    Request r;
    r.source=group->currentData().toString();
    r.customer=customer->text().trimmed();
    r.action=Action(operation->currentData().toInt());
    if (r.source==officeGroup && r.action==Action::Move) r.customer=officeDest->currentData().toString();
    if (r.action==Action::OfficeAdd) r.customer.clear();
    if (digi(r.source)) r.customer="Direct";
    r.ssid=ssid->text().trimmed(); r.security=security->currentText();
    r.vlan=vlan->text().trimmed(); r.role=speed->currentText();
    r.hidden=hidden->isChecked();
    if ((r.action==Action::Add || r.action==Action::Prepare || r.action==Action::OfficeAdd) && key->isEnabled()) r.key=key->text();
    r.profile=profile->currentData().toString();
    for (int i=0;i<table->topLevelItemCount();++i) {
        auto *row=table->topLevelItem(i);
        if (row->checkState(0)==Qt::Checked) r.selected<<row->text(1);
    }
    return r;
}

void RoomPanel::options() {
    QSignalBlocker block(operation);
    auto r=request();
    r.action=Action::Create; // Derive available tasks from the newly selected group.
    const auto dest=destination(r);
    const bool direct=digi(r.source),managed=!original(r.source).isEmpty();
    const bool exists=state.groups.contains(dest);
    const auto prior=operation->currentData();
    const auto keep=operation->property("forGroup").toString()==r.source;
    operation->setProperty("forGroup",r.source);
    operation->clear(); profile->clear();
    if (r.source==officeGroup) {
        operation->addItem("Add WLAN to all of ACS_Office",int(Action::OfficeAdd));
        operation->addItem("Create group + customer WLAN",int(Action::Prepare));
        if (officeDest->count()>1) operation->addItem("Move one AP to a customer group",int(Action::Move));
    } else if (!r.source.isEmpty()) {
        if (!direct && !exists) {
            operation->addItem("Create group + customer WLAN",int(Action::Prepare));
            operation->addItem("Create group only",int(Action::Create));
        }
        if (exists) {
            operation->addItem("Add customer WLAN",int(Action::Add));
            if (!direct) {
                if (managed) operation->addItem("Restore selected APs",int(Action::Restore));
                else operation->addItem("Move selected APs",int(Action::Move));
            }
            operation->addItem("Link unassigned WLAN",int(Action::Link));
            if (!direct) operation->addItem("Detach customer WLAN",int(Action::Remove));
            if (managed) operation->addItem("Delete empty ACS group",int(Action::Delete));
        }
    }
    if (!operation->count()) operation->addItem("Choose an AP group first",int(Action::Choose));
    if (keep && operation->findData(prior)>=0) operation->setCurrentIndex(operation->findData(prior));
    operation->setEnabled(operation->count()>1);
    describe();
}

void RoomPanel::describe() {
    auto r=request();
    const auto dest=destination(r);
    const bool direct=digi(r.source);
    const bool office=r.source==officeGroup || original(r.source)==officeGroup;
    const bool moving=r.action==Action::Move || r.action==Action::Restore;
    const bool officeMove=r.source==officeGroup && r.action==Action::Move;
    const bool officeAdd=r.action==Action::OfficeAdd;
    const bool prepare=r.action==Action::Prepare;
    const bool code=!officeAdd && !officeMove && !r.source.isEmpty() && original(r.source).isEmpty() && !direct;
    codeLabel->setVisible(code); customer->setVisible(code);
    officeDest->setVisible(officeMove); locationLabel->setVisible(officeMove);
    {
        QSignalBlocker guard(table);
        for (int i=0;i<table->topLevelItemCount();++i) {
            auto *row=table->topLevelItem(i);
            bool checked=moving && row->data(0,Qt::UserRole).toBool();
            if (checked==bool(row->flags()&Qt::ItemIsUserCheckable)) continue;
            row->setFlags(row->flags().setFlag(Qt::ItemIsUserCheckable,checked));
            row->setData(0,Qt::CheckStateRole,checked?QVariant(int(Qt::Unchecked)):QVariant());
        }
    }
    if (!moving) r.selected.clear();
    const auto focused=table->currentItem();
    QString focusBase;
    if (focused) {
        const auto ap=state.aps.value(focused->text(1));
        const auto inferred=original(ap.group);
        const auto known=observed.value(ap.name)==inferred ? inferred : QString();
        const auto base=known.isEmpty()?(inferred.isEmpty()?ap.group:inferred):known;
        const auto label=known.isEmpty()?"Original (from group code)":"Original (observed)";
        auto names=state.groups.value(base).wlans.values(); names.sort();
        const auto source=sources().contains(base) || digi(base);
        if (source) focusBase=base;
        QString info=ap.name+"   ·   "+(ap.up?"Online":"Offline");
        if (!source) info+="\nOriginal group unknown";
        else if (base!=ap.group) info+="\n"+QString(label)+"   "+base;
        info+="\n"+QString(source && base==ap.group?"Source group   ":"Current group   ")+ap.group;
        assignment->setText(info);
        assignment->setToolTip(names.join("\n"));
    }
    assignment->setVisible(focused!=nullptr);
    const auto n=r.selected.size();
    int eligibleRows=0;
    for (int i=0;i<table->topLevelItemCount();++i)
        if (table->topLevelItem(i)->flags()&Qt::ItemIsUserCheckable) ++eligibleRows;
    const int rows=table->topLevelItemCount();
    const auto total=QString::number(rows)+(rows==1?" AP":" APs");
    count->setText(total+QString("    %1 selected").arg(n));
    selectAll->setText(n && n==eligibleRows?"Clear selection":"Select all");
    selectAll->setEnabled(eligibleRows>0);
    selectAll->setVisible(moving && !office);
    if (!moving) count->setText(total+" in view");
    const bool add=r.action==Action::Add || officeAdd || prepare;
    networks->setVisible(add);
    const bool choose=r.action==Action::Remove || r.action==Action::Link;
    profile->setVisible(choose);
    if (choose) {
        QSignalBlocker guard(profile);
        const auto prior=profile->currentData();
        profile->clear();
        profile->addItem(r.action==Action::Link?"Choose an unassigned WLAN":"Choose an order WLAN");
        QSet<QString> linked;
        for (auto i=state.groups.cbegin();i!=state.groups.cend();++i) linked.unite(i->wlans);
        for (const auto &name:state.ssids.keys()) {
            const bool ok=r.action==Action::Link?(!linked.contains(name) && completeProfile(state,name)):
                (!r.customer.isEmpty() && ownerOf(state,dest,name)==r.customer);
            if (ok) profile->addItem(name,name);
        }
        profile->setCurrentIndex(qMax(0,profile->findData(prior)));
    }
    target->setVisible(!r.source.isEmpty() && !officeMove);
    target->setText(officeAdd?"All APs in ACS_Office":dest.isEmpty()?"Enter a customer name to see the new group":direct?"Direct WLAN   "+dest:
        r.action==Action::Restore?"Restore to   "+original(r.source):"Destination   "+dest);
    QStringList wlans;
    auto active=state.groups.value(r.source);
    for (auto w:active.wlans) {
        const auto owner=ownerOf(state,dest,w);
        wlans<< (owner.isEmpty()?w:owner+" / "+state.ssids.value(w));
    }
    wlans.sort();
    inventory->setText(wlans.isEmpty()?(r.source.isEmpty()?"Choose a group to see its WLANs.":"No WLANs in this group."):
        QString("%1 WLANs    %2").arg(wlans.size()).arg(wlans.mid(0,5).join(", "))+(wlans.size()>5?" ...":""));
    inventory->setToolTip(wlans.join("\n"));
    const auto base=original(r.source).isEmpty()?r.source:original(r.source);
    QStringList hotel=state.groups.value(base).wlans.values(); hotel.sort();
    QStringList reviewLines;
    if (!focusBase.isEmpty() && focusBase!=base) {
        QStringList names=state.groups.value(focusBase).wlans.values(); names.sort();
        reviewLines<<("Focused AP   ·   "+focused->text(1))<<("Source WLANs   ·   "+focusBase)<<names<<"";
    }
    if (!r.source.isEmpty()) {
        if (r.action==Action::Move || r.action==Action::Restore) {
            reviewLines<<("Current group   "+r.source);
            if (n==1) reviewLines<<"One AP will reboot and temporarily lose service.";
            else if (n>1) reviewLines<<QString("%1 APs will reboot, one at a time.").arg(n);
            reviewLines<<QString("\nSelected APs (%1)").arg(n);
            if (n) reviewLines<<r.selected;
            else reviewLines<<"No APs selected";
            reviewLines<<"";
        }
        if (prepare) reviewLines<<QString("Copy %1 from %2")
            .arg(QString::number(hotel.size())+(hotel.size()==1?" WLAN":" WLANs"),base);
        else reviewLines<<((direct || officeAdd)?"Current WLANs":"Original WLANs   ·   "+base);
        reviewLines<<hotel;
        const auto extra=state.groups.value(dest).wlans-state.groups.value(base).wlans;
        if (!extra.isEmpty()) {
            auto order=extra.values(); order.sort();
            reviewLines<<""<<"Additional WLANs"<<order;
        }
    }
    context->setText(reviewLines.join("\n"));
    context->setVisible(!reviewLines.isEmpty());
    bool inResult=found.isEmpty();
    for (int i=0;i<table->topLevelItemCount();++i)
        if (table->topLevelItem(i)->text(2)==r.source) inResult=true;
    const bool available=state.ready() && !task && inResult;
    review->setEnabled(available && !dest.isEmpty() && (officeAdd || !r.customer.isEmpty()) && (!moving || n>0));
    form->setEnabled(available || r.source.isEmpty());
    const auto verb=QMap<Action,QString>{{Action::Prepare,"group + WLAN"},{Action::OfficeAdd,"office WLAN"},
        {Action::Create,"group creation"},{Action::Add,"new WLAN"},
        {Action::Link,"WLAN link"},{Action::Remove,"WLAN removal"},{Action::Delete,"group deletion"},
        {Action::Move,"AP move"},{Action::Restore,"AP restore"}}.value(r.action);
    review->setText(!server.canDeploy()?"Preview only":
        r.source.isEmpty()?"Review changes":QString("Review ")+verb);
    if (r.source.isEmpty()) setMessage("Find a room or choose an AP group on the left.");
    else if (!inResult) setMessage("This group does not match the rooms shown. Clear the search to manage another group.",true);
    else if (officeAdd) {
        int members=0;
        for (const auto &ap:state.aps) if (ap.group==officeGroup) ++members;
        setMessage(QString("This WLAN applies to the entire group (%1), including APs that reconnect later.")
            .arg(QString::number(members)+(members==1?" AP":" APs")));
    }
    else if (prepare) setMessage("One deployment creates the group, copies the listed WLAN links and adds your new WLAN. No APs move.");
    else if (officeMove) setMessage("Choose an empty customer group and check one online AP. Only that AP will reboot.");
    else if (direct) setMessage("DigiValet only. Add or link a WLAN directly. No APs will move.");
    else if (r.action==Action::Create) setMessage("First create the group with the original WLANs. Next add a WLAN, then choose which APs to move.");
    else if (r.action==Action::Restore) setMessage("Confirm the original group with the order before restoring to "+original(r.source)+".");
    else if (r.action==Action::Move) setMessage("Check each AP before continuing. Selected APs reboot one at a time.");
    else if (r.action==Action::Delete) setMessage("Remove only a verified ACS group with no assigned APs or remaining customer WLANs.");
    else if (r.action==Action::Remove) setMessage("Confirm ACS ownership. Only the group association will be removed.");
    else if (r.action==Action::Link) setMessage("Only unassigned WLANs with five matching profiles are listed.");
    else setMessage("This adds a WLAN to the destination group. APs stay in their current groups.");
}

void RoomPanel::preview() {
    auto r=request();
    auto p=plan(state,r);
    if (!p.valid()) { setMessage(p.error,true); return; }
    const bool moving=r.action==Action::Move || r.action==Action::Restore;
    const bool canApply=server.canDeploy();
    QDialog dialog(this); dialog.setWindowTitle("Review order"); dialog.resize(510,370);
    auto *layout=new QVBoxLayout(&dialog);
    layout->addWidget(label(p.summary,"panelTitle"));
    auto *steps=new QPlainTextEdit;
    steps->setReadOnly(true);
    steps->setPlainText(p.operations.join("\n"));
    layout->addWidget(steps,1);
    auto *hint=label(canApply?"LIVE   "+server.host+"   "+server.node:"Read-only controller. Changes are disabled.");
    hint->setWordWrap(true); layout->addWidget(hint);
    auto *box=new QDialogButtonBox(QDialogButtonBox::Cancel);
    if (canApply) {
        auto *apply=box->addButton(moving?"Move and reboot":
            r.action==Action::Prepare?"Create group + WLAN":r.action==Action::OfficeAdd?"Add to ACS_Office":"Apply to Towers",
            QDialogButtonBox::AcceptRole);
        apply->setObjectName("confirmOrder");
        auto *confirm=new QCheckBox(r.action==Action::OfficeAdd?"I want this WLAN on every AP in ACS_Office.":
            r.action==Action::Prepare?"I verified the new group, copied WLANs and customer WLAN.":moving?"I verified each AP, its original group and the reboot impact.":
            r.action==Action::Remove || r.action==Action::Link?"I verified ACS owns this WLAN and the selected destination.":
            "I verified the order, group and listed changes.");
        confirm->setObjectName("verifyOrder");
        layout->addWidget(confirm);
        apply->setEnabled(false);
        connect(confirm,&QCheckBox::toggled,apply,&QPushButton::setEnabled);
    }
    layout->addWidget(box);
    box->button(QDialogButtonBox::Cancel)->setDefault(true);
    connect(box,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
    connect(box,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    if (dialog.exec()!=QDialog::Accepted || !canApply) return;
    auto *confirmation=dialog.findChild<QCheckBox*>("verifyOrder");
    if (!confirmation || !confirmation->isChecked()) return;
    run(true,r);
}

void RoomPanel::afterChange(const Request &r,const Plan &p) {
    if (r.action==Action::Move) for (const auto &name:r.selected) observed[name]=p.original;
    if (r.action==Action::Restore) for (const auto &name:r.selected) observed.remove(name);
    if (r.action==Action::Add || r.action==Action::OfficeAdd || r.action==Action::Prepare) {
        key->clear(); ssid->clear(); vlan->clear(); hidden->setChecked(false);
        security->setCurrentIndex(0); speed->setCurrentIndex(2);
    }
    populate(r.action==Action::Move?p.group:(r.action==Action::Delete||r.action==Action::Restore?p.original:r.source));
    if ((r.action==Action::Add || r.action==Action::Link || r.action==Action::Prepare)
        && !digi(r.source) && original(r.source).isEmpty()) {
        if (r.source==officeGroup) officeDest->setCurrentIndex(officeDest->findData(r.customer));
        operation->setCurrentIndex(operation->findData(int(Action::Move)));
    }
}

void RoomPanel::manageOrders() {
    if (task) return;
    QDialog dialog(this);
    dialog.setWindowTitle("Manage orders"); dialog.resize(690,420);
    auto *layout=new QVBoxLayout(&dialog);
    layout->addWidget(label(mode->text(),"secondary"));
    auto *filter=field("filterOrders","Filter customer, group or SSID");
    filter->setAccessibleName("Find order");
    layout->addWidget(filter);
    auto *list=new QTreeWidget;
    list->setObjectName("orderList"); list->setRootIsDecorated(false);
    list->setHeaderLabels({"Customer","AP group","APs","Customer WLANs"});
    list->setColumnWidth(0,125); list->setColumnWidth(1,212); list->setColumnWidth(2,50);
    layout->addWidget(list,1);
    QMap<QString,int> counts;
    for (const auto &a:state.aps) ++counts[a.group];
    for (auto i=state.groups.cbegin();i!=state.groups.cend();++i) {
        const auto name=i.key(), owner=customerFor(name);
        if (!digi(name) && owner.isEmpty()) continue;
        QMap<QString,QStringList> orders;
        if (!owner.isEmpty()) orders.insert(owner,{});
        for (const auto &w:i->wlans) {
            const auto verified=ownerOf(state,name,w);
            if (!verified.isEmpty()) orders[verified]<<state.ssids.value(w);
        }
        for (auto it=orders.begin();it!=orders.end();++it) {
            it->sort();
            auto *row=new QTreeWidgetItem(list,{it.key(),name,QString::number(counts.value(name)),it->isEmpty()?"No verified WLANs":it->join(", ")});
            row->setToolTip(3,row->text(3));
        }
    }
    auto *hint=label(list->topLevelItemCount()?"Verify the customer and group before restoring APs.":"No ACS orders found in this inventory.");
    layout->addWidget(hint);
    auto *box=new QDialogButtonBox(QDialogButtonBox::Open|QDialogButtonBox::Cancel);
    layout->addWidget(box);
    box->button(QDialogButtonBox::Open)->setEnabled(false);
    connect(filter,&QLineEdit::textChanged,&dialog,[list](QString text) {
        list->setCurrentItem(nullptr);
        for (int i=0;i<list->topLevelItemCount();++i) {
            auto *row=list->topLevelItem(i);
            row->setHidden(!(row->text(0)+" "+row->text(1)+" "+row->text(3)).contains(text,Qt::CaseInsensitive));
        }
    });
    connect(list,&QTreeWidget::currentItemChanged,&dialog,[box](QTreeWidgetItem *item) {
        box->button(QDialogButtonBox::Open)->setEnabled(item && !item->isHidden());
    });
    connect(list,&QTreeWidget::itemDoubleClicked,&dialog,&QDialog::accept);
    connect(box,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
    connect(box,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    if (dialog.exec()!=QDialog::Accepted || !list->currentItem() || list->currentItem()->isHidden()) return;
    auto *item=list->currentItem();
    query->clear(); found.clear(); key->clear(); ssid->clear(); vlan->clear();
    group->setCurrentIndex(group->findData(item->text(1)));
    customer->setText(item->text(0)); display();
}

#ifndef ACS_ROOM_CHECKS
void RoomPanel::run(bool write,Request r) {
    if (task || !state.ready() || (write && (!server.canDeploy() || !plan(state,r).valid()))) return;
    QDialog dialog(this);
    dialog.setWindowTitle(write?"Confirm live deployment":"Read Towers inventory");
    auto *layout=new QFormLayout(&dialog);
    layout->addRow(label(server.host+"  /  "+server.node));
    auto *user=field("inventoryUser","Username");
    auto *password=field("inventoryPassword","Password");
    configurePasswordField(password,PasswordKind::Controller);
    layout->addRow("User",user); layout->addRow("Password",password);
    auto *notice=label(write?"Towers will be checked again before applying this change.":"Reads the AP database and effective configuration. Inventory stays in memory.");
    notice->setWordWrap(true); layout->addRow(notice);
    auto *box=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    box->button(QDialogButtonBox::Ok)->setText(write?"Deploy to Towers":"Read inventory");
    box->button(QDialogButtonBox::Cancel)->setDefault(true);
    layout->addRow(box);
    connect(box,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
    connect(box,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    if (dialog.exec()!=QDialog::Accepted) return;
    auto login=server; login.username=user->text().trimmed(); login.password=password->text();
    password->clear();
    startOperation(login,write,r);
}

void RoomPanel::startOperation(const Session &login,bool write,Request r) {
    auto result=std::make_shared<Result>();
    emptyState->setEnabled(false);
    emptyDetails->setStyleSheet({});
    read->setEnabled(false); refreshButton->setEnabled(false); orders->setEnabled(false); editor->setEnabled(false);
    emptyTitle->setText("Reading Wynn Towers inventory…");
    emptyDetails->setText("Retrieving access points, AP groups and WLANs.");
    mode->setText(write?"LIVE   Checking assignments...":"Reading controller inventory...");
    if (!write) setMessage("Reading inventory only. No changes will be sent.");
    const auto change=write?plan(state,r):Plan{};
    auto report=[this](QString status){
        QMetaObject::invokeMethod(this,[this,status]{mode->setText(status);},Qt::QueuedConnection);
    };
    task=QThread::create([login,r,write,result,report,prior=state]{
        *result=write?execute(login,prior,r,report):refresh(login,report);
    });
    connect(task,&QThread::finished,this,[this,result,r,write,change]{
        task->deleteLater(); task=nullptr;
        emptyState->setEnabled(true); editor->setEnabled(true);
        state=result->ok?result->inventory:Snapshot();
        for (auto it=observed.begin();it!=observed.end();) {
            if (original(state.aps.value(it.key()).group)!=it.value()) it=observed.erase(it);
            else ++it;
        }
        key->clear();
        if (write && result->ok) afterChange(r,change);
        else {
            ssid->clear(); customer->clear(); query->clear(); found.clear();
            populate();
        }
        if (!result->ok) signInError(result->message,write);
        else if (!write) focusSearch();
        if (write && !result->ok) QMessageBox::warning(this,"Towers change stopped",result->message);
        if (write && result->ok) setMessage("Change verified. "+message->text());
        else setMessage(result->message,!result->ok);
    });
    task->start();
}
#endif
