#include "t_migration.h"

#include <QSettings>
#include <QTemporaryDir>
#include <QTest>

#include "lib/tool/migration.h"

void T_Migration::migrateTo592SetsVersionString()
{
    QSettings settings(QSettings::IniFormat, QSettings::UserScope, "T_Migration", "592");
    settings.clear();
    settings.setValue("version", 0.6f);

    Migration::MigrateTo592(&settings);

    // 0.6 -> "0.6" + "b".
    QCOMPARE(settings.value("versionString").toString(), QString("0.6b"));
}

void T_Migration::migrateTo61ParsesVersion()
{
    QSettings settings(QSettings::IniFormat, QSettings::UserScope, "T_Migration", "61");
    settings.clear();
    settings.setValue("version", 0.592f);
    settings.setValue("versionString", "0.592b");

    int major = -1, minor = -1, rev = -1;
    QString phase;
    Migration::MigrateTo61(&settings, major, minor, rev, phase);

    QCOMPARE(major, 0);
    QCOMPARE(minor, 5);
    QCOMPARE(rev, 92);
    QCOMPARE(phase, QString("b"));
}

void T_Migration::migrateTo61FirstLoadLeavesVersionUnchanged()
{
    QSettings settings(QSettings::IniFormat, QSettings::UserScope, "T_Migration", "61first");
    settings.clear();
    settings.setValue("version", 0.0f); // fresh install

    int major = 111, minor = 222, rev = 333;
    QString phase = "sentinel";
    Migration::MigrateTo61(&settings, major, minor, rev, phase);

    // A true first load (version 0) returns early, leaving the values intact.
    QCOMPARE(major, 111);
    QCOMPARE(minor, 222);
    QCOMPARE(rev, 333);
    QCOMPARE(phase, QString("sentinel"));
}

void T_Migration::migrateTo610MovesVideoIncrement()
{
    QSettings settings(QSettings::IniFormat, QSettings::UserScope, "T_Migration", "610");
    settings.clear();
    settings.setValue("videoIncrement", 5);

    Migration::MigrateTo610(&settings);

    QCOMPARE(settings.value("media/videoIncrement").toInt(), 5);
    QVERIFY(!settings.contains("videoIncrement"));
}

void T_Migration::migrateTo610NoOpWhenAlreadyMigrated()
{
    QSettings settings(QSettings::IniFormat, QSettings::UserScope, "T_Migration", "610noop");
    settings.clear();
    // Already migrated: only the new location exists.
    settings.setValue("media/videoIncrement", 7);

    Migration::MigrateTo610(&settings);

    QCOMPARE(settings.value("media/videoIncrement").toInt(), 7);
    QVERIFY(!settings.contains("videoIncrement"));
}
