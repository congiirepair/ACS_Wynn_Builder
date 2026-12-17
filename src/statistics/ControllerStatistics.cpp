#include "ControllerStatistics.h"
#include "ui/PasswordField.h"
#include <QtWidgets>
#include <algorithm>
#include <memory>

namespace Statistics {
QStringList commands(const Target &target) {
    if (target.cisco)
        return {"config paging disable", "show ap join stats summary all", "show wlan summary",
                "show client summary"};
    // Deployment paths can be overridden in ap_groups.json. Only allow a
    // single absolute node selection in this read-only session.
    static const QRegularExpression selection(
        R"(\A(?:cd|change-config-node) /(?:mm|md)(?:/[A-Za-z0-9_:-][A-Za-z0-9_.:-]*)*\z)");
    if (!selection.match(target.nodeCommand).hasMatch())
        return {};
    return {"no paging", target.nodeCommand, "show ap database-summary", "show ap essid"};
}

namespace {
const auto flags = QRegularExpression::CaseInsensitiveOption | QRegularExpression::MultilineOption;
int total(const QString &text, const QString &label) {
    const QRegularExpression pattern("^[ \\t]*" + label + R"([ \t.:]+(\d{1,7})[ \t]*$)", flags);
    auto matches = pattern.globalMatch(text);
    if (!matches.hasNext())
        return -1;
    const int value = matches.next().captured(1).toInt();
    return matches.hasNext() ? -1 : value;
}

void arubaAPs(Snapshot &out, const QString &aps) {
    // AOS wraps wide tables on narrow terminals. Only the Access Points row
    // under the two leading total columns counts, never RAP or monitor rows.
    static const QRegularExpression header(R"(\bAP\s+Mode\s+Total\s+Up\s+Total\s+Down\b)", flags);
    static const QRegularExpression row(
        R"(^[ \t]*Access\s+Points\s+(\d{1,7}|\d{1,3}(?:,\d{3}){1,2})\s+(\d{1,7}|\d{1,3}(?:,\d{3}){1,2})(?=\s|$))",
        flags);
    const auto columns = header.match(aps);
    if (!columns.hasMatch())
        return;
    auto rows = row.globalMatch(aps, columns.capturedEnd());
    if (!rows.hasNext())
        return;
    const auto ap = rows.next();
    if (rows.hasNext())
        return;
    out.online = ap.captured(1).remove(',').toInt();
    out.offline = ap.captured(2).remove(',').toInt();
}

void arubaNetworks(Snapshot &out, const QString &essids) {
    const int count = total(essids, "Num ESSID");
    if (count < 0)
        return;
    const bool mbssid = essids.contains("MBSSID", Qt::CaseInsensitive);
    // AOS 8.9 inserted MBSSID Tx BSS between APs and Clients. Use the
    // separator positions so numbers and spaces in an SSID stay intact.
    const QRegularExpression columns("-{2,}");
    const QRegularExpression numeric(R"(^\d{1,7}$)");
    const QRegularExpression fallback(mbssid ? R"(^(.+?)\s+(\d{1,7})\s+\d+\s+(\d{1,7})\s+\S+\s+.+$)"
                                             : R"(^(.+?)\s+(\d{1,7})\s+(\d{1,7})\s+\S+\s+.+$)");
    QVector<int> starts;
    bool header = false;
    int sum = 0;
    for (const auto &line : essids.split('\n')) {
        const auto trimmed = line.trimmed();
        if (trimmed.startsWith("ESSID ") && line.contains("APs") && line.contains("Clients")) {
            header = true;
            continue;
        }
        if (!header || trimmed.isEmpty())
            continue;
        if (trimmed.startsWith("Num ESSID", Qt::CaseInsensitive))
            break;
        if (trimmed.startsWith("---") && starts.isEmpty()) {
            auto it = columns.globalMatch(line);
            while (it.hasNext())
                starts.append(it.next().capturedStart());
            continue;
        }
        QString name, accessPoints, clients;
        const int col = mbssid ? 3 : 2;
        if (starts.size() > col + 1) {
            auto field = [&](int i) {
                return line.mid(starts[i], starts[i + 1] - starts[i]).trimmed();
            };
            name = field(0);
            accessPoints = field(1);
            clients = field(col);
        }
        if (name.isEmpty() || !numeric.match(accessPoints).hasMatch() ||
            !numeric.match(clients).hasMatch()) {
            const auto m = fallback.match(trimmed);
            if (!m.hasMatch())
                return;
            name = m.captured(1);
            accessPoints = m.captured(2);
            clients = m.captured(3);
        }
        if (out.networks.contains(name) || sum > 10000000 - clients.toInt())
            return;
        out.networks[name] = {clients.toInt(), accessPoints.toInt(), {}};
        sum += clients.toInt();
    }
    if (count != out.networks.size())
        return;
    out.wlans = count;
    out.clients = sum;
}

void aireOS(Snapshot &out, const QString &aps, const QString &wlans, const QString &clients) {
    const auto count = total(aps, "Number of APs");
    const QRegularExpression status(R"(^\s*(?:[a-f0-9]{2}:){5}[a-f0-9]{2}\s+.*?\s+(Not +Joined|Joined)\b)",
                                    flags);
    int joined = 0, other = 0;
    auto ap = status.globalMatch(aps);
    while (ap.hasNext()) {
        if (ap.next().captured(1).startsWith("Not", Qt::CaseInsensitive))
            ++other;
        else
            ++joined;
    }
    if (count == joined + other) {
        out.online = joined;
        out.offline = other;
    }
    const int wlanCount = total(wlans, "Number of WLANs");
    const int clientCount = total(clients, "Number of Clients");
    if (wlanCount < 0 || clientCount < 0)
        return;
    QHash<int, QString> byId;
    const QRegularExpression wlan(R"(^[ \t]*(\d+)[ \t]+(.+?)[ \t]+(?:Enabled|Disabled)(?:[ \t]+.*)?$)",
                                  QRegularExpression::CaseInsensitiveOption);
    for (const auto &line : wlans.split('\n')) {
        const auto m = wlan.match(line);
        if (!m.hasMatch())
            continue;
        const int id = m.captured(1).toInt();
        auto ssid = m.captured(2).trimmed();
        const auto separator = ssid.indexOf(" / ");
        if (separator >= 0)
            ssid = ssid.mid(separator + 3).trimmed();
        if (ssid.isEmpty() || byId.contains(id))
            return;
        byId.insert(id, ssid);
        out.networks[ssid].wlanIds.append(m.captured(1));
    }
    if (wlanCount != byId.size())
        return;
    // Reduce the client table to WLAN counts only. Never carry station
    // identifiers or user names into the snapshot, UI or logs.
    const QRegularExpression client(
        R"(^[ \t]*(?:[a-f0-9]{2}:){5}[a-f0-9]{2}[ \t]+.+?[ \t]+(\d+)[ \t]+(?:Yes|No|N/A)\b)", flags);
    auto it = client.globalMatch(clients);
    int seen = 0;
    while (it.hasNext()) {
        const int id = it.next().captured(1).toInt();
        if (!byId.contains(id))
            return;
        ++out.networks[byId.value(id)].clients;
        ++seen;
    }
    if (seen != clientCount)
        return;
    out.wlans = wlanCount;
    out.clients = seen;
}
} // namespace

int databaseTotal(const QString &reply) {
    return total(reply, R"(Total[ \t]+APs)");
}

Snapshot parse(bool cisco, const QStringList &responses) {
    Snapshot result;
    if (responses.size() == 4) {
        if (cisco)
            aireOS(result, responses[1], responses[2], responses[3]);
        else {
            arubaAPs(result, responses[2]);
            arubaNetworks(result, responses[3]);
            // A partial ESSID table cannot supply a valid denominator.
            if (!result.hasNetworks())
                result.networks.clear();
            if (!result.usable())
                result.error = "Aruba returned no verifiable AP or SSID totals.";
            return result;
        }
    }
    if (!result.complete()) {
        const bool missingAP = result.online < 0;
        result = {};
        result.error = missingAP
                           ? "Couldn’t verify the access point summary."
                           : "Couldn’t reconcile the network list and client totals. Refresh to try again.";
    }
    return result;
}

namespace {
class ShareMeter final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter *p, const QStyleOptionViewItem &option, const QModelIndex &index) const override {
        QStyledItemDelegate::paint(p, option, index);
        p->save();
        const QRect track(option.rect.left() + 12, option.rect.center().y() - 3, option.rect.width() - 88,
                          6);
        p->setPen(Qt::NoPen);
        p->setBrush(QColor("#344862"));
        p->drawRoundedRect(track, 3, 3);
        const double share = index.data(Qt::UserRole).toDouble();
        if (share > 0) {
            p->setBrush(QColor("#60c6ff"));
            p->drawRoundedRect(
                QRect(track.topLeft(), QSize(qMax(2, qRound(track.width() * share / 100)), 6)), 3, 3);
        }
        p->restore();
    }
};

class Panel final : public QDialog {
public:
    QThread *worker = nullptr;
    explicit Panel(QWidget *parent) : QDialog(parent) {}
    ~Panel() override {
        if (worker) {
            worker->requestInterruption();
            worker->wait();
        }
    }
    void done(int result) override {
        if (worker)
            worker->requestInterruption();
        QDialog::done(result);
    }
};
} // namespace

void show(QWidget *parent, const QList<Target> &targets, int initial, Trust trust, Reader read,
          std::function<void()> disconnectStations) {
    Panel panel(parent);
    panel.setWindowTitle("Statistics");
    panel.setObjectName("statisticsPanel");
    auto *layout = new QVBoxLayout(&panel);
    layout->setContentsMargins(22, 18, 22, 18);
    layout->setSpacing(14);
    auto *title = new QLabel("Statistics");
    title->setObjectName("signInTitle");
    title->setAlignment(Qt::AlignCenter);
    layout->addWidget(title);
    auto *head = new QHBoxLayout;
    layout->addLayout(head);
    auto *picker = new QComboBox;
    picker->setObjectName("statisticsController");
    picker->setAccessibleName("Controller");
    for (const auto &target : targets)
        picker->addItem(target.name);
    picker->setCurrentIndex(initial);
    head->addWidget(picker, 1);
    auto *refresh = new QPushButton("Refresh");
    refresh->setObjectName("refreshStatistics");
    refresh->setAutoDefault(false);
    head->addWidget(refresh);
    auto *login = new QWidget;
    auto *form = new QFormLayout(login);
    form->setContentsMargins(0, 2, 0, 2);
    form->setVerticalSpacing(10);
    auto *reuse = new QCheckBox;
    reuse->setObjectName("statisticsUseSession");
    form->addRow(reuse);
    auto *user = new QLineEdit;
    user->setObjectName("statisticsUser");
    auto *password = new QLineEdit;
    password->setObjectName("statisticsPassword");
    configurePasswordField(password, PasswordKind::Controller);
    form->addRow("Username", user);
    form->addRow("Password", password);
    QObject::connect(reuse, &QCheckBox::toggled, &panel, [=](bool active) {
        user->setEnabled(!active);
        password->setEnabled(!active);
        if (active) {
            user->setText(targets.at(picker->currentIndex()).activeUser);
            password->clear();
        }
    });
    layout->addWidget(login);

    auto *results = new QWidget;
    auto *body = new QVBoxLayout(results);
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(14);
    auto *summary = new QFrame;
    summary->setObjectName("statisticsSummary");
    auto *metrics = new QGridLayout(summary);
    metrics->setContentsMargins(15, 12, 15, 12);
    metrics->setVerticalSpacing(3);
    QList<QLabel *> headings, values;
    for (int i = 0; i < 5; ++i) {
        auto *label = new QLabel;
        label->setObjectName("secondary");
        auto *value = new QLabel;
        value->setObjectName("statisticsValue");
        metrics->addWidget(label, 0, i);
        metrics->addWidget(value, 1, i);
        metrics->setColumnStretch(i, 1);
        headings << label;
        values << value;
    }
    body->addWidget(summary);
    auto *search = new QLineEdit;
    search->setObjectName("statisticsSearch");
    search->setPlaceholderText("Search SSIDs");
    search->setClearButtonEnabled(true);
    body->addWidget(search);
    auto *table = new QTableWidget(0, 4);
    table->setObjectName("statisticsNetworks");
    table->verticalHeader()->hide();
    table->verticalHeader()->setDefaultSectionSize(34);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setAlternatingRowColors(true);
    table->setShowGrid(false);
    table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    table->setColumnWidth(1, 108);
    table->setColumnWidth(2, 100);
    table->setColumnWidth(3, 215);
    table->setItemDelegateForColumn(3, new ShareMeter(table));
    body->addWidget(table, 1);
    layout->addWidget(results, 1);

    auto *feedback = new QLabel;
    feedback->setObjectName("statisticsStatus");
    feedback->setTextFormat(Qt::PlainText);
    feedback->setWordWrap(true);
    layout->addWidget(feedback);
    auto *footer = new QHBoxLayout;
    auto *stamp = new QLabel;
    stamp->setObjectName("secondary");
    footer->addWidget(stamp, 1);
    auto *close = new QPushButton("Close");
    close->setObjectName("closeStatistics");
    close->setAutoDefault(false);
    footer->addWidget(close);
    auto *view = new QPushButton("View statistics");
    view->setObjectName("viewStatistics");
    view->setDefault(true);
    footer->addWidget(view);
    layout->addLayout(footer);

    auto filter = [=] {
        const QString query = search->text().trimmed();
        int visible = 0;
        for (int row = 0; row < table->rowCount(); ++row) {
            const bool match = table->item(row, 0)->text().contains(query, Qt::CaseInsensitive);
            table->setRowHidden(row, !match);
            visible += match;
        }
        if (feedback->property("error").toBool())
            return;
        auto message = table->property("statisticsNotice").toString();
        if (!visible && (table->rowCount() || message.isEmpty()))
            message = table->rowCount() == 0 ? "No SSIDs reported." : "No matching SSIDs.";
        feedback->setText(message);
        feedback->setVisible(!message.isEmpty());
    };
    QObject::connect(search, &QLineEdit::textChanged, &panel, filter);
    auto resizeCentered = [&](QSize size) {
        layout->activate();
        panel.resize(size);
        if (!panel.isVisible())
            return;
        const auto area = panel.screen()->availableGeometry();
        auto frame = panel.frameGeometry();
        frame.moveCenter(parent->window()->frameGeometry().center());
        if (frame.right() > area.right())
            frame.moveRight(area.right());
        if (frame.bottom() > area.bottom())
            frame.moveBottom(area.bottom());
        panel.move(qMax(area.left(), frame.left()), qMax(area.top(), frame.top()));
    };
    auto reset = [&] {
        login->show();
        view->show();
        refresh->hide();
        results->hide();
        user->clear();
        password->clear();
        search->clear();
        table->setRowCount(0);
        stamp->clear();
        feedback->hide();
        const auto &target = targets.at(picker->currentIndex());
        const bool available = !target.ip.isEmpty();
        const bool active = target.stations && !target.activeUser.isEmpty();
        reuse->setVisible(active);
        reuse->setText("Use active Stations session");
        reuse->setChecked(active);
        user->setText(active ? target.activeUser : target.suggestedUser);
        if (!available) {
            feedback->setText("Controller address unavailable.");
            feedback->show();
        }
        view->setEnabled(available);
        if (active)
            view->setFocus();
        else if (user->text().isEmpty())
            user->setFocus();
        else
            password->setFocus();
        resizeCentered({430, panel.sizeHint().height()});
    };
    QObject::connect(picker, &QComboBox::currentIndexChanged, &panel, [&] {
        if (disconnectStations)
            disconnectStations();
        reset();
    });
    QObject::connect(close, &QPushButton::clicked, &panel, &QDialog::reject);

    auto display = [&](const Snapshot &data, const Target &target) {
        const bool cisco = target.cisco;
        const QStringList labels = {cisco ? "APs seen" : "Total APs", cisco ? "Joined" : "Online",
                                    cisco ? "Not joined" : "Offline", "Clients", cisco ? "WLANs" : "SSIDs"};
        const QList<int> numbers = {data.hasAPs() ? data.online + data.offline : -1, data.online,
                                    data.offline, data.clients, data.wlans};
        for (int i = 0; i < labels.size(); ++i) {
            headings[i]->setText(labels[i]);
            values[i]->setText(numbers[i] < 0 ? QStringLiteral("—") : QLocale().toString(numbers[i]));
        }
        search->setEnabled(data.hasNetworks());
        table->setProperty("statisticsNotice", !data.hasAPs()        ? "AP totals unavailable."
                                               : !data.hasNetworks() ? "SSID and client totals unavailable."
                                                                     : "");
        table->setHorizontalHeaderLabels({"SSID", cisco ? "WLAN IDs" : "APs", "Clients", "Client share"});
        table->setRowCount(data.networks.size());
        int row = 0;
        auto names = data.networks.keys();
        std::stable_sort(names.begin(), names.end(), [&](const QString &a, const QString &b) {
            return data.networks.constFind(a)->clients > data.networks.constFind(b)->clients;
        });
        for (const QString &name : names) {
            const auto &network = data.networks[name];
            const double percent = data.share(network.clients);
            const QString share =
                percent > 0 && percent < 0.1 ? "<0.1%" : QString::number(percent, 'f', 1) + "%";
            const QStringList cells = {name,
                                       cisco ? network.wlanIds.join(", ") : QLocale().toString(network.aps),
                                       QLocale().toString(network.clients), share};
            for (int j = 0; j < cells.size(); ++j) {
                auto *item = new QTableWidgetItem(cells[j]);
                item->setToolTip(cells[j].toHtmlEscaped());
                if (j)
                    item->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
                if (j == 3)
                    item->setData(Qt::UserRole, percent);
                table->setItem(row, j, item);
            }
            ++row;
        }
        const bool first = results->isHidden();
        login->hide();
        view->hide();
        results->show();
        refresh->show();
        const auto updated = "Updated " + QTime::currentTime().toString("h:mm:ss AP");
        stamp->setText(cisco ? updated : updated + "  ·  " + target.nodePath());
        filter();
        if (first) {
            resizeCentered({790, 540});
            search->setFocus();
        }
    };

    auto fetch = [&] {
        if (panel.worker)
            return;
        const Target target = targets.at(picker->currentIndex());
        const SignIn signIn = target.stations && reuse->isChecked()  ? SignIn::ActiveDeployment
                              : target.stations && login->isHidden() ? SignIn::Refresh
                                                                     : SignIn::Password;
        const QString username =
            signIn == SignIn::ActiveDeployment ? target.activeUser : user->text().trimmed();
        feedback->setProperty("error", true);
        feedback->show();
        if (target.ip.isEmpty() || username.isEmpty() ||
            (signIn == SignIn::Password && password->text().isEmpty())) {
            feedback->setText("Enter your controller username and password.");
            return;
        }
        QString error;
        if (signIn == SignIn::Password && password->text().contains(QRegularExpression("[\\r\\n]"))) {
            feedback->setText(
                "The password contains a line break. Check the pasted text. Nothing was sent.");
            password->setFocus();
            return;
        }
        if (signIn == SignIn::Password && !trust(&panel, target, username, &error)) {
            feedback->setText(error);
            return;
        }
        picker->setEnabled(false);
        login->setEnabled(false);
        view->setEnabled(false);
        refresh->setEnabled(false);
        feedback->setText("Reading controller…");
        auto data = std::make_shared<Snapshot>();
        auto *thread =
            QThread::create([data, read, target, username, signIn,
                             secret = signIn == SignIn::Password ? password->text() : QString()]() mutable {
                *data = read(target, username, secret, signIn);
                secret.fill(QChar::Null);
            });
        panel.worker = thread;
        thread->setParent(&panel);
        QObject::connect(thread, &QThread::finished, &panel, [&, data, target, thread, signIn] {
            panel.worker = nullptr;
            thread->deleteLater();
            picker->setEnabled(true);
            login->setEnabled(true);
            view->setEnabled(true);
            refresh->setEnabled(true);
            if (target.stations)
                password->clear();
            if (!data->usable()) {
                if (login->isHidden())
                    reset();
                if (target.stations) {
                    reuse->setChecked(false);
                    if (signIn == SignIn::ActiveDeployment)
                        reuse->hide();
                }
                feedback->setProperty("error", true);
                feedback->setText(data->error);
                feedback->show();
                password->clear();
                password->setFocus();
                return;
            }
            feedback->setProperty("error", false);
            display(*data, target);
        });
        thread->start();
    };
    QObject::connect(view, &QPushButton::clicked, &panel, fetch);
    QObject::connect(refresh, &QPushButton::clicked, &panel, fetch);
    reset();
    panel.exec();
    password->clear();
}
} // namespace Statistics
