#include "t_fileutil.h"

#include <QDir>
#include <QTemporaryDir>
#include <QTest>

#include "lib/tool/file-util.h"

void T_FileUtil::getNameNoExtensionWithExtension()
{
    QCOMPARE(XFileUtil::getNameNoExtension("/path/file.mp4"), QString("file"));
    QCOMPARE(XFileUtil::getNameNoExtension("file.mp4"), QString("file"));
}

void T_FileUtil::getNameNoExtensionPlain()
{
    // No extension: the whole name is returned.
    QCOMPARE(XFileUtil::getNameNoExtension("file"), QString("file"));
}

void T_FileUtil::getNameNoExtensionMultiDot()
{
    // Only the last extension is stripped.
    QCOMPARE(XFileUtil::getNameNoExtension("/path/archive.tar.gz"), QString("archive.tar"));
}

void T_FileUtil::getPathNoExtensionWithDir()
{
    QCOMPARE(XFileUtil::getPathNoExtension("/path/file.mp4"), QString("/path/file"));
}

void T_FileUtil::getPathNoExtensionNoDir()
{
    QCOMPARE(XFileUtil::getPathNoExtension("file"), QString("file"));
}

void T_FileUtil::getSeperatorForward()
{
    QCOMPARE(XFileUtil::getSeperator("/path/to"), QString("/"));
}

void T_FileUtil::getSeperatorBackward()
{
    QCOMPARE(XFileUtil::getSeperator("C:\\path\\to"), QString("\\"));
}

void T_FileUtil::getFunscriptPathsSingleExtension()
{
    QStringList paths = XFileUtil::getFunscriptPaths("video.mp4", QStringList() << ".funscript", "/library");
    QCOMPARE(paths, QStringList() << "/library/video.funscript");
}

void T_FileUtil::getFunscriptPathsMultipleExtensions()
{
    QStringList paths = XFileUtil::getFunscriptPaths("video.mp4",
                                                     QStringList() << ".funscript" << ".mfs",
                                                     "/library");
    QCOMPARE(paths, QStringList() << "/library/video.funscript" << "/library/video.mfs");
}

void T_FileUtil::getFunscriptPathsTrailingSlash()
{
    // A trailing slash in the directory must not produce a double separator.
    QStringList paths = XFileUtil::getFunscriptPaths("v.mp4", QStringList() << ".funscript", "/library/");
    QCOMPARE(paths, QStringList() << "/library/v.funscript");
}

void T_FileUtil::isDirParentChildOrEqualSame()
{
    QStringList messages;
    const bool result = XFileUtil::isDirParentChildOrEqual(
        QStringList() << "/a", "/a", "Library", messages);
    QVERIFY(result);
    QCOMPARE(messages.size(), 1);
}

void T_FileUtil::isDirParentChildOrEqualParent()
{
    QStringList messages;
    // /a is the parent of /a/b
    const bool result = XFileUtil::isDirParentChildOrEqual(
        QStringList() << "/a/b", "/a", "Library", messages);
    QVERIFY(result);
    QCOMPARE(messages.size(), 1);
}

void T_FileUtil::isDirParentChildOrEqualChild()
{
    QStringList messages;
    // /a/b is the child of /a
    const bool result = XFileUtil::isDirParentChildOrEqual(
        QStringList() << "/a", "/a/b", "Library", messages);
    QVERIFY(result);
    QCOMPARE(messages.size(), 1);
}

void T_FileUtil::isDirParentChildOrEqualUnrelated()
{
    QStringList messages;
    const bool result = XFileUtil::isDirParentChildOrEqual(
        QStringList() << "/a", "/b", "Library", messages);
    QVERIFY(!result);
    QVERIFY(messages.isEmpty());
}

void T_FileUtil::isDirParentOrEqual()
{
    QStringList messages;
    // equal
    QVERIFY(XFileUtil::isDirParentOrEqual(QStringList() << "/a", "/a", "Library", messages));
    messages.clear();
    // parent
    QVERIFY(XFileUtil::isDirParentOrEqual(QStringList() << "/a/b", "/a", "Library", messages));
    messages.clear();
    // child is not a parent
    QVERIFY(!XFileUtil::isDirParentOrEqual(QStringList() << "/a", "/a/b", "Library", messages));
}

void T_FileUtil::isDirChildOrEqual()
{
    QStringList messages;
    // equal
    QVERIFY(XFileUtil::isDirChildOrEqual(QStringList() << "/a", "/a", "Library", messages));
    messages.clear();
    // child
    QVERIFY(XFileUtil::isDirChildOrEqual(QStringList() << "/a", "/a/b", "Library", messages));
    messages.clear();
    // parent is not a child
    QVERIFY(!XFileUtil::isDirChildOrEqual(QStringList() << "/a/b", "/a", "Library", messages));
}

void T_FileUtil::searchForFileRecursiveFindsNested()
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

    const QString found = XFileUtil::searchForFileRecursive("video.mp4",
                                                            QStringList() << ".funscript",
                                                            tempDir.path(), false);
    QCOMPARE(found, funscriptPath);
}

void T_FileUtil::searchForFileRecursiveNotFound()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString found = XFileUtil::searchForFileRecursive("missing.mp4",
                                                            QStringList() << ".funscript",
                                                            tempDir.path(), false);
    QVERIFY(found.isEmpty());
}
