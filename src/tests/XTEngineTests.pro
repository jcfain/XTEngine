# XTEngine unit tests.
#
# Standalone test app: the sources under test are compiled directly, so the
# full library and its heavy Qt module dependencies (multimedia, bluetooth,
# serialport, ...) are not required. To test another class, add its .cpp to
# SOURCES below (plus any real dependencies it links against).
#
# Build & run (Linux/macOS):
#     cd build && qmake ../XTEngineTests.pro && make && ./XTEngineTests
# or simply:
#     ../run_tests.sh
# Windows / Qt Creator: open this .pro as a project and run.

# settingshandler.cpp includes mediaformat.h (QMediaPlayer), so the
# multimedia module is required at compile/link time even though the tests
# never create media objects. Qt6Network (a multimedia dependency) carries
# undefined gssapi symbols that are not installed on minimal systems; the
# tests never exercise network code, so allow them to stay unresolved.
QT += core gui concurrent testlib multimedia
QMAKE_LFLAGS += -Wl,--allow-shlib-undefined
# mediaformat.cpp probes FFmpeg via dlopen (no FFmpeg linkage required).
LIBS += -ldl

TEMPLATE = app
TARGET = XTEngineTests
CONFIG += c++17 console
CONFIG -= app_bundle

# The library sources are compiled directly into this app, so export symbols
# the same way the library itself does (see XTEngine.pro).
DEFINES += XTENGINE_LIBRARY

INCLUDEPATH += \
    $$PWD/.. \
    $$PWD/../lib \
    $$PWD/../lib/handler \
    $$PWD/../lib/lookup \
    $$PWD/../lib/settings \
    $$PWD/../lib/struct \
    $$PWD/../lib/tool

# Absolute path to the committed test fixtures (see data/). The tests have no
# runtime dependency on ffmpeg or any other image tooling.
DEFINES += TEST_DATA_DIR=\\\"$$PWD/data\\\"

SOURCES += \
    main.cpp \
    t_imagefactory.cpp \
    t_funscripthandler.cpp \
    t_scriptinfo.cpp \
    t_tcodehandler.cpp \
    t_xmath.cpp \
    t_simplecrypt.cpp \
    t_crypthandler.cpp \
    t_medialibrarycache.cpp \
    t_jsontools.cpp \
    t_stringutil.cpp \
    t_fileutil.cpp \
    t_arrayutil.cpp \
    t_heatmap.cpp \
    t_tcodefactory.cpp \
    t_funscriptsearch.cpp \
    t_loghandler.cpp \
    t_mediaactions.cpp \
    t_medialibrarysettings.cpp \
    t_qsettings_json.cpp \
    t_migration.cpp \
    t_mediaformat.cpp \
    t_settingshandler.cpp \
    t_transcoder.cpp \
    stubs.cpp \
    ../lib/tool/imagefactory.cpp \
    ../lib/tool/mediaformat.cpp \
    ../lib/tool/transcoder.cpp \
    ../lib/handler/funscripthandler.cpp \
    ../lib/handler/tcodehandler.cpp \
    ../lib/handler/settingshandler.cpp \
    ../lib/handler/loghandler.cpp \
    ../lib/handler/crypthandler.cpp \
    ../lib/lookup/tcodechannellookup.cpp \
    ../lib/lookup/MediaActions.cpp \
    ../lib/tool/xmath.cpp \
    ../lib/tool/simplecrypt.cpp \
    ../lib/tool/medialibrarycache.cpp \
    ../lib/tool/jsontools.cpp \
    ../lib/tool/heatmap.cpp \
    ../lib/tool/tcodefactory.cpp \
    ../lib/tool/funscriptsearch.cpp \
    ../lib/tool/migration.cpp \
    ../lib/tool/qsettings_json.cpp \
    ../lib/settings/medialibrarysettings.cpp \
    ../lib/settings/settingsbase.cpp

HEADERS += \
    t_imagefactory.h \
    t_funscripthandler.h \
    t_scriptinfo.h \
    t_tcodehandler.h \
    t_xmath.h \
    t_simplecrypt.h \
    t_crypthandler.h \
    t_medialibrarycache.h \
    t_jsontools.h \
    t_stringutil.h \
    t_fileutil.h \
    t_arrayutil.h \
    t_heatmap.h \
    t_tcodefactory.h \
    t_funscriptsearch.h \
    t_loghandler.h \
    t_mediaactions.h \
    t_medialibrarysettings.h \
    t_qsettings_json.h \
    t_migration.h \
    t_mediaformat.h \
    t_settingshandler.h \
    t_transcoder.h \
    ../lib/handler/funscripthandler.h \
    ../lib/handler/tcodehandler.h \
    ../lib/handler/settingshandler.h \
    ../lib/handler/xmediastatehandler.h \
    ../lib/handler/crypthandler.h \
    ../lib/lookup/tcodechannellookup.h \
    ../lib/settings/medialibrarysettings.h \
    ../lib/settings/settingsbase.h \
    ../lib/tool/mediaformat.h \
    ../lib/tool/heatmap.h \
    ../lib/tool/tcodefactory.h \
    ../lib/tool/funscriptsearch.h
