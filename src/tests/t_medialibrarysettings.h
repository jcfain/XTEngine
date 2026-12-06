#ifndef T_MEDIALIBRARYSETTINGS_H
#define T_MEDIALIBRARYSETTINGS_H

#include <QObject>

// Unit tests for MediaLibrarySettings: the per-library-type path lists
// (main / VR / funscript / exclusions) with their parent/child validation.
//
// MediaLibrarySettings keeps its own in-memory state (independent of the
// SettingsHandler singleton), so a fresh instance is fully testable. Load/
// Save are tested against a temporary in-memory QSettings.
class T_MediaLibrarySettings : public QObject
{
    Q_OBJECT

private slots:
    void setAndGetPerType();
    void addNewPath();
    void addRejectsDuplicate();
    void addRejectsChildOfExisting();
    void addRejectsParentOfExisting();
    void removeByValue();
    void removeByIndexes();
    void clearType();
    void getLastReturnsMostRecent();
    void exclusionMustBeChildOfLibrary();
    void loadSaveRoundTrip();
};

#endif // T_MEDIALIBRARYSETTINGS_H
