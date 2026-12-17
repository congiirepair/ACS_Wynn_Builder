#include <QtWidgets>
#include "controllers/Sites.h"
#include "controllers/aruba/Profiles.h"
#include "ui/PasswordField.h"
#include "ui/Widgets.h"

QComboBox *createStationsRolePicker(QWidget *parent) {
    auto *picker = new QComboBox(parent);
    picker->setObjectName("stationsRole");
    picker->setAccessibleName("Stations Casinos role");
    picker->addItems(kStationsRoles);
    return picker;
}

QComboBox *createTowersRolePicker(QWidget *parent) {
    auto *picker = new QComboBox(parent);
    picker->setObjectName("towersRole");
    picker->setAccessibleName("Wynn Towers role");
    picker->addItems(kTowersRoles);
    picker->setCurrentText("50Mbps-Per-User");
    return picker;
}

void loadWorkspaceFonts() {
    static const bool loaded = [] {
        for (const auto *face : {"SemiBold", "Bold"}) {
            const auto path = QString(":/fonts/Montserrat/Montserrat-%1.otf").arg(face);
            if (QFontDatabase::addApplicationFont(path) < 0)
                qWarning() << "Unable to load embedded heading font" << path;
        }
#ifdef ACS_BUNDLED_SATOSHI
        for (const auto *face : {"Regular", "Medium", "Bold"}) {
            const auto path = QString(":/fonts/Satoshi-%1.otf").arg(face);
            if (QFontDatabase::addApplicationFont(path) < 0)
                qWarning() << "Unable to load embedded font" << path;
        }
#endif
        QFont font("Satoshi");
        font.setPixelSize(14);
        font.setWeight(QFont::Normal);
        QApplication::setFont(font);
        return true;
    }();
    Q_UNUSED(loaded);
}

QString buildAppStyleSheet() {
    QFile theme(":/graphite.qss");
    if (!theme.open(QIODevice::ReadOnly))
        qFatal("Missing embedded Graphite stylesheet");
    return QString::fromUtf8(theme.readAll());
}

QFrame *sectionRule() {
    auto *rule = new QFrame;
    rule->setObjectName("sectionRule");
    rule->setFixedHeight(1);
    rule->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    return rule;
}

QHBoxLayout *wlanPasswordRow(QLineEdit *password, QCheckBox *&noPassword, QCheckBox *splashPage,
                             QComboBox *auth) {
    configurePasswordField(password, PasswordKind::Wifi);
    noPassword = new QCheckBox("No password", password->parentWidget());
    auto *row = new QHBoxLayout;
    row->addWidget(password, 1);
    row->addWidget(noPassword);

    QObject::connect(noPassword, &QCheckBox::toggled, password, [password, auth](bool open) {
        password->setEnabled(!open);
        password->setPlaceholderText(open ? "Not required" : "At least 8 characters");
        if (open)
            password->clear();
        if (auth)
            auth->setCurrentText(open ? "Open" : "WPA2-PSK");
    });
    if (auth) {
        QObject::connect(auth, &QComboBox::currentTextChanged, noPassword,
                         [noPassword](const QString &mode) {
                             noPassword->setChecked(mode == "Open");
                         });
    }
    QObject::connect(splashPage, &QCheckBox::toggled, noPassword, [noPassword, auth](bool splash) {
        noPassword->setChecked(splash);
        noPassword->setEnabled(!splash);
        if (auth)
            auth->setEnabled(!splash);
    });
    return row;
}

CiscoWlanSecurity ciscoSecurity(bool noPassword, bool splashPage) {
    if (splashPage)
        return CiscoWlanSecurity::SplashPage;
    return noPassword ? CiscoWlanSecurity::Open : CiscoWlanSecurity::Wpa2Psk;
}
