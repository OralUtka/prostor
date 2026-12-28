QT += network core gui qml quick quickcontrols2 concurrent
CONFIG += c++17 release
TARGET = prostor
TEMPLATE = app

HEADERS += src/updates.h src/health.h src/scan.h src/rules.h src/treemap.h src/backend.h src/theme.h src/translator.h
SOURCES += src/updates.cpp src/health.cpp src/main.cpp src/scan.cpp src/rules.cpp src/treemap.cpp src/backend.cpp src/theme.cpp src/translator.cpp
RESOURCES += src/resources.qrc
QMAKE_CXXFLAGS += -Wno-missing-field-initializers
