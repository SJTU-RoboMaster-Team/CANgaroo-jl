# Shared application configuration (everything except main.cpp and app target).
# Included by both src/src.pro and tests/gui_smoke/gui_smoke.pro so the GUI
# smoke suite exercises the exact same application sources without drift.

lessThan(QT_MAJOR_VERSION, 6): error("requires Qt 6")

QT += core gui
QT += widgets
QT += xml
QT += charts
QT += svg
QT += network

CONFIG += warn_on c++20

VERSION = 0.8.0
DEFINES += VERSION_STRING=\\\"$${VERSION}\\\"

INCLUDEPATH += $$PWD

SOURCES += $$PWD/mainwindow.cpp
HEADERS += $$PWD/mainwindow.h
FORMS   += $$PWD/mainwindow.ui
RESOURCES += $$PWD/cangaroo.qrc

include($$PWD/core/core.pri)
include($$PWD/driver/driver.pri)
include($$PWD/db/db.pri)
include($$PWD/decoders/decoders.pri)
include($$PWD/window/window.pri)
include($$PWD/helpers/helpers.pri)

win32:include($$PWD/driver/CandleApiDriver/CandleApiDriver.pri)
