#ifndef T_FILEUTIL_H
#define T_FILEUTIL_H

#include <QObject>

// Unit tests for XFileUtil: path/name helpers, funscript path generation,
// directory relationship checks and recursive file search.
class T_FileUtil : public QObject
{
    Q_OBJECT

private slots:
    // getNameNoExtension.
    void getNameNoExtensionWithExtension();
    void getNameNoExtensionPlain();
    void getNameNoExtensionMultiDot();

    // getPathNoExtension.
    void getPathNoExtensionWithDir();
    void getPathNoExtensionNoDir();

    // getSeperator.
    void getSeperatorForward();
    void getSeperatorBackward();

    // getFunscriptPaths.
    void getFunscriptPathsSingleExtension();
    void getFunscriptPathsMultipleExtensions();
    void getFunscriptPathsTrailingSlash();

    // Directory relationship checks.
    void isDirParentChildOrEqualSame();
    void isDirParentChildOrEqualParent();
    void isDirParentChildOrEqualChild();
    void isDirParentChildOrEqualUnrelated();
    void isDirParentOrEqual();
    void isDirChildOrEqual();

    // searchForFileRecursive.
    void searchForFileRecursiveFindsNested();
    void searchForFileRecursiveNotFound();
};

#endif // T_FILEUTIL_H
