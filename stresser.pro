TEMPLATE = app
TARGET = stresser
QT += widgets opengl network
CONFIG += c++20 release warn_on
CONFIG -= debug_and_release

QMAKE_CXXFLAGS_RELEASE -= -O3
QMAKE_CXXFLAGS_RELEASE += -O2

OBJECTS_DIR = build
MOC_DIR = build

HEADERS += src/sensors.h src/cpustress.h src/gpuwindow.h src/graph.h src/mainwindow.h src/memstress.h src/diskbench.h src/diskpanel.h src/runlog.h src/logview.h src/nettest.h src/netpanel.h src/resultcell.h
SOURCES += src/main.cpp src/sensors.cpp src/cpustress.cpp src/gpuwindow.cpp src/graph.cpp src/mainwindow.cpp src/memstress.cpp src/diskbench.cpp src/diskpanel.cpp src/runlog.cpp src/logview.cpp src/nettest.cpp src/netpanel.cpp

# Install location for `make install`:
#   qmake6                -> ~/.local  (per-user, default)
#   qmake6 PREFIX=/usr    -> /usr      (system-wide, e.g. in a container build)
isEmpty(PREFIX): PREFIX = $$(HOME)/.local

target.path = $$PREFIX/bin

desktop.files = data/stresser.desktop
desktop.path = $$PREFIX/share/applications

icon.files = data/stresser.svg
icon.path = $$PREFIX/share/icons/hicolor/scalable/apps

# Opt-in example only: fully commented out, never installed into rules.d.
rapl.files = data/70-stresser-rapl.rules
rapl.path = $$PREFIX/share/stresser

INSTALLS += target desktop icon rapl
