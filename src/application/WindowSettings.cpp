#include <QStyleHints>
#include "application/ACS_Wynn_Builder.h"
#include "application/Settings.h"
#include "ui/ActionButtons.h"
#include "ui/Widgets.h"
#include <QGuiApplication>
#include <QWindow>

void ACS_Wynn_Builder::applyWorkspaceTheme() {
    ActionButtons::install();
    // Keep native dialogs, menus and scrollbars legible against the dark workspace.
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    if (auto *hints = QGuiApplication::styleHints())
        hints->setColorScheme(Qt::ColorScheme::Dark);
#endif
    setStyleSheet(buildAppStyleSheet());
}

// Never restore targets or AP selections from a previous deployment.
void ACS_Wynn_Builder::saveSessionSettings() const {
    QSettings settings("ACS", settingsApplication);

    settings.setValue("ui/window_geometry", saveGeometry());

    // Usernames only. Passwords are never persisted.
    if (ui && ui->entry_user)
        settings.setValue("controllers/aruba_user", ui->entry_user->text().trimmed());
    if (ciscoControllerUserField)
        settings.setValue("controllers/cisco_user", ciscoControllerUserField->text().trimmed());
}

void ACS_Wynn_Builder::restoreSessionSettings() {
    QSettings settings("ACS", settingsApplication);

    // Aruba and Cisco fields mirror each other. Older installations can have either key.
    QString savedUser = settings.value("controllers/aruba_user").toString().trimmed();
    if (savedUser.isEmpty())
        savedUser = settings.value("controllers/cisco_user").toString().trimmed();
    if (!savedUser.isEmpty()) {
        if (ui && ui->entry_user && ui->entry_user->text().trimmed().isEmpty())
            ui->entry_user->setText(savedUser);
        if (ciscoControllerUserField && ciscoControllerUserField->text().trimmed().isEmpty())
            ciscoControllerUserField->setText(savedUser);
    }

    // Drop legacy target and coverage preferences before any order can reuse them.
    for (const QString &retiredKey :
         {QStringLiteral("ui/mode_tab"), QStringLiteral("ui/site_tab"),
          QStringLiteral("ap_groups/checked_wynn"), QStringLiteral("ap_groups/checked_stations"),
          QStringLiteral("ap_groups/checked_cisco")}) {
        settings.remove(retiredKey);
    }

    const QByteArray geometry = settings.value("ui/window_geometry").toByteArray();
    if (!geometry.isEmpty())
        restoreGeometry(geometry);

    // One refresh for everything restored above.
    updateLivePreview();
}

void ACS_Wynn_Builder::resizeEvent(QResizeEvent *event) {
    QMainWindow::resizeEvent(event);
    // Preserve the type scale and fixed action rows on short laptop displays.
    const bool compact = height() < 620;
    if (!workspaceForm || compactForm == compact)
        return;
    compactForm = compact;
    workspaceForm->layout()->setContentsMargins(14, compact ? 5 : 11, 14, compact ? 0 : 4);
    workspaceForm->layout()->setSpacing(compact ? 4 : 8);
    ui->gridLayoutSSH->setVerticalSpacing(compact ? 3 : 5);
    ui->gridLayout1->setVerticalSpacing(compact ? 3 : 5);
    ui->gridLayout1->setContentsMargins(0, compact ? 0 : 4, 0, 0);
    apGroupSelectorFrame->layout()->setContentsMargins(0, compact ? 4 : 9, 0, 0);
    workspaceForm->setStyleSheet(compact ? "QLineEdit, QComboBox { padding: 3px 8px; }" : "");
}

void ACS_Wynn_Builder::closeEvent(QCloseEvent *event) {

    saveSessionSettings();
    QMainWindow::closeEvent(event);
}

void ACS_Wynn_Builder::mousePressEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton && event->pos().y() < 50) {
#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0)
        if (QWindow *handle = windowHandle()) {
            if (handle->startSystemMove()) {
                event->accept();
                return;
            }
        }
#endif
        // Fallback for platforms/back-ends without a system move loop.
        dragPosition = event->globalPosition().toPoint() - frameGeometry().topLeft();
        event->accept();
        return;
    }

    QMainWindow::mousePressEvent(event);
}

void ACS_Wynn_Builder::mouseMoveEvent(QMouseEvent *event) {
    // Only reached when startSystemMove() was unavailable or refused.
    if (event->buttons() & Qt::LeftButton && event->pos().y() < 50) {
        move(event->globalPosition().toPoint() - dragPosition);
        event->accept();
        return;
    }

    QMainWindow::mouseMoveEvent(event);
}
