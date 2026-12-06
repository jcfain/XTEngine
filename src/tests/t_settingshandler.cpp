#include "t_settingshandler.h"

#include <QStandardPaths>
#include <QTest>

#include "lib/handler/settingshandler.h"

void T_SettingsHandler::initTestCase()
{
    // Isolate the singleton's settings in a temporary location so the tests
    // never touch the real user settings.
    QStandardPaths::setTestModeEnabled(true);
    SettingsHandler::init();
    SettingsHandler::Load();
}

void T_SettingsHandler::videoExtensionsContainCommonFormats()
{
    const QStringList ext = SettingsHandler::getVideoExtensions();
    QVERIFY(ext.contains("mp4"));
    QVERIFY(ext.contains("mkv"));
    QVERIFY(ext.contains("avi"));
}

void T_SettingsHandler::audioExtensionsContainCommonFormats()
{
    const QStringList ext = SettingsHandler::getAudioExtensions();
    QVERIFY(ext.contains("mp3"));
    QVERIFY(ext.contains("flac"));
    QVERIFY(ext.contains("aac"));
}

void T_SettingsHandler::subtitleExtensionsContainSrt()
{
    const QStringList ext = SettingsHandler::getSubtitleExtensions();
    QVERIFY(ext.contains("srt"));
    QVERIFY(ext.contains("vtt"));
}

void T_SettingsHandler::imageExtensionsContainCommonFormats()
{
    const QStringList ext = SettingsHandler::getImageExtensions();
    QVERIFY(ext.contains("jpg"));
    QVERIFY(ext.contains("png"));
    QVERIFY(ext.contains("webp"));
}

void T_SettingsHandler::buildTimeStampFromMacrosFormatsIso()
{
    // __DATE__ "Nov 25 2026" + __TIME__ "01:41:23" -> ISO 8601.
    QCOMPARE(SettingsHandler::buildTimeStampFromMacros("Nov 25 2026", "01:41:23"),
             QString("2026-11-25T01:41:23"));
    // Single-digit days are space-padded by __DATE__.
    QCOMPARE(SettingsHandler::buildTimeStampFromMacros("Nov  5 2026", "00:00:00"),
             QString("2026-11-05T00:00:00"));
}

void T_SettingsHandler::buildTimeStampFromMacrosInvalidDateIsEmpty()
{
    // Fewer than 3 space-separated parts -> empty.
    QCOMPARE(SettingsHandler::buildTimeStampFromMacros("invalid", "00:00:00"), QString());
}

void T_SettingsHandler::versionConstantsAreNonEmpty()
{
    QVERIFY(!SettingsHandler::XTEVersion.isEmpty());
    QVERIFY(!SettingsHandler::XTEVersionTimeStamp.isEmpty());
    QVERIFY(SettingsHandler::XTEVersionMajor >= 0);
}

void T_SettingsHandler::settingsAreInitialized()
{
    // After init + Load the handler exposes a live QSettings backend.
    QVERIFY(SettingsHandler::getSettings() != nullptr);
}

void T_SettingsHandler::tCodePaddingIsPositive()
{
    // v3/v4 use 4 digits of padding; the value must be a sane positive number.
    const int padding = SettingsHandler::getTCodePadding();
    QVERIFY(padding >= 3 && padding <= 4);
}
