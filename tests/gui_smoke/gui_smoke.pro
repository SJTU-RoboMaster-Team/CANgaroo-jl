# Offscreen user-journey GUI smoke test.
# Runs with QT_QPA_PLATFORM=offscreen and isolated temporary QSettings.

include(../../src/app_common.pri)

QT += testlib
CONFIG += console testcase
CONFIG -= app_bundle

TEMPLATE = app
TARGET = gui_smoke_test

OBJECTS_DIR = $$PWD/../../build/tests/o/$$TARGET
MOC_DIR = $$PWD/../../build/tests/moc/$$TARGET
RCC_DIR = $$PWD/../../build/tests/rcc/$$TARGET
UI_DIR = $$PWD/../../build/tests/ui/$$TARGET
DESTDIR = $$PWD/../../build/tests

!exists($$OBJECTS_DIR): mkpath($$OBJECTS_DIR)
!exists($$MOC_DIR): mkpath($$MOC_DIR)
!exists($$RCC_DIR): mkpath($$RCC_DIR)
!exists($$UI_DIR): mkpath($$UI_DIR)
!exists($$DESTDIR): mkpath($$DESTDIR)

SOURCES += tst_gui_smoke.cpp
