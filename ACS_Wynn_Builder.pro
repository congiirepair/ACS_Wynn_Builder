QT += widgets network opengl openglwidgets
CONFIG += release c++17
CONFIG -= debug
QMAKE_CXXFLAGS += /utf-8 /wd4996
INCLUDEPATH += $$PWD $$PWD/third_party/libssh/include
LIBS += "$$PWD/third_party/libssh/lib/ssh.lib" windowsapp.lib
contains(CONFIG, stable_release) {
    CONFIG += airwave room_testing
    DEFINES += ACS_STABLE_RELEASE
}
contains(CONFIG, airwave) {
    WEBVIEW2 = $$PWD/dist/webview2-1.0.4402.50/build/native
    !exists($$WEBVIEW2/include/WebView2.h): error("Run setup_airwave.ps1 first")
    INCLUDEPATH += $$WEBVIEW2/include
    LIBS += "$$WEBVIEW2/x64/WebView2LoaderStatic.lib" ole32.lib user32.lib shlwapi.lib version.lib
    DEFINES += ACS_AIRWAVE
    SOURCES += AirWaveReports.cpp
    HEADERS += AirWaveReports.h AirWaveCatalog.h
    RESOURCES += AirWave.qrc
    contains(CONFIG, release_checks)|contains(CONFIG, qa_tests): RESOURCES += tests/AirWaveFixture.qrc
}
# Keep the same room controls in the full stable and optional packages.
contains(CONFIG, room_testing) {
    DEFINES += ACS_ROOM_TESTING
    SOURCES += rooms/SuiteWorkflow.cpp rooms/SuitePanel.cpp rooms/SuiteController.cpp
    HEADERS += rooms/SuitePanel.h rooms/SuiteWorkflow.h rooms/SuiteExecution.h rooms/SuiteAudit.h
}
SOURCES += MidnightWorkspace.cpp OrderImport.cpp OrderOcr.cpp ControllerStatistics.cpp
SOURCES += chomp/TechChomp.cpp
HEADERS += chomp/TechChomp.h
HEADERS += ControllerStatistics.h
HEADERS += PasswordField.h ActionButtons.h ACS_Wynn_Builder.h MidnightWorkspace.h OrderImport.h
FORMS += ACS_Wynn_Builder.ui
HEADERS += WorkspaceOutput.h
exists($$PWD/fonts/Satoshi_Complete/Fonts/OTF/Satoshi-Regular.otf) {
    RESOURCES += Satoshi.qrc
    DEFINES += ACS_BUNDLED_SATOSHI
} else {
    warning("Satoshi assets missing. See fonts/README.md before packaging.")
}
RESOURCES += resource.qrc ACS_Wynn_Builder.qrc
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
    RC_ICONS = $$PWD/app_icon.ico
    SOURCES += ACS_Wynn_Builder.cpp main.cpp
}
QT += concurrent
LIBS += wlanapi.lib
SOURCES += $$files($$PWD/wifi/*.cpp)
HEADERS += $$files($$PWD/wifi/*.h)
