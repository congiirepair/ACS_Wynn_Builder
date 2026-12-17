#include <QtWidgets>
#include "application/ACS_Wynn_Builder.h"

// Inline hints are advisory. Script generation validates every input again.
namespace {

// Keep untouched fields neutral.
static bool inlineFieldShouldFlag(const QLineEdit *field) {
    if (!field)
        return false;
    return !field->text().trimmed().isEmpty() || field->property("fieldTouched").toBool();
}

const char *kRemovalDateFormat = "MM/dd/yyyy";
} // namespace

void ACS_Wynn_Builder::applyFieldValidity(QLineEdit *field, bool ok, const QString &hint) {
    if (!field)
        return;

    // Remember the field's designed tooltip once so a cleared error restores it
    // instead of blanking a tooltip somebody else set.
    if (!field->property("baseToolTip").isValid())
        field->setProperty("baseToolTip", field->toolTip());

    const bool wasInvalid = field->property("fieldInvalid").toBool();
    const bool isInvalid = !ok;

    field->setProperty("fieldInvalid", isInvalid);
    field->setToolTip(isInvalid ? hint : field->property("baseToolTip").toString());

    // Dynamic properties only affect painting after a style refresh.
    if (wasInvalid != isInvalid) {
        field->style()->unpolish(field);
        field->style()->polish(field);
        field->update();
    }
}

void ACS_Wynn_Builder::validateNumericField(QLineEdit *field, int minimum, int maximum, bool required,
                                            const QString &label) {
    if (!field)
        return;

    const QString text = field->text().trimmed();
    if (text.isEmpty()) {
        // Only a required field complains about being empty, and only after the
        // user has been in it.
        if (required && field->property("fieldTouched").toBool())
            applyFieldValidity(field, false, label + " is required.");
        else
            applyFieldValidity(field, true, QString());
        return;
    }

    bool parsed = false;
    const int value = text.toInt(&parsed);
    if (!parsed || value < minimum || value > maximum) {
        applyFieldValidity(
            field, false,
            QString("%1 must be a number between %2 and %3.").arg(label).arg(minimum).arg(maximum));
        return;
    }

    applyFieldValidity(field, true, QString());
}

void ACS_Wynn_Builder::validatePskField(QLineEdit *field, bool required) {
    if (!field)
        return;

    // Splash-page / open WLANs carry no passphrase, so the field is never wrong.
    if (!required) {
        applyFieldValidity(field, true, QString());
        return;
    }

    if (!inlineFieldShouldFlag(field)) {
        applyFieldValidity(field, true, QString());
        return;
    }

    if (field->text().length() < 8) {
        applyFieldValidity(field, false, "WPA2-PSK requires a password of at least 8 characters.");
        return;
    }

    applyFieldValidity(field, true, QString());
}

void ACS_Wynn_Builder::validateRemovalDateField() {
    if (!ciscoRemovalDate)
        return;

    const QString text = ciscoRemovalDate->text().trimmed();
    if (text.isEmpty()) {
        if (ciscoRemovalDate->property("fieldTouched").toBool())
            applyFieldValidity(ciscoRemovalDate, false, "Removal date is required (MM/DD/YYYY).");
        else
            applyFieldValidity(ciscoRemovalDate, true, QString());
        return;
    }

    // While the user is mid-way through typing a date, a partial string is not
    // an error yet. editingFinished re-runs this once focus leaves.
    if (ciscoRemovalDate->hasFocus() && text.length() < 10) {
        applyFieldValidity(ciscoRemovalDate, true, QString());
        return;
    }

    const QDate parsed = QDate::fromString(text, QString::fromLatin1(kRemovalDateFormat));
    if (!parsed.isValid()) {
        applyFieldValidity(ciscoRemovalDate, false,
                           "Removal date must be in MM/DD/YYYY format (for example 12/31/2026).");
        return;
    }

    if (parsed < QDate::currentDate()) {
        applyFieldValidity(ciscoRemovalDate, false, "Removal date is in the past.");
        return;
    }

    applyFieldValidity(ciscoRemovalDate, true, QString());
}

void ACS_Wynn_Builder::revalidateInlineFields() {
    const bool arubaSplash = chkArubaSplashPage && chkArubaSplashPage->isChecked();
    const bool arubaPskRequired =
        !arubaSplash && ui && ui->combo_auth && ui->combo_auth->currentText() == "WPA2-PSK";
    if (ui)
        validatePskField(ui->entry_psk, arubaPskRequired);

    if (ui)
        validateNumericField(ui->entry_vlan, 1, 4094, false, "VLAN");

    validatePskField(ciscoPassword, !chkCiscoNoPassword->isChecked());
    validateNumericField(ciscoWlanId, 1, 512, true, "WLAN ID");
    validateNumericField(ciscoMaxClients, 1, 5000, true, "Max Clients");
    validateRemovalDateField();
}

void ACS_Wynn_Builder::clearInlineValidationState() {
    const QList<QLineEdit *> fields = {ui ? ui->entry_psk : nullptr,
                                       ui ? ui->entry_vlan : nullptr,
                                       ciscoPassword,
                                       ciscoWlanId,
                                       ciscoMaxClients,
                                       ciscoRemovalDate};

    for (QLineEdit *field : fields) {
        if (!field)
            continue;
        field->setProperty("fieldTouched", false);
        applyFieldValidity(field, true, QString());
    }
}

void ACS_Wynn_Builder::setupInlineValidation() {
    // textEdited fires only for genuine user input, so programmatic setText()
    // (reset, preset-free defaults, WLAN-ID autofill) never marks a field as
    // "touched".
    auto trackTouched = [](QLineEdit *field) {
        if (!field)
            return;
        QObject::connect(field, &QLineEdit::textEdited, field, [field](const QString &) {
            field->setProperty("fieldTouched", true);
        });
    };

    const QList<QLineEdit *> trackedFields = {ui ? ui->entry_psk : nullptr,
                                              ui ? ui->entry_vlan : nullptr,
                                              ciscoPassword,
                                              ciscoWlanId,
                                              ciscoMaxClients,
                                              ciscoRemovalDate};
    for (QLineEdit *field : trackedFields)
        trackTouched(field);

    if (ui && ui->entry_psk)
        connect(ui->entry_psk, &QLineEdit::textChanged, this, [this]() {
            revalidateInlineFields();
        });
    if (ui && ui->entry_vlan)
        connect(ui->entry_vlan, &QLineEdit::textChanged, this, [this]() {
            revalidateInlineFields();
        });
    if (ui && ui->combo_auth)
        connect(ui->combo_auth, &QComboBox::currentTextChanged, this, [this]() {
            revalidateInlineFields();
        });
    if (chkArubaSplashPage)
        connect(chkArubaSplashPage, &QCheckBox::toggled, this, [this]() {
            revalidateInlineFields();
        });

    if (ciscoPassword)
        connect(ciscoPassword, &QLineEdit::textChanged, this, [this]() {
            revalidateInlineFields();
        });
    connect(chkCiscoNoPassword, &QCheckBox::toggled, this, [this]() {
        revalidateInlineFields();
    });
    if (ciscoWlanId)
        connect(ciscoWlanId, &QLineEdit::textChanged, this, [this]() {
            revalidateInlineFields();
        });
    if (ciscoMaxClients)
        connect(ciscoMaxClients, &QLineEdit::textChanged, this, [this]() {
            revalidateInlineFields();
        });
    if (ciscoRemovalDate) {
        connect(ciscoRemovalDate, &QLineEdit::textChanged, this, [this]() {
            validateRemovalDateField();
        });
        // Re-check once the user leaves the field, so a half-typed date that was
        // given the benefit of the doubt gets judged properly.
        connect(ciscoRemovalDate, &QLineEdit::editingFinished, this, [this]() {
            validateRemovalDateField();
        });
    }

    revalidateInlineFields();
}

void ACS_Wynn_Builder::showRemovalDatePicker() {
    if (!ciscoRemovalDate)
        return;

    // Qt::Popup closes itself on any outside click, which is the behaviour a
    // small calendar drop-down needs.
    QDialog popup(this, Qt::Popup);
    popup.setObjectName("removalDatePopup");
    QVBoxLayout *popupLayout = new QVBoxLayout(&popup);
    popupLayout->setContentsMargins(6, 6, 6, 6);
    popupLayout->setSpacing(0);

    QCalendarWidget *calendar = new QCalendarWidget(&popup);
    calendar->setMinimumSize(282, 220);
    QTextCharFormat heading;
    heading.setBackground(QColor("#323439"));
    heading.setForeground(QColor("#e3e2e0"));
    calendar->setHeaderTextFormat(heading);
    QTextCharFormat weekend;
    weekend.setForeground(QColor("#f3cd86"));
    calendar->setWeekdayTextFormat(Qt::Saturday, weekend);
    calendar->setWeekdayTextFormat(Qt::Sunday, weekend);

    const auto arrow = QIcon(":/chevron.svg").pixmap(16, 16);
    if (auto *previous = calendar->findChild<QToolButton *>("qt_calendar_prevmonth"))
        previous->setIcon(QIcon(arrow.transformed(QTransform().rotate(90))));
    if (auto *next = calendar->findChild<QToolButton *>("qt_calendar_nextmonth"))
        next->setIcon(QIcon(arrow.transformed(QTransform().rotate(-90))));
    calendar->setVerticalHeaderFormat(QCalendarWidget::NoVerticalHeader);
    calendar->setSelectionMode(QCalendarWidget::SingleSelection);

    // Seed with whatever is already typed when it parses; otherwise today.
    const QDate existing =
        QDate::fromString(ciscoRemovalDate->text().trimmed(), QString::fromLatin1(kRemovalDateFormat));
    calendar->setSelectedDate(existing.isValid() ? existing : QDate::currentDate());

    popupLayout->addWidget(calendar);

    connect(calendar, &QCalendarWidget::clicked, &popup, [this, &popup](const QDate &date) {
        if (!date.isValid())
            return;
        // Written in exactly the format the placeholder advertises and the
        // generator consumes verbatim.
        ciscoRemovalDate->setText(date.toString(QString::fromLatin1(kRemovalDateFormat)));
        ciscoRemovalDate->setProperty("fieldTouched", true);
        validateRemovalDateField();
        updateLivePreview();
        popup.accept();
    });

    // Anchor under the calendar button, nudged on-screen if it would overflow.
    QWidget *anchor = ciscoRemovalDateButton ? static_cast<QWidget *>(ciscoRemovalDateButton)
                                             : static_cast<QWidget *>(ciscoRemovalDate);
    popup.adjustSize();
    QPoint origin = anchor->mapToGlobal(QPoint(0, anchor->height() + 2));
    if (QScreen *screen = anchor->screen()) {
        const QRect available = screen->availableGeometry();
        if (origin.x() + popup.width() > available.right())
            origin.setX(available.right() - popup.width());
        if (origin.y() + popup.height() > available.bottom())
            origin.setY(anchor->mapToGlobal(QPoint(0, 0)).y() - popup.height() - 2);
        if (origin.x() < available.left())
            origin.setX(available.left());
    }
    popup.move(origin);
    popup.exec();
}
