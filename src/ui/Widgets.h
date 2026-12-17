#pragma once
#include "controllers/WlanConfig.h"
#include <QStringList>
class QWidget;
class QFrame;
class QHBoxLayout;
class QCheckBox;
class QComboBox;
class QLineEdit;

QComboBox *createStationsRolePicker(QWidget *parent);
QComboBox *createTowersRolePicker(QWidget *parent);
void loadWorkspaceFonts();
QString buildAppStyleSheet();
QFrame *sectionRule();
QHBoxLayout *wlanPasswordRow(QLineEdit *password, QCheckBox *&noPassword, QCheckBox *splashPage,
                             QComboBox *auth = nullptr);
CiscoWlanSecurity ciscoSecurity(bool noPassword, bool splashPage);
