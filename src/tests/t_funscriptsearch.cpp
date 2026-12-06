#include "t_funscriptsearch.h"

#include <QDir>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include "lib/tool/funscriptsearch.h"
#include "lib/lookup/tcodechannellookup.h"

void T_FunscriptSearch::initTestCase()
{
    // The MFS fallback in the search path reads the valid MFS extensions from
    // the channel lookup, so give it a Default profile.
    TCodeChannelLookup::instance()->load(nullptr, true);
}

// ---------------------------------------------------------------------------
// searchForFunscriptDeep (synchronous)
// ---------------------------------------------------------------------------

void T_FunscriptSearch::searchDeepFindsNested()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    QDir dir(tempDir.path());
    QVERIFY(dir.mkdir("sub"));
    const QString funscriptPath = dir.filePath("sub/video.funscript");
    {
        QFile file(funscriptPath);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("funscript");
    }

    FunscriptSearch search;
    const QString found = search.searchForFunscriptDeep("video.mp4",
                                                        QStringList() << tempDir.path(),
                                                        QStringList() << ".funscript");
    QCOMPARE(found, funscriptPath);
}

void T_FunscriptSearch::searchDeepNotFound()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    FunscriptSearch search;
    const QString found = search.searchForFunscriptDeep("video.mp4",
                                                        QStringList() << tempDir.path(),
                                                        QStringList() << ".funscript");
    QVERIFY(found.isEmpty());
}

void T_FunscriptSearch::searchDeepRespectsExtensions()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    // Only a .mfs file exists; searching for .funscript must not find it.
    {
        QFile file(tempDir.filePath("video.mfs"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("mfs");
    }

    FunscriptSearch search;
    const QString found = search.searchForFunscriptDeep("video.mp4",
                                                        QStringList() << tempDir.path(),
                                                        QStringList() << ".funscript");
    QVERIFY(found.isEmpty());
}

// ---------------------------------------------------------------------------
// searchForFunscript (asynchronous)
// ---------------------------------------------------------------------------

void T_FunscriptSearch::searchAsyncFindsCoLocated()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const QString mediaPath = tempDir.filePath("video.mp4");
    const QString funscriptPath = tempDir.filePath("video.funscript");
    {
        QFile file(funscriptPath);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("funscript");
    }

    FunscriptSearch search;
    QSignalSpy spy(&search, &FunscriptSearch::searchFinish);
    search.searchForFunscript(mediaPath, QStringList() << tempDir.path(), -1,
                              QStringList() << ".funscript");
    QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 5000);

    QList<QVariant> args = spy.takeFirst();
    QCOMPARE(args.at(0).toString(), mediaPath);
    QCOMPARE(args.at(1).toString(), funscriptPath);
}

void T_FunscriptSearch::searchAsyncNotFoundEmitsEmpty()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const QString mediaPath = tempDir.filePath("video.mp4");
    // No funscript anywhere under the search path.

    FunscriptSearch search;
    QSignalSpy spy(&search, &FunscriptSearch::searchFinish);
    search.searchForFunscript(mediaPath, QStringList() << tempDir.path(), -1,
                              QStringList() << ".funscript");
    QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 5000);

    QList<QVariant> args = spy.takeFirst();
    QCOMPARE(args.at(0).toString(), mediaPath);
    QVERIFY(args.at(1).toString().isEmpty());
}
