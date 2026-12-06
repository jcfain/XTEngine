#include <QCoreApplication>
#include <QTest>

#include "t_imagefactory.h"
#include "t_funscripthandler.h"
#include "t_scriptinfo.h"
#include "t_tcodehandler.h"
#include "t_xmath.h"
#include "t_simplecrypt.h"
#include "t_crypthandler.h"
#include "t_medialibrarycache.h"
#include "t_jsontools.h"
#include "t_stringutil.h"
#include "t_fileutil.h"
#include "t_arrayutil.h"
#include "t_heatmap.h"
#include "t_tcodefactory.h"
#include "t_funscriptsearch.h"
#include "t_loghandler.h"
#include "t_mediaactions.h"
#include "t_medialibrarysettings.h"
#include "t_qsettings_json.h"
#include "t_migration.h"
#include "t_mediaformat.h"
#include "t_settingshandler.h"
#include "t_transcoder.h"

int main(int argc, char *argv[])
{
    // QCoreApplication is sufficient: the functions under test use QImage/
    // QFile only (no QPixmap/GUI), so no platform plugin is required.
    QCoreApplication app(argc, argv);

    int exitCode = 0;
    T_ImageFactory imageFactoryTests;
    exitCode |= QTest::qExec(&imageFactoryTests, argc, argv);
    T_FunscriptHandler funscriptTests;
    exitCode |= QTest::qExec(&funscriptTests, argc, argv);
    T_ScriptInfo scriptInfoTests;
    exitCode |= QTest::qExec(&scriptInfoTests, argc, argv);
    T_TCodeHandler tcodeTests;
    exitCode |= QTest::qExec(&tcodeTests, argc, argv);
    T_XMath xmathTests;
    exitCode |= QTest::qExec(&xmathTests, argc, argv);
    T_SimpleCrypt simpleCryptTests;
    exitCode |= QTest::qExec(&simpleCryptTests, argc, argv);
    T_CryptHandler cryptHandlerTests;
    exitCode |= QTest::qExec(&cryptHandlerTests, argc, argv);
    T_MediaLibraryCache mediaLibraryCacheTests;
    exitCode |= QTest::qExec(&mediaLibraryCacheTests, argc, argv);
    T_JsonTools jsonToolsTests;
    exitCode |= QTest::qExec(&jsonToolsTests, argc, argv);
    T_StringUtil stringUtilTests;
    exitCode |= QTest::qExec(&stringUtilTests, argc, argv);
    T_FileUtil fileUtilTests;
    exitCode |= QTest::qExec(&fileUtilTests, argc, argv);
    T_ArrayUtil arrayUtilTests;
    exitCode |= QTest::qExec(&arrayUtilTests, argc, argv);
    T_HeatMap heatMapTests;
    exitCode |= QTest::qExec(&heatMapTests, argc, argv);
    T_TCodeFactory tcodeFactoryTests;
    exitCode |= QTest::qExec(&tcodeFactoryTests, argc, argv);
    T_FunscriptSearch funscriptSearchTests;
    exitCode |= QTest::qExec(&funscriptSearchTests, argc, argv);
    T_LogHandler logHandlerTests;
    exitCode |= QTest::qExec(&logHandlerTests, argc, argv);
    T_MediaActions mediaActionsTests;
    exitCode |= QTest::qExec(&mediaActionsTests, argc, argv);
    T_MediaLibrarySettings mediaLibrarySettingsTests;
    exitCode |= QTest::qExec(&mediaLibrarySettingsTests, argc, argv);
    T_QSettingsJson qSettingsJsonTests;
    exitCode |= QTest::qExec(&qSettingsJsonTests, argc, argv);
    T_Migration migrationTests;
    exitCode |= QTest::qExec(&migrationTests, argc, argv);
    T_MediaFormat mediaFormatTests;
    exitCode |= QTest::qExec(&mediaFormatTests, argc, argv);
    T_SettingsHandler settingsHandlerTests;
    exitCode |= QTest::qExec(&settingsHandlerTests, argc, argv);
    T_Transcoder transcoderTests;
    exitCode |= QTest::qExec(&transcoderTests, argc, argv);
    return exitCode;
}
