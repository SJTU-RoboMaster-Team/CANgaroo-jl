include($$PWD/app_common.pri)

TARGET = cangaroo
TEMPLATE = app

TRANSLATIONS = \
    translations/i18n_zh_cn.ts
RC_ICONS = cangaroo.ico

DESTDIR = ../bin
MOC_DIR = ../build/moc
RCC_DIR = ../build/rcc
UI_DIR = ../build/ui
unix:OBJECTS_DIR = ../build/o/unix
win32:OBJECTS_DIR = ../build/o/win32
macx:OBJECTS_DIR = ../build/o/mac

SOURCES += main.cpp

DISTFILES += \
    assets/filter-symbolic.svg
