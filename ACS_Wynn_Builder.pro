QT += widgets network
CONFIG += release c++17
CONFIG -= debug
QMAKE_CXXFLAGS += /utf-8 /wd4996
INCLUDEPATH += $$PWD $$PWD/third_party/libssh/include
LIBS += "$$PWD/third_party/libssh/lib/ssh.lib" windowsapp.lib
# Manual Towers only. No room inventory or AP reassignment.
SOURCES += StarfieldBackground.cpp OrderImport.cpp OrderOcr.cpp
HEADERS += PasswordField.h ACS_Wynn_Builder.h StarfieldBackground.h OrderImport.h
FORMS += ACS_Wynn_Builder.ui
RESOURCES += resource.qrc ACS_Wynn_Builder.qrc
contains(CONFIG, offline_qa)|contains(CONFIG, qa_tests) {
    DEFINES += ACS_QA_BUILD
}
contains(CONFIG, qa_tests)|contains(CONFIG, release_checks) {
    CONFIG += console
    DEFINES += ACS_FORM_CHECKS
    TARGET = TowersChecks
    SOURCES += tests/TowersChecks.cpp
} else {
    TARGET = ACS_Wynn_Builder
    RC_ICONS = $$PWD/app_icon.ico
    SOURCES += ACS_Wynn_Builder.cpp main.cpp
}
