#include "t_medialibrarycache.h"

#include <QTest>

#include "lib/tool/medialibrarycache.h"
#include "lib/struct/LibraryListItem27.h"
#include "lib/struct/ScriptInfo.h"

namespace {

LibraryListItem27 makeItem(const QString &id, const QString &name, const QString &path)
{
    LibraryListItem27 item;
    item.ID = id;
    item.name = name;
    item.nameNoExtension = name.section('.', 0, 0);
    item.path = path;
    item.thumbFile = QFileInfo(path).dir().absoluteFilePath(
        QFileInfo(path).completeBaseName() + ".jpg");
    return item;
}

} // namespace

void T_MediaLibraryCache::appendAndLength()
{
    MediaLibraryCache cache;
    QCOMPARE(cache.length(), 0);

    cache.append(makeItem("1", "one.mp4", "/media/one.mp4"));
    QCOMPARE(cache.length(), 1);
    QCOMPARE(cache.at(0).ID, QString("1"));
}

void T_MediaLibraryCache::prependInsertsAtFront()
{
    MediaLibraryCache cache;
    cache.append(makeItem("1", "one.mp4", "/media/one.mp4"));
    cache.prepend(makeItem("0", "zero.mp4", "/media/zero.mp4"));

    QCOMPARE(cache.length(), 2);
    QCOMPARE(cache.at(0).ID, QString("0"));
    QCOMPARE(cache.at(1).ID, QString("1"));
}

void T_MediaLibraryCache::atAndValueReturnItems()
{
    MediaLibraryCache cache;
    cache.append(makeItem("1", "one.mp4", "/media/one.mp4"));

    QCOMPARE(cache.at(0).ID, QString("1"));
    QCOMPARE(cache.value(0)->ID, QString("1"));
}

void T_MediaLibraryCache::indexOfReturnsPosition()
{
    MediaLibraryCache cache;
    cache.append(makeItem("1", "one.mp4", "/media/one.mp4"));
    cache.append(makeItem("2", "two.mp4", "/media/two.mp4"));

    QCOMPARE(cache.indexOf(makeItem("2", "two.mp4", "/media/two.mp4")), 1);
}

void T_MediaLibraryCache::removeDeletesById()
{
    MediaLibraryCache cache;
    cache.append(makeItem("1", "one.mp4", "/media/one.mp4"));
    cache.append(makeItem("2", "two.mp4", "/media/two.mp4"));

    cache.remove(makeItem("1", "one.mp4", "/media/one.mp4"));
    QCOMPARE(cache.length(), 1);
    QCOMPARE(cache.at(0).ID, QString("2"));
}

void T_MediaLibraryCache::updateReplacesById()
{
    MediaLibraryCache cache;
    cache.append(makeItem("1", "one.mp4", "/media/one.mp4"));

    LibraryListItem27 updated = makeItem("1", "one-renamed.mp4", "/media/one-renamed.mp4");
    cache.update(updated);
    QCOMPARE(cache.length(), 1);
    QCOMPARE(cache.at(0).name, QString("one-renamed.mp4"));
}

void T_MediaLibraryCache::clearEmptiesCache()
{
    MediaLibraryCache cache;
    cache.append(makeItem("1", "one.mp4", "/media/one.mp4"));
    cache.clear();
    QCOMPARE(cache.length(), 0);
}

void T_MediaLibraryCache::findItemByIdFound()
{
    MediaLibraryCache cache;
    cache.append(makeItem("1", "one.mp4", "/media/one.mp4"));
    cache.append(makeItem("2", "two.mp4", "/media/two.mp4"));

    LibraryListItem27 *item = cache.findItemByID("2");
    QVERIFY(item != nullptr);
    QCOMPARE(item->name, QString("two.mp4"));
}

void T_MediaLibraryCache::findItemByIdNotFound()
{
    MediaLibraryCache cache;
    cache.append(makeItem("1", "one.mp4", "/media/one.mp4"));
    QVERIFY(cache.findItemByID("999") == nullptr);
}

void T_MediaLibraryCache::findItemIndexByIdFound()
{
    MediaLibraryCache cache;
    cache.append(makeItem("1", "one.mp4", "/media/one.mp4"));
    cache.append(makeItem("2", "two.mp4", "/media/two.mp4"));
    QCOMPARE(cache.findItemIndexByID("2"), 1);
}

void T_MediaLibraryCache::findItemIndexByIdNotFound()
{
    MediaLibraryCache cache;
    cache.append(makeItem("1", "one.mp4", "/media/one.mp4"));
    QCOMPARE(cache.findItemIndexByID("999"), -1);
}

void T_MediaLibraryCache::findItemByNameNoExtension()
{
    MediaLibraryCache cache;
    cache.append(makeItem("1", "one.mp4", "/media/one.mp4"));

    LibraryListItem27 *item = cache.findItemByNameNoExtension("ONE"); // case-insensitive
    QVERIFY(item != nullptr);
    QCOMPARE(item->ID, QString("1"));
}

void T_MediaLibraryCache::findItemByName()
{
    MediaLibraryCache cache;
    cache.append(makeItem("1", "one.mp4", "/media/one.mp4"));

    LibraryListItem27 *item = cache.findItemByName("ONE.MP4"); // case-insensitive
    QVERIFY(item != nullptr);
    QCOMPARE(item->ID, QString("1"));
}

void T_MediaLibraryCache::findItemByNameNotFound()
{
    MediaLibraryCache cache;
    cache.append(makeItem("1", "one.mp4", "/media/one.mp4"));
    QVERIFY(cache.findItemByName("missing.mp4") == nullptr);
    QVERIFY(cache.findItemByNameNoExtension("missing") == nullptr);
}

void T_MediaLibraryCache::findItemByMediaPath()
{
    MediaLibraryCache cache;
    cache.append(makeItem("1", "one.mp4", "/media/one.mp4"));

    LibraryListItem27 *item = cache.findItemByMediaPath("/MEDIA/ONE.MP4");
    QVERIFY(item != nullptr);
    QCOMPARE(item->ID, QString("1"));
}

void T_MediaLibraryCache::findItemByPartialMediaPathStartsWith()
{
    MediaLibraryCache cache;
    cache.append(makeItem("1", "one.mp4", "/media/sub/one.mp4"));

    LibraryListItem27 *item = cache.findItemByPartialMediaPath("/media/sub");
    QVERIFY(item != nullptr);
    QCOMPARE(item->ID, QString("1"));
}

void T_MediaLibraryCache::findItemByPartialMediaPathEndsWith()
{
    MediaLibraryCache cache;
    cache.append(makeItem("1", "one.mp4", "/media/sub/one.mp4"));

    LibraryListItem27 *item = cache.findItemByPartialMediaPath("one.mp4");
    QVERIFY(item != nullptr);
    QCOMPARE(item->ID, QString("1"));
}

void T_MediaLibraryCache::findItemByThumbPath()
{
    MediaLibraryCache cache;
    cache.append(makeItem("1", "one.mp4", "/media/one.mp4"));

    LibraryListItem27 *item = cache.findItemByThumbPath("/media/one.jpg");
    QVERIFY(item != nullptr);
    QCOMPARE(item->ID, QString("1"));
}

void T_MediaLibraryCache::findItemByPartialThumbPath()
{
    MediaLibraryCache cache;
    cache.append(makeItem("1", "one.mp4", "/media/one.mp4"));

    LibraryListItem27 *item = cache.findItemByPartialThumbPath("one.jpg");
    QVERIFY(item != nullptr);
    QCOMPARE(item->ID, QString("1"));
}

void T_MediaLibraryCache::findItemBySubtitle()
{
    MediaLibraryCache cache;
    LibraryListItem27 item = makeItem("1", "one.mp4", "/media/one.mp4");
    item.metadata.subtitle = "My Subtitle";
    cache.append(item);

    LibraryListItem27 *found = cache.findItemBySubtitle("my subtitle");
    QVERIFY(found != nullptr);
    QCOMPARE(found->ID, QString("1"));
}

void T_MediaLibraryCache::findItemByPartialSubtitle()
{
    MediaLibraryCache cache;
    LibraryListItem27 item = makeItem("1", "one.mp4", "/media/one.mp4");
    item.metadata.subtitle = "A long descriptive subtitle";
    cache.append(item);

    // Partial matching is prefix/suffix (case-insensitive).
    LibraryListItem27 *found = cache.findItemByPartialSubtitle("subtitle");
    QVERIFY(found != nullptr);
    QCOMPARE(found->ID, QString("1"));
    found = cache.findItemByPartialSubtitle("a long");
    QVERIFY(found != nullptr);
    QCOMPARE(found->ID, QString("1"));
    // A middle fragment does not match.
    QVERIFY(cache.findItemByPartialSubtitle("descriptive") == nullptr);
}

void T_MediaLibraryCache::findItemByAltScript()
{
    MediaLibraryCache cache;
    LibraryListItem27 item = makeItem("1", "one.mp4", "/media/one.mp4");
    ScriptInfo alt;
    alt.filename = "alt-script";
    alt.type = ScriptType::ALTERNATE;
    item.metadata.scripts.append(alt);
    cache.append(item);

    LibraryListItem27 *found = cache.findItemByAltScript("ALT-SCRIPT");
    QVERIFY(found != nullptr);
    QCOMPARE(found->ID, QString("1"));
}

void T_MediaLibraryCache::findItemByAltScriptIgnoresMainScripts()
{
    MediaLibraryCache cache;
    LibraryListItem27 item = makeItem("1", "one.mp4", "/media/one.mp4");
    ScriptInfo main;
    main.filename = "main-script";
    main.type = ScriptType::MAIN;
    item.metadata.scripts.append(main);
    cache.append(item);

    // A MAIN script must not be matched by the alt-script lookup.
    QVERIFY(cache.findItemByAltScript("main-script") == nullptr);
}

void T_MediaLibraryCache::findItemByPartialAltScript()
{
    MediaLibraryCache cache;
    LibraryListItem27 item = makeItem("1", "one.mp4", "/media/one.mp4");
    ScriptInfo alt;
    alt.filename = "my-alternate-script";
    alt.type = ScriptType::ALTERNATE;
    item.metadata.scripts.append(alt);
    cache.append(item);

    // Partial matching is prefix/suffix (case-insensitive).
    LibraryListItem27 *found = cache.findItemByPartialAltScript("my-alternate");
    QVERIFY(found != nullptr);
    QCOMPARE(found->ID, QString("1"));
    found = cache.findItemByPartialAltScript("SCRIPT");
    QVERIFY(found != nullptr);
    QCOMPARE(found->ID, QString("1"));
    // A middle fragment does not match.
    QVERIFY(cache.findItemByPartialAltScript("alternate") == nullptr);
}

void T_MediaLibraryCache::findItemByMetadataKey()
{
    MediaLibraryCache cache;
    LibraryListItem27 item = makeItem("1", "one.mp4", "/media/one.mp4");
    item.metadata.key = "some-key";
    cache.append(item);

    LibraryListItem27 *found = cache.findItemByMetadataKey("some-key");
    QVERIFY(found != nullptr);
    QCOMPARE(found->ID, QString("1"));
}

void T_MediaLibraryCache::findItemByMetadataKeyIsCaseSensitive()
{
    MediaLibraryCache cache;
    LibraryListItem27 item = makeItem("1", "one.mp4", "/media/one.mp4");
    item.metadata.key = "Some-Key";
    cache.append(item);

    // findItemByMetadataKey uses an exact (case-sensitive) comparison.
    QVERIFY(cache.findItemByMetadataKey("some-key") == nullptr);
    QVERIFY(cache.findItemByMetadataKey("Some-Key") != nullptr);
}

void T_MediaLibraryCache::findItemByReferenceById()
{
    MediaLibraryCache cache;
    cache.append(makeItem("1", "one.mp4", "/media/one.mp4"));

    // The reference item's ID matches an item in the cache.
    LibraryListItem27 reference = makeItem("1", "irrelevant.mp4", "/irrelevant.mp4");
    LibraryListItem27 *found = cache.findItemByReference(&reference);
    QVERIFY(found != nullptr);
    QCOMPARE(found->ID, QString("1"));
}

void T_MediaLibraryCache::findItemByReferenceByName()
{
    MediaLibraryCache cache;
    cache.append(makeItem("1", "one.mp4", "/media/one.mp4"));

    // ID doesn't match, so it falls back to the name-without-extension lookup.
    LibraryListItem27 reference = makeItem("999", "one.mp4", "/irrelevant.mp4");
    LibraryListItem27 *found = cache.findItemByReference(&reference);
    QVERIFY(found != nullptr);
    QCOMPARE(found->ID, QString("1"));
}

void T_MediaLibraryCache::findItemByReferenceByPath()
{
    MediaLibraryCache cache;
    cache.append(makeItem("1", "one.mp4", "/media/one.mp4"));

    // Neither ID nor name match, so it falls back to the path lookup.
    LibraryListItem27 reference = makeItem("999", "other.mp4", "/media/one.mp4");
    LibraryListItem27 *found = cache.findItemByReference(&reference);
    QVERIFY(found != nullptr);
    QCOMPARE(found->ID, QString("1"));
}

void T_MediaLibraryCache::getProgressReflectsPosition()
{
    MediaLibraryCache cache;
    LibraryListItem27 a = makeItem("1", "a.mp4", "/media/a.mp4");
    LibraryListItem27 b = makeItem("2", "b.mp4", "/media/b.mp4");
    cache.append(a);
    cache.append(b);

    QCOMPARE(cache.getProgress(a), 0.0);
    QCOMPARE(cache.getProgress(b), 50.0);
}

