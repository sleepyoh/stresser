TEMPLATE = app
TARGET = stresser
QT += widgets opengl
CONFIG += c++20 release warn_on
CONFIG -= debug_and_release

QMAKE_CXXFLAGS_RELEASE -= -O3
QMAKE_CXXFLAGS_RELEASE += -O2

OBJECTS_DIR = build
MOC_DIR = build

HEADERS += src/sensors.h src/cpustress.h src/gpuwindow.h src/graph.h src/mainwindow.h
SOURCES += src/main.cpp src/sensors.cpp src/cpustress.cpp src/gpuwindow.cpp src/graph.cpp src/mainwindow.cpp

# `make install` -> ~/.local (works on a read-only /usr bootc system)
PREFIX = $$(HOME)/.local
target.path = $$PREFIX/bin

DESKTOP_FILE = $$OUT_PWD/build/stresser.desktop
DESKTOP_LINES = \
    "[Desktop Entry]" \
    "Type=Application" \
    "Name=Stresser" \
    "Comment=CPU/GPU stress test and hardware monitor" \
    "Exec=$$PREFIX/bin/stresser" \
    "Icon=utilities-system-monitor" \
    "Terminal=false" \
    "Categories=System;Monitor;"
!write_file($$DESKTOP_FILE, DESKTOP_LINES): error("could not write $$DESKTOP_FILE")
desktop.files = $$DESKTOP_FILE
desktop.path = $$PREFIX/share/applications

INSTALLS += target desktop
