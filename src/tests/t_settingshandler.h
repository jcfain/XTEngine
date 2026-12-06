#ifndef T_SETTINGSHANDLER_H
#define T_SETTINGSHANDLER_H

#include <QObject>

// Unit tests for SettingsHandler: the central settings singleton.
//
// The singleton is initialized against an isolated location:
// QStandardPaths::setTestModeEnabled(true) redirects the app-data path to a
// temporary directory, so init()/Load() never read or write the real user
// settings. This test class runs last in the suite so the initialized
// singleton state cannot affect the other tests.
class T_SettingsHandler : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();

    void videoExtensionsContainCommonFormats();
    void audioExtensionsContainCommonFormats();
    void subtitleExtensionsContainSrt();
    void imageExtensionsContainCommonFormats();
    void buildTimeStampFromMacrosFormatsIso();
    void buildTimeStampFromMacrosInvalidDateIsEmpty();
    void versionConstantsAreNonEmpty();
    void settingsAreInitialized();
    void tCodePaddingIsPositive();
};

#endif // T_SETTINGSHANDLER_H
