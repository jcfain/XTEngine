#ifndef T_MIGRATION_H
#define T_MIGRATION_H

#include <QObject>

// Unit tests for Migration: the settings-version migration helpers.
//
// Only the pure QSettings-manipulating migrations are tested (they take a
// QSettings and rewrite keys in place). Each test uses a temporary in-memory
// QSettings so no real user settings are touched.
class T_Migration : public QObject
{
    Q_OBJECT

private slots:
    void migrateTo592SetsVersionString();
    void migrateTo61ParsesVersion();
    void migrateTo61FirstLoadLeavesVersionUnchanged();
    void migrateTo610MovesVideoIncrement();
    void migrateTo610NoOpWhenAlreadyMigrated();
};

#endif // T_MIGRATION_H
