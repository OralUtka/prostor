QT += network core gui quick testlib concurrent
CONFIG += c++17 testcase
TARGET = prostor_tests
INCLUDEPATH += ../src
HEADERS += ../src/updates.h ../src/health.h ../src/scan.h ../src/rules.h ../src/treemap.h ../src/backend.h
SOURCES += prostor_tests.cpp ../src/updates.cpp ../src/health.cpp ../src/scan.cpp ../src/rules.cpp ../src/treemap.cpp ../src/backend.cpp
