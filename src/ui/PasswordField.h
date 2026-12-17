#pragma once

#include <QAction>
#include <QIcon>
#include <QLineEdit>

enum class PasswordKind { Wifi, Controller };

inline void configurePasswordField(QLineEdit *field, PasswordKind kind) {
    const bool visibleByDefault = kind == PasswordKind::Wifi;
    auto *toggle = new QAction(field);
    toggle->setObjectName("togglePasswordVisibility");
    toggle->setCheckable(true);
    const auto update = [field, toggle](bool visible) {
        field->setEchoMode(visible ? QLineEdit::Normal : QLineEdit::Password);
        field->setInputMethodHints(Qt::ImhSensitiveData | Qt::ImhNoPredictiveText | Qt::ImhNoAutoUppercase);
        toggle->setIcon(QIcon(visible ? ":/eye-off.svg" : ":/eye.svg"));
        toggle->setText(visible ? "Hide password" : "Show password");
        toggle->setToolTip(toggle->text());
    };
    toggle->setChecked(visibleByDefault);
    update(visibleByDefault);
    QObject::connect(toggle, &QAction::toggled, field, update);
    QObject::connect(field, &QLineEdit::textChanged, toggle,
                     [toggle, visibleByDefault](const QString &text) {
                         if (text.isEmpty())
                             toggle->setChecked(visibleByDefault);
                     });
    field->addAction(toggle, QLineEdit::TrailingPosition);
}
