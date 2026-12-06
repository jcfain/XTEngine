#include "t_medialibrarysettings.h"

#include <QSettings>
#include <QTest>

#include "lib/settings/medialibrarysettings.h"
#include "lib/lookup/enum.h"

void T_MediaLibrarySettings::setAndGetPerType()
{
    MediaLibrarySettings settings;
    settings.set(LibraryType::MAIN, QStringList() << "/media/main");
    settings.set(LibraryType::VR, QStringList() << "/media/vr");
    settings.set(LibraryType::FUNSCRIPT, QStringList() << "/media/scripts");

    QCOMPARE(settings.get(LibraryType::MAIN), QStringList() << "/media/main");
    QCOMPARE(settings.get(LibraryType::VR), QStringList() << "/media/vr");
    QCOMPARE(settings.get(LibraryType::FUNSCRIPT), QStringList() << "/media/scripts");
    // The other types are untouched.
    QVERIFY(settings.get(LibraryType::EXCLUSION).isEmpty());
}

void T_MediaLibrarySettings::addNewPath()
{
    MediaLibrarySettings settings;
    QStringList messages;
    QVERIFY(settings.add(LibraryType::MAIN, "/media/one", messages));
    QVERIFY(messages.isEmpty());
    QCOMPARE(settings.get(LibraryType::MAIN), QStringList() << "/media/one");
}

void T_MediaLibrarySettings::addRejectsDuplicate()
{
    MediaLibrarySettings settings;
    settings.set(LibraryType::MAIN, QStringList() << "/media/one");

    QStringList messages;
    QVERIFY(!settings.add(LibraryType::MAIN, "/media/one", messages));
    QVERIFY(!messages.isEmpty());
    // The list is unchanged.
    QCOMPARE(settings.get(LibraryType::MAIN), QStringList() << "/media/one");
}

void T_MediaLibrarySettings::addRejectsChildOfExisting()
{
    MediaLibrarySettings settings;
    settings.set(LibraryType::MAIN, QStringList() << "/media/one");

    QStringList messages;
    // /media/one/sub is a child of the existing /media/one.
    QVERIFY(!settings.add(LibraryType::MAIN, "/media/one/sub", messages));
    QVERIFY(!messages.isEmpty());
}

void T_MediaLibrarySettings::addRejectsParentOfExisting()
{
    MediaLibrarySettings settings;
    settings.set(LibraryType::MAIN, QStringList() << "/media/one/sub");

    QStringList messages;
    // /media/one is a parent of the existing /media/one/sub.
    QVERIFY(!settings.add(LibraryType::MAIN, "/media/one", messages));
    QVERIFY(!messages.isEmpty());
}

void T_MediaLibrarySettings::removeByValue()
{
    MediaLibrarySettings settings;
    settings.set(LibraryType::MAIN, QStringList() << "/media/one" << "/media/two");

    settings.remove(LibraryType::MAIN, "/media/one");
    QCOMPARE(settings.get(LibraryType::MAIN), QStringList() << "/media/two");
}

void T_MediaLibrarySettings::removeByIndexes()
{
    MediaLibrarySettings settings;
    settings.set(LibraryType::MAIN, QStringList() << "/media/one" << "/media/two" << "/media/three");

    // Remove the middle entry by index.
    settings.remove(LibraryType::MAIN, QList<int>() << 1);
    QCOMPARE(settings.get(LibraryType::MAIN), QStringList() << "/media/one" << "/media/three");
}

void T_MediaLibrarySettings::clearType()
{
    MediaLibrarySettings settings;
    settings.set(LibraryType::MAIN, QStringList() << "/media/one" << "/media/two");

    settings.clear(LibraryType::MAIN);
    QVERIFY(settings.get(LibraryType::MAIN).isEmpty());
    // Other types are unaffected.
    settings.set(LibraryType::VR, QStringList() << "/media/vr");
    settings.clear(LibraryType::MAIN);
    QCOMPARE(settings.get(LibraryType::VR), QStringList() << "/media/vr");
}

void T_MediaLibrarySettings::getLastReturnsMostRecent()
{
    MediaLibrarySettings settings;
    settings.set(LibraryType::MAIN, QStringList() << "/media/one" << "/media/two");
    QCOMPARE(settings.getLast(LibraryType::MAIN), QString("/media/two"));
}

void T_MediaLibrarySettings::exclusionMustBeChildOfLibrary()
{
    MediaLibrarySettings settings;
    settings.set(LibraryType::MAIN, QStringList() << "/media/one");

    QStringList messages;
    // An exclusion that is NOT under any library is rejected.
    QVERIFY(!settings.add(LibraryType::EXCLUSION, "/elsewhere", messages));
    QVERIFY(!messages.isEmpty());

    // An exclusion that IS under the library is accepted.
    messages.clear();
    QVERIFY(settings.add(LibraryType::EXCLUSION, "/media/one/skip", messages));
    QVERIFY(messages.isEmpty());
    QCOMPARE(settings.get(LibraryType::EXCLUSION), QStringList() << "/media/one/skip");
}

void T_MediaLibrarySettings::loadSaveRoundTrip()
{
    MediaLibrarySettings source;
    source.set(LibraryType::MAIN, QStringList() << "/media/main");
    source.set(LibraryType::VR, QStringList() << "/media/vr");
    source.set(LibraryType::FUNSCRIPT, QStringList() << "/media/scripts");
    source.set(LibraryType::EXCLUSION, QStringList() << "/media/main/skip");

    QSettings store(QSettings::IniFormat, QSettings::UserScope,
                    "T_MediaLibrarySettings", "roundtrip");
    store.clear();
    source.Save(&store);

    MediaLibrarySettings loaded;
    loaded.Load(&store);

    QCOMPARE(loaded.get(LibraryType::MAIN), QStringList() << "/media/main");
    QCOMPARE(loaded.get(LibraryType::VR), QStringList() << "/media/vr");
    QCOMPARE(loaded.get(LibraryType::FUNSCRIPT), QStringList() << "/media/scripts");
    QCOMPARE(loaded.get(LibraryType::EXCLUSION), QStringList() << "/media/main/skip");
}
