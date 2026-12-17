#include "OrderImport.h"
#include "ui/PasswordField.h"
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QSet>
#include <QDate>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QImageReader>
#include <QLabel>
#include <QLineEdit>
#include <QMimeData>
#include <QPushButton>
#include <QRegularExpression>
#include <QThread>

namespace OrderImport {
static QDate dateFromOrder(QString date) {
    const auto parts = date.split('/');
    if (parts.size() != 3)
        return {};
    return QDate(parts[2].toInt() + (parts[2].size() == 2 ? 2000 : 0), parts[0].toInt(), parts[1].toInt());
}

// Normalize Sales labels without discarding section numbers or matching
// arbitrary words from the order.
static QString venueKey(QString s) {
    static const QRegularExpression separators(R"([\s_\-|\x{2010}-\x{2015}]+)");
    static const QRegularExpression section(R"(([a-z])\s*#?\s*([1-9][0-9]?)\.?$)");
    s = s.toCaseFolded().replace(separators, " ").simplified();
    return s.replace(section, "\\1 \\2");
}

static QStringList buyoutNames(QString venue) {
    QString key = venueKey(venue);
    key.replace(QRegularExpression(R"(\s*[&+]\s*)"), " and ");
    // Confirmed Sales wording. Expansion here does not include Encore.
    if (key == "legacy and expansion" || key == "wynn legacy and expansion" ||
        key == "wynn convention and meeting space and expansion" ||
        key == "wynn convention and meeting space and expansion buyout")
        return {"Legacy", "Expansion"};

    // For other descriptions require an explicit buyout, not just a hotel name.
    if (!key.contains(QRegularExpression(R"(\bbuy\s?outs?\b)")))
        return {};
    static const QMap<QString, QString> labels{
        {"legacy", "Legacy"},          {"wynn legacy", "Legacy"},
        {"expansion", "Expansion"},    {"wynn expansion", "Expansion"},
        {"encore", "Encore"},          {"red rock", "Red Rock"},
        {"green valley ranch", "GVR"}, {"gvr", "GVR"},
        {"durango", "Durango"}};
    key.remove(QRegularExpression(R"(\bbuy\s?outs?\b)"));
    QStringList result;
    for (const auto &part : key.split(QRegularExpression(R"(\s+and\s+|[,/])"))) {
        const auto name = labels.value(part.simplified());
        if (name.isEmpty())
            return {};
        if (!result.contains(name))
            result << name;
    }
    return result;
}

Coverage matchCoverage(const Order &order, const VenueCatalog &catalog) {
    if (order.venueUncertain)
        return {};
    QMap<QString, QSet<QString>> aliases, sections;
    QSet<QString> divided, meetingGroups;
    for (const auto &area : {"Legacy", "Expansion", "Encore"})
        for (const auto &name : catalog.buyouts.value(area))
            meetingGroups.insert(name);
    static const QRegularExpression numbered(R"(^(.+?) ([1-9][0-9]?)$)");
    static const QRegularExpression combined(R"(^(.+?)[_\s-]([1-9][0-9]?(?:\|(?:[1-9][0-9]?|Stage))+)$)",
                                             QRegularExpression::CaseInsensitiveOption);
    for (auto i = catalog.rooms.cbegin(); i != catalog.rooms.cend(); ++i) {
        if (i.key().isEmpty() || i.key().compare("default", Qt::CaseInsensitive) == 0 ||
            i.key().compare("NoAuthApGroup", Qt::CaseInsensitive) == 0)
            continue;
        for (const QString &name : {i.key(), i.value()}) {
            const QString key = venueKey(name);
            if (!key.isEmpty())
                aliases[key].insert(i.key());
            const auto part = numbered.match(key);
            if (part.hasMatch())
                divided.insert(part.captured(1));
            // Latour_1|4 covers both Latour 1 and Latour 4. Keep all
            // candidates so conflicting section lists require manual review.
            const auto group = combined.match(name);
            if (group.hasMatch()) {
                const auto base = venueKey(group.captured(1));
                divided.insert(base);
                for (const auto &section : group.captured(2).split('|'))
                    if (section.toInt() > 0)
                        sections[base + " " + section].insert(i.key());
            }
        }
    }
    Coverage result;
    auto addRooms = [&](const QString &names) {
        static const QRegularExpression separator(R"((?i)\s*[,;/+&]\s*|\s+and\s+)");
        const auto parts = aliases.contains(venueKey(names)) ? QStringList{names} : names.split(separator);
        for (const auto &part : parts) {
            const auto key = venueKey(part);
            auto candidates = aliases.value(key);
            if (candidates.isEmpty())
                candidates = sections.value(key);
            if (candidates.isEmpty()) {
                // A single unsplit meeting group can serve numbered rooms
                // (Avignon 2 -> Avignon). Never guess a partition or buyout.
                const auto match = numbered.match(key);
                if (!match.hasMatch())
                    return false;
                const auto base = match.captured(1);
                if (divided.contains(base))
                    return false;
                candidates = aliases.value(base);
                if (candidates.size() != 1 || !meetingGroups.contains(*candidates.begin()))
                    return false;
            }
            if (candidates.size() != 1)
                return false;
            if (!result.groups.contains(*candidates.begin()))
                result.groups << *candidates.begin();
        }
        return true;
    };

    // Sales may narrow a venue-wide heading in the order's room or AP field.
    // Never fall back to the heading if even one named room is unresolved.
    for (const auto &line : order.roomLabels)
        if (!addRooms(line))
            return {};
    // Unparsed notes may contain a restriction. Never infer a full buyout
    // from the heading when a note cannot be accounted for.
    for (const auto &line : order.noteLines)
        if (!addRooms(line))
            return {};
    if (!result.groups.isEmpty())
        return result;

    for (const auto &line : order.venues) {
        const auto areas = buyoutNames(line);
        if (areas.isEmpty()) {
            if (!addRooms(line))
                return {};
            continue;
        }
        for (const auto &area : areas)
            if (catalog.buyouts.value(area).isEmpty())
                return {};
        if (!result.buyouts.isEmpty() && result.buyouts != areas)
            return {};
        result.buyouts = areas;
    }
    if (!result.groups.isEmpty())
        result.buyouts.clear();
    return result;
}

// Compare actual destinations, not the spelling or order of OCR lines.
// Never combine groups from separate readings or infer a one-pass buyout.
Order reconcileScans(Order first, Order second, const VenueCatalog &catalog) {
    if (!first.error.isEmpty() && second.error.isEmpty())
        std::swap(first, second);
    first.uncertain = !second.error.isEmpty() || first.ssid != second.ssid ||
                      first.password != second.password || first.removal != second.removal ||
                      first.devices != second.devices || first.company != second.company;
    first.verifyGroup = first.verifyGroup || second.verifyGroup;
    const auto a = matchCoverage(first, catalog);
    const auto b = matchCoverage(second, catalog);
    // Some orders have additional setup notes below the password. A verified
    // single room in both headers may survive incidental text, but never
    // discard a room label, possible restriction or another known group.
    auto headerOnly = [&](const Order &reading) {
        if (!reading.roomLabels.isEmpty() || reading.venues.size() != 1)
            return Coverage{};
        static const QRegularExpression restriction(
            R"((?i)\d|[,;/+&]|\b(?:only|without|except|exclud\w*|restrict\w*|limited|not|no|and|or|buyout|hall\w*|room\w*|venue|coverage|group\w*)\b)");
        for (const auto &line : reading.noteLines) {
            if (restriction.match(line).hasMatch())
                return Coverage{};
            const auto key = " " + venueKey(line) + " ";
            for (auto it = catalog.rooms.cbegin(); it != catalog.rooms.cend(); ++it)
                if (key.contains(" " + venueKey(it.key()) + " ") ||
                    key.contains(" " + venueKey(it.value()) + " "))
                    return Coverage{};
        }
        Order header;
        header.venues = reading.venues;
        return matchCoverage(header, catalog);
    };
    if ((!a.matched() || !b.matched()) && (!first.noteLines.isEmpty() || !second.noteLines.isEmpty())) {
        const auto left = a.matched() ? a : headerOnly(first);
        const auto right = b.matched() ? b : headerOnly(second);
        if (left.groups.size() == 1 && left.groups == right.groups) {
            if (!a.matched())
                first.noteLines.clear();
            first.verifyGroup = true;
            return first;
        }
    }
    const auto same = [](QStringList left, QStringList right) {
        left.sort();
        right.sort();
        return left == right;
    };
    if (same(a.groups, b.groups) && same(a.buyouts, b.buyouts))
        return first;

    // An unreadable title in one pass must not discard a unique room from
    // the other. Explicit conflicting rooms or restrictive notes still win.
    const auto singleRoom = [](const Coverage &found, const Coverage &other, const Order &unread) {
        return found.groups.size() == 1 && found.buyouts.isEmpty() && !other.matched() &&
               unread.roomLabels.isEmpty() && unread.noteLines.isEmpty() && unread.venues.size() <= 1 &&
               !unread.venues.join(" ").contains(
                   QRegularExpression(R"((?i)[,;/+&]|\b(?:except|exclude|without|buyout|and)\b)"));
    };
    if ((first.number.isEmpty() || second.number.isEmpty() || first.number == second.number) &&
        (singleRoom(a, b, second) || singleRoom(b, a, first))) {
        if (!a.matched()) {
            first.venues = second.venues;
            first.roomLabels = second.roomLabels;
            first.noteLines = second.noteLines;
        }
        first.verifyGroup = true;
        return first;
    }
    first.venueUncertain = true;
    first.conflictingGroups = a.groups + b.groups;
    first.conflictingGroups.removeDuplicates();
    return first;
}

static void readVenue(Order &out, const QString &line, bool inNotes, bool titleExpected) {
    static const QRegularExpression sensitive(
        R"((?i)@|\b(?:SSID|password|passphrase|PSK|e-?mail|contact|csr|phone)\b)");
    if (sensitive.match(line).hasMatch())
        return;
    // A crop may include a time field after Notes. Ignore only complete
    // metadata lines, never a time followed by a room or a restriction.
    static const QRegularExpression timeField(
        R"((?i)^(?:setup|install|start|end|removal|teardown)\s*(?:time)?\s*[:=]\s*\d{1,2}:\d{2}(?:\s*[ap]m)?$)");
    if (timeField.match(line).hasMatch())
        return;
    static const QRegularExpression room(
        R"((?i)^(?:please\s+)?(?:use\s+)?(?:AP[\s_-]*groups?|rooms?|meeting rooms?)\s*(?:[:=#-]\s*|\s+)(.+)$)");
    static const QRegularExpression venue(R"((?i)^(?:location|venue|coverage)\s*[:=]\s*(.+)$)");
    static const QRegularExpression title(
        R"(^([^:]+?)(?:\s+[-\x{2010}-\x{2015}]\s*|\s*[-\x{2010}-\x{2015}]\s+|\s*[\x{2013}\x{2014}]\s*)(.+)$)");
    static const QRegularExpression bareRoom(R"((?i)^[a-z][a-z.' -]{1,48}[\s_#-]*[1-9][0-9]?\.?$)");
    static const QRegularExpression service(
        R"((?i)(?::|\s*\||\s+[-\x{2013}\x{2014}])\s*(?:(?:staff|event|guest|private|dedicated|custom)\s+)?(?:wi[\s-]?fi|wireless|wlan)(?:\s+internet)?\b\s*$)");
    static const QRegularExpression trailingRoom(R"((?i)^(.+?)\s+(?:AP[\s_-]*group|room)(?:\s+only)?\.?$)");
    static const QRegularExpression only(R"((?i)\s+only\.?$)");
    const auto addPlace = [&](QString description) {
        description.remove(service);
        const auto label = room.match(description);
        if (label.hasMatch())
            out.roomLabels << label.captured(1).remove(only).trimmed();
        else
            out.venues << description.trimmed();
    };
    const auto named = room.match(line), place = venue.match(line);
    auto header = title.match(line);
    if (!header.hasMatch() && !inNotes && titleExpected) {
        static const QRegularExpression compactTitle(R"(^([^:]+)-([A-Za-z][A-Za-z ]+ ?[1-9][0-9]?)$)");
        header = compactTitle.match(line);
    }
    if (named.hasMatch()) {
        out.roomLabels << named.captured(1).remove(service).remove(only).trimmed();
    } else if (place.hasMatch()) {
        addPlace(place.captured(1));
    } else if (service.match(line).hasMatch() &&
               bareRoom.match(QString(line).remove(service).trimmed()).hasMatch() &&
               (!header.hasMatch() || service.match(line).capturedStart() < header.capturedStart(2))) {
        out.roomLabels << QString(line).remove(service).trimmed();
    } else if (!inNotes && header.hasMatch() &&
               (titleExpected || service.match(line).hasMatch() ||
                bareRoom.match(header.captured(2)).hasMatch())) {
        if (out.company.isEmpty())
            out.company = header.captured(1).trimmed();
        addPlace(header.captured(2));
    } else if (!inNotes && line.startsWith('+') && !out.venues.isEmpty()) {
        out.venues.last() += " " + QString(line).remove(service).trimmed();
    } else if (inNotes) {
        const auto suffix = trailingRoom.match(line);
        if (suffix.hasMatch())
            out.roomLabels << suffix.captured(1).trimmed();
        else if (!buyoutNames(line).isEmpty())
            out.venues << line;
        else
            out.noteLines << QString(line).remove(only).trimmed();
    } else if (bareRoom.match(line).hasMatch()) {
        out.roomLabels << line;
    } else if (service.match(line).hasMatch() || !buyoutNames(line).isEmpty()) {
        out.venues << QString(line).remove(service).trimmed();
    }
}

// Only recognized fields enter the draft. Free-form notes are data, never CLI.
Order parse(const QString &text) {
    static const QRegularExpression number(R"((?i)\bInstall\s+Info\s*#\s*(\d+)\b)");
    static const QRegularExpression devices(R"((?i)\((\d{1,4})\)\s*Wireless\s+Devices?\b)");
    static const QRegularExpression date(R"(\b\d{1,2}/\d{1,2}/(?:\d{4}|\d{2})\b)");
    static const QRegularExpression ssid(R"((?i)^[^a-z0-9]*SSID(?:\s*[:=]\s*|\s+)(.*)$)");
    static const QRegularExpression secret(R"((?i)(?:^|\s+)(?:Password|Passphrase|PSK)\s*[:=]\s*)");
    static const QRegularExpression heading(R"((?i)^Notes(?:\s*:\s*(.*))?$)");
    static const QRegularExpression company(R"((?i)^(?:Company|Customer)\s*:\s*(.+)$)");
    Order out;
    auto lines = text.split('\n');
    bool titleExpected = false, hasSsid = false, hasPassword = false, inNotes = false;
    for (auto raw : lines) {
        QString line = raw.trimmed();
        if (line.isEmpty())
            continue;
        if (line.startsWith("Engineering Data", Qt::CaseInsensitive))
            break;
        const auto id = number.match(line);
        if (id.hasMatch()) {
            if (!out.number.isEmpty()) {
                out.error = "Multiple orders found. Crop to a single order.";
                return out;
            }
            out.number = id.captured(1);
            titleExpected = true;
            line = line.mid(id.capturedEnd()).trimmed();
            if (line.isEmpty())
                continue;
        }
        const auto notes = heading.match(line);
        if (notes.hasMatch()) {
            inNotes = true;
            titleExpected = false;
            line = notes.captured(1).trimmed();
            if (line.isEmpty())
                continue;
        }
        if (titleExpected && line.endsWith(" -")) {
            if (out.company.isEmpty())
                out.company = line.chopped(2).trimmed();
            titleExpected = false;
            continue;
        }
        readVenue(out, line, inNotes, titleExpected);
        titleExpected = false;
        const auto named = company.match(line);
        if (named.hasMatch())
            out.company = named.captured(1).trimmed();

        const auto qty = devices.match(line);
        if (qty.hasMatch()) {
            if (!out.devices.isEmpty()) {
                out.error = "Multiple device counts found. Crop to one service.";
                return out;
            }
            out.devices = qty.captured(1);
        }
        auto matches = date.globalMatch(line);
        if (matches.hasNext() && !hasSsid) {
            const auto first = dateFromOrder(matches.next().captured());
            if (matches.hasNext()) {
                const auto end = dateFromOrder(matches.next().captured());
                if (!matches.hasNext() && first.isValid() && end.isValid() && end >= first)
                    out.removal = end.toString("MM/dd/yyyy");
            }
        }
        const auto name = ssid.match(line);
        if (name.hasMatch()) {
            if (hasSsid) {
                out.error = "Multiple SSIDs found. Import one at a time.";
                return out;
            }
            hasSsid = true;
            line = name.captured(1);
        } else if (!hasSsid || !secret.match(line).hasMatch() || secret.match(line).capturedStart() != 0)
            continue;
        const auto key = secret.match(line);
        if (key.hasMatch()) {
            if (hasPassword || secret.match(line, key.capturedEnd()).hasMatch()) {
                out.error = "Multiple passwords found. Crop to one WLAN.";
                return out;
            }
            hasPassword = true;
            out.password = line.mid(key.capturedEnd()).trimmed();
            line = line.left(key.capturedStart()).trimmed();
        }
        if (name.hasMatch()) {
            if (line.contains(QRegularExpression(R"((?i)\b(?:password|passphrase|psk)\b)"))) {
                out.error = "The SSID and password were not separated clearly. Paste the order text.";
                return out;
            }
            out.ssid = line.trimmed();
        }
    }
    if (out.ssid.isEmpty())
        out.error = "No SSID found. Include the Notes section or paste the text.";
    return out;
}

// Windows sometimes drops the title separator, confuses similar glyphs or
// introduces spaces within a room name. Only repair the numbered suffix of
// the order heading. The normal parser still checks notes and restrictions.
Order parseScreenshot(const QStringList &lines, const VenueCatalog &catalog) {
    auto order = parse(lines.join('\n'));
    if (catalog.rooms.isEmpty() || order.roomLabels.size() > 1 || matchCoverage(order, catalog).matched())
        return order;

    static const QRegularExpression install(R"((?i)^Install\s+Info\s*#\s*\d+\s*)");
    static const QRegularExpression divider(R"(\s*[-\x{2010}-\x{2015}]\s*)");
    static const QRegularExpression section(R"(^(.+?)\s*#?([1-9][0-9]?)\.?$)");
    static const QRegularExpression unsafe(
        R"((?i)[@:;/,+&=]|\b(?:ssid|password|passphrase|psk|contact|notes|room[s]?|except|without|exclude\w*|only|not|no|or|and|buyout|coverage|group[s]?)\b)");
    const auto letters = [](QString text) {
        return text.toCaseFolded().remove(' ').replace('0', 'o').replace('1', 'i').replace('l', 'i');
    };
    bool afterNumber = false;
    for (int i = 0; i < lines.size(); ++i) {
        auto title = lines[i].simplified();
        if (title.isEmpty())
            continue;
        const auto number = install.match(title);
        if (number.hasMatch()) {
            afterNumber = true;
            title = title.mid(number.capturedEnd());
            if (title.isEmpty())
                continue;
        }
        if (unsafe.match(title).hasMatch())
            break;
        const auto part = section.match(title);
        if (!part.hasMatch()) {
            if (afterNumber || i >= 2)
                break;
            continue;
        }
        const auto prefix = part.captured(1).trimmed();
        const int dash = prefix.lastIndexOf(divider);
        // Without a separator, require a company heading rather than a
        // free-form instruction. Do not use a fragment of a second room.
        if (dash < 0 && (!afterNumber || prefix.count(' ') < 2))
            break;
        const QString roomSide = dash < 0 ? prefix : prefix.mid(dash).remove(divider);
        QSet<QString> names;
        for (const auto &area : {"Legacy", "Expansion", "Encore"}) {
            for (const auto &name : catalog.buyouts.value(area)) {
                if (name.size() < 5 || !catalog.rooms.contains(name) || name.contains('|'))
                    continue;
                const auto key = letters(venueKey(name));
                if (dash >= 0 ? letters(roomSide) == key : letters(roomSide.section(' ', -1)) == key)
                    names.insert(name);
            }
        }
        if (names.size() != 1)
            break;
        const auto room = *names.begin() + " " + part.captured(2);
        const auto company = dash < 0 ? prefix.section(' ', 0, -2).trimmed() : prefix.left(dash).trimmed();
        if (company.isEmpty() || company.contains(QRegularExpression(R"(\d$)")))
            break;
        QStringList repaired = lines;
        repaired[i] = number.captured(0) + company + " - " + room;
        auto candidate = parse(repaired.join('\n'));
        const auto coverage = matchCoverage(candidate, catalog);
        if (coverage.groups.size() == 1 && coverage.buyouts.isEmpty() && candidate.ssid == order.ssid &&
            candidate.password == order.password) {
            candidate.verifyGroup = true;
            return candidate;
        }
        break;
    }
    return order;
}

bool review(QWidget *parent, const QString &target, bool cisco, Order &order, const VenueCatalog &catalog,
            const QImage &screenshot) {
    QDialog dialog(parent);
    dialog.setWindowTitle("Import order");
    dialog.setMinimumWidth(488);
    auto *layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(20, 18, 20, 18);
    layout->setSpacing(12);
    auto *title = new QLabel("Import order for " + target);
    title->setObjectName("panelTitle");
    layout->addWidget(title);
    auto *buttons = new QHBoxLayout;
    auto *paste = new QPushButton("Paste order");
    paste->setToolTip("Read a screenshot or text from the clipboard");
    paste->setObjectName("pasteOrder");
    auto *file = new QPushButton("Open screenshot");
    buttons->addWidget(paste);
    buttons->addWidget(file);
    buttons->addStretch();
    layout->addLayout(buttons);
    auto *status =
        new QLabel("Paste a screenshot or order text, or open an image. Recognition runs on this PC.");
    status->setWordWrap(true);
    status->setTextFormat(Qt::PlainText);
    status->setObjectName("secondary");
    layout->addWidget(status);
    auto *fields = new QWidget;
    fields->setObjectName("importFields");
    auto *grid = new QFormLayout(fields);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setVerticalSpacing(8);
    auto entry = [&](QString name, QString caption) {
        auto *e = new QLineEdit(fields);
        e->setObjectName(name);
        grid->addRow(caption, e);
        return e;
    };
    QLineEdit *company = nullptr, *date = nullptr, *devices = nullptr;
    if (cisco) {
        company = entry("importCompany", "Company");
        date = entry("importDate", "Removal date");
        date->setPlaceholderText("MM/DD/YYYY");
        devices = entry("importDevices", "Max clients");
    }
    auto *ssid = entry("importSSID", "SSID");
    auto *key = entry("importKey", "WiFi password");
    configurePasswordField(key, PasswordKind::Wifi);
    key->setPlaceholderText("Check the original order");
    // Correct a missed room without leaving the review or retyping the order.
    auto *correctRoom = entry("correctRoom", "Room or AP group");
    correctRoom->setPlaceholderText("Enter a room from the order");
    Coverage suggestion;
    auto *coverage = new QComboBox(fields);
    coverage->setObjectName("importCoverage");
    coverage->setAccessibleName("AP coverage");
    coverage->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    grid->addRow("AP coverage", coverage);
    auto *hint = new QLabel;
    hint->setTextFormat(Qt::PlainText);
    hint->setWordWrap(true);
    hint->setObjectName("secondary");
    grid->addRow(hint);
    QString reason;
    bool verifyGroup = false;
    auto explain = [&] {
        const auto choice = coverage->currentData().toString();
        QString text;
        if (choice == "suggest") {
            text = suggestion.buyouts.isEmpty() ? "Buyouts off." : "Listed buyouts only.";
            if (verifyGroup)
                text = "Verify the room name. " + text;
            if (catalog.selectedCount)
                text += " Replaces current AP selections.";
        } else if (choice == "keep") {
            text = "Verify existing AP groups and buyouts.";
        } else {
            text = reason;
            if (catalog.selectedCount)
                text += " Previous AP selections will be cleared.";
        }
        hint->setText(text + " WPA2-PSK. Verify the password.");
    };
    QObject::connect(coverage, &QComboBox::currentIndexChanged, &dialog, explain);
    layout->addWidget(fields);
    fields->hide();
    auto *box = new QDialogButtonBox(QDialogButtonBox::Cancel);
    auto *apply = box->addButton("Apply to form", QDialogButtonBox::AcceptRole);
    apply->setObjectName("applyOrder");
    apply->setEnabled(false);
    layout->addWidget(box);
    box->button(QDialogButtonBox::Cancel)->setDefault(true);
    QObject::connect(box, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    VenueCatalog other;
    other.buyouts = catalog.otherAreas;
    for (const auto &groups : other.buyouts)
        for (const auto &group : groups)
            other.rooms.insert(group, group);
    auto updateChoices = [&](const Order &o) {
        suggestion = matchCoverage(o, catalog);
        verifyGroup = o.verifyGroup;
        coverage->clear();
        if (suggestion.matched()) {
            QString text = suggestion.groups.join(", ");
            if (!suggestion.buyouts.isEmpty()) {
                QStringList names;
                for (const auto &area : suggestion.buyouts)
                    names << catalog.buyouts.value(area);
                names.removeDuplicates();
                text = QString("%1 buyout%2 (%3 groups)")
                           .arg(suggestion.buyouts.join(" + "), suggestion.buyouts.size() > 1 ? "s" : "")
                           .arg(names.size());
            }
            coverage->addItem(text, "suggest");
            coverage->setItemData(0, text, Qt::ToolTipRole);
        }
        const auto elsewhere = suggestion.matched() ? Coverage{} : matchCoverage(o, other);
        if (elsewhere.groups.size() == 1 && !catalog.otherTab.isEmpty())
            reason = elsewhere.groups.first() + " is available under " + catalog.otherTab +
                     ". Check the controller tab before applying.";
        else if (o.venueUncertain && o.conflictingGroups.size() == 2)
            reason = "Different matches: " + o.conflictingGroups.join(" and ") +
                     ". Enter the correct room above.";
        else if (o.venueUncertain)
            reason = "Coverage could not be confirmed. Enter the room above or select groups on the form.";
        else if (!suggestion.matched() && !catalog.rooms.isEmpty())
            reason = "No clear match. Enter the room above or select groups on the form.";
        else
            reason = "Choose AP groups on the main form.";
        coverage->addItem("Choose manually on the form", "clear");
        if (catalog.selectedCount)
            coverage->addItem(QString("Keep current coverage (%1 group%2)")
                                  .arg(catalog.selectedCount)
                                  .arg(catalog.selectedCount == 1 ? "" : "s"),
                              "keep");
        coverage->setEnabled(coverage->count() > 1);
        explain();
    };
    Order draft;
    QObject::connect(correctRoom, &QLineEdit::textEdited, &dialog, [&](const QString &value) {
        if (value.trimmed().isEmpty()) {
            updateChoices(draft);
        } else {
            Order corrected;
            corrected.roomLabels << value.trimmed();
            updateChoices(corrected);
        }
    });
    auto showDraft = [&](const Order &o) {
        draft = o;
        correctRoom->clear();
        updateChoices(o);
        grid->setRowVisible(correctRoom,
                            !catalog.rooms.isEmpty() && (!suggestion.matched() || o.verifyGroup));
        fields->setVisible(o.error.isEmpty());
        apply->setEnabled(o.error.isEmpty());
        ssid->setText(o.ssid);
        key->setText(o.password);
        if (cisco) {
            company->setText(o.company);
            date->setText(o.removal);
            devices->setText(o.devices);
        }
        status->setText(!o.error.isEmpty() ? o.error
                                           : (o.number.isEmpty() ? "Review recognized fields"
                                                                 : "Review order #" + o.number));
        if (o.error.isEmpty() && o.uncertain)
            status->setText(
                "OCR results differ. Compare the fields with the original, especially the WiFi password.");
        dialog.adjustSize();
    };
    QThread *worker = nullptr;
    Order result;
    auto readImage = [&](QImage image) {
        fields->hide();
        apply->setEnabled(false);
        paste->setEnabled(false);
        file->setEnabled(false);
        status->setText("Reading the screenshot on this PC...");
        worker = QThread::create([&result, image, catalog] {
            result = recognize(image, catalog);
        });
        QObject::connect(worker, &QThread::finished, &dialog, [&] {
            worker->wait();
            delete worker;
            worker = nullptr;
            paste->setEnabled(true);
            file->setEnabled(true);
            showDraft(result);
        });
        worker->start();
    };
    QObject::connect(paste, &QPushButton::clicked, &dialog, [&] {
        auto *clipboard = QApplication::clipboard();
        if (clipboard->mimeData() && clipboard->mimeData()->hasImage())
            readImage(clipboard->image());
        else
            showDraft(parse(clipboard->text().left(65536)));
    });
    QObject::connect(file, &QPushButton::clicked, &dialog, [&] {
        const auto path = QFileDialog::getOpenFileName(&dialog, "Open order screenshot", {},
                                                       "Images (*.png *.jpg *.jpeg *.bmp)");
        if (path.isEmpty())
            return;
        QImageReader reader(path);
        const auto size = reader.size();
        if (!size.isValid() || qint64(size.width()) * size.height() > 24000000) {
            Order failed;
            failed.error = "Open a PNG, JPEG or BMP screenshot under 24 megapixels.";
            showDraft(failed);
            return;
        }
        readImage(reader.read());
    });
    QObject::connect(apply, &QPushButton::clicked, &dialog, [&] {
        auto name = ssid->text().trimmed();
        auto password = key->text();
        static const QRegularExpression invalid(R"re(["\\\x00-\x1f\x7f-\x9f])re");
        if (name.isEmpty() || name.toUtf8().size() > 32 || name.contains(invalid)) {
            status->setText("Check the SSID. Use 1-32 bytes without quotes or backslashes.");
            ssid->setFocus();
            return;
        }
        if (!QRegularExpression(R"(^[ -~]{8,63}\z)").match(password).hasMatch() ||
            password.contains(invalid)) {
            status->setText(
                "Check the password. Use 8-63 printable characters without quotes or backslashes. For an open network, configure the form manually.");
            key->setFocus();
            return;
        }
        if (cisco) {
            auto removal = QDate::fromString(date->text().trimmed(), "MM/dd/yyyy");
            auto clients = devices->text().trimmed();
            if (company->text().trimmed().isEmpty() || company->text().contains(invalid) ||
                company->text().contains('@') || !removal.isValid() ||
                !QRegularExpression("^[1-9][0-9]{0,3}$").match(clients).hasMatch() ||
                clients.toInt() > 5000) {
                status->setText("Check the company, removal date (MM/DD/YYYY) and device count (1-5000).");
                return;
            }
            order.company = company->text().trimmed();
            order.devices = clients;
            order.removal = removal.toString("MM/dd/yyyy");
        }
        order.coverage = coverage->currentData() == "suggest" ? suggestion : Coverage{};
        order.coverage.keepCurrent = coverage->currentData() == "keep";
        order.ssid = name;
        order.password = password;
        dialog.accept();
    });
    if (!screenshot.isNull())
        readImage(screenshot);
    const auto accepted = dialog.exec() == QDialog::Accepted;
    if (worker) {
        worker->wait();
        delete worker;
    }
    return accepted;
}
}
