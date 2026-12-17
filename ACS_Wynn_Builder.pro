QT += widgets network opengl openglwidgets
CONFIG += release c++17
contains(CONFIG, room_testing): CONFIG += room_provisioning
CONFIG -= debug
QMAKE_CXXFLAGS += /utf-8 /wd4996
INCLUDEPATH += $$PWD/src $$PWD $$PWD/third_party/libssh/include
LIBS += "$$PWD/third_party/libssh/lib/ssh.lib" windowsapp.lib
contains(CONFIG, stable_release) {
    CONFIG += airwave room_provisioning
    DEFINES += ACS_STABLE_RELEASE
}
contains(CONFIG, airwave) {
    WEBVIEW2 = $$PWD/dist/webview2-1.0.4402.50/build/native
    !exists($$WEBVIEW2/include/WebView2.h): error("Run scripts/setup_airwave.ps1 first")
    INCLUDEPATH += $$WEBVIEW2/include
    LIBS += "$$WEBVIEW2/x64/WebView2LoaderStatic.lib" ole32.lib user32.lib shlwapi.lib version.lib
    DEFINES += ACS_AIRWAVE
    SOURCES += \
        src/reporting/AirWaveReports.cpp \
        src/reporting/ReportAutomation.cpp \
        src/reporting/ReportBrowser.cpp \
        src/reporting/ReportCatalogActions.cpp \
        src/reporting/ReportPreview.cpp \
        src/reporting/ReportWorkflow.cpp
    HEADERS += \
        src/reporting/AirWaveCatalog.h \
        src/reporting/AirWaveReports.h \
        src/reporting/ReportWindow.h
    RESOURCES += resources/AirWave.qrc
    contains(CONFIG, release_checks)|contains(CONFIG, qa_tests): RESOURCES += tests/AirWaveFixture.qrc
}
# Keep the same room controls in the full stable and optional packages.
contains(CONFIG, room_provisioning) {
    DEFINES += ACS_ROOM_PROVISIONING
    SOURCES += \
        src/provisioning/rooms/SuiteController.cpp \
        src/provisioning/rooms/SuitePanel.cpp \
        src/provisioning/rooms/SuiteWorkflow.cpp
    HEADERS += \
        src/provisioning/rooms/SuiteAudit.h \
        src/provisioning/rooms/SuiteExecution.h \
        src/provisioning/rooms/SuitePanel.h \
        src/provisioning/rooms/SuiteWorkflow.h
}

SOURCES += \
    src/application/Connections.cpp \
    src/application/Deploy.cpp \
    src/application/Navigation.cpp \
    src/application/ScriptPreview.cpp \
    src/application/WindowSettings.cpp \
    src/application/OrderEntry.cpp \
    src/application/SessionEvents.cpp \
    src/ui/ControllerForms.cpp \
    src/application/Workspace.cpp \
    src/controllers/SiteConfig.cpp \
    src/controllers/Validation.cpp \
    src/controllers/aruba/ArubaConfig.cpp \
    src/controllers/aruba/TowersPreflight.cpp \
    src/controllers/cisco/CiscoConfig.cpp \
    src/controllers/cisco/WlanSummary.cpp \
    src/networking/ControllerSession.cpp \
    src/networking/Deployment.cpp \
    src/networking/HostKeyVerifier.cpp \
    src/networking/ShellProtocol.cpp \
    src/networking/SshClient.cpp \
    src/networking/SshWorker.cpp \
    src/provisioning/OrderImport.cpp \
    src/provisioning/OrderOcr.cpp \
    src/statistics/ControllerReader.cpp \
    src/statistics/ControllerStatistics.cpp \
    src/ui/ArubaHighlighter.cpp \
    src/ui/DeploymentPages.cpp \
    src/ui/FormValidation.cpp \
    src/ui/GroupPicker.cpp \
    src/ui/HostTrustDialog.cpp \
    src/ui/MidnightWorkspace.cpp \
    src/ui/SetupPages.cpp \
    src/ui/Widgets.cpp \
    src/ui/chomp/TechChomp.cpp \
    src/updates/AppUpdater.cpp \
    src/updates/ReleaseCatalog.cpp \
    src/updates/Version.cpp
HEADERS += \
    src/application/ACS_Wynn_Builder.h \
    src/application/Settings.h \
    src/controllers/SiteConfig.h \
    src/controllers/Sites.h \
    src/controllers/Validation.h \
    src/controllers/WlanConfig.h \
    src/controllers/aruba/ArubaConfig.h \
    src/controllers/aruba/Profiles.h \
    src/controllers/aruba/TowersPreflight.h \
    src/controllers/cisco/CiscoConfig.h \
    src/controllers/cisco/WlanSummary.h \
    src/networking/Authentication.h \
    src/networking/ControllerSession.h \
    src/networking/Deployment.h \
    src/networking/DeploymentOptions.h \
    src/networking/HostKeyVerifier.h \
    src/networking/HostTrust.h \
    src/networking/Protocol.h \
    src/networking/ShellProtocol.h \
    src/networking/SshClient.h \
    src/networking/Timeouts.h \
    src/provisioning/OrderImport.h \
    src/statistics/ControllerReader.h \
    src/statistics/ControllerStatistics.h \
    src/ui/ActionButtons.h \
    src/ui/ArubaHighlighter.h \
    src/ui/GroupPicker.h \
    src/ui/HostTrustDialog.h \
    src/ui/MidnightWorkspace.h \
    src/ui/PasswordField.h \
    src/ui/ProvisioningWizard.h \
    src/ui/Widgets.h \
    src/ui/WorkspaceOutput.h \
    src/ui/chomp/TechChomp.h \
    src/updates/Release.h \
    src/updates/UpdateDefaults.h \
    src/updates/Version.h
FORMS += src/application/ACS_Wynn_Builder.ui
exists($$PWD/fonts/Satoshi_Complete/Fonts/OTF/Satoshi-Regular.otf) {
    RESOURCES += resources/Satoshi.qrc
    DEFINES += ACS_BUNDLED_SATOSHI
} else {
    warning("Satoshi assets missing. See resources/fonts/README.md before packaging.")
}
RESOURCES += resources/resource.qrc resources/ACS_Wynn_Builder.qrc
contains(CONFIG, offline_qa)|contains(CONFIG, qa_tests) {
    DEFINES += ACS_QA_BUILD
}
contains(CONFIG, qa_tests)|contains(CONFIG, release_checks) {
    CONFIG += console
    DEFINES += ACS_FORM_CHECKS
    TARGET = TowersChecks
    contains(CONFIG, room_checks) {
        DEFINES += ACS_ROOM_CHECKS
        TARGET = SuiteChecks
        SOURCES += tests/SuiteChecks.cpp
    } else {
        SOURCES += tests/TowersChecks.cpp
    }
} else {
    TARGET = ACS_Wynn_Builder
    RC_ICONS = $$PWD/resources/app_icon.ico
    SOURCES += src/application/main.cpp
}
