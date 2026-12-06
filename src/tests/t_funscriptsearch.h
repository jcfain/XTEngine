#ifndef T_FUNSCRIPTSEARCH_H
#define T_FUNSCRIPTSEARCH_H

#include <QObject>

// Unit tests for FunscriptSearch: locating funscripts for a media file.
//
// searchForFunscriptDeep is synchronous and tested directly. The public
// searchForFunscript is asynchronous (QtConcurrent) and emits searchFinish,
// so it is tested with QSignalSpy.
class T_FunscriptSearch : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();

    // searchForFunscriptDeep (synchronous).
    void searchDeepFindsNested();
    void searchDeepNotFound();
    void searchDeepRespectsExtensions();

    // searchForFunscript (asynchronous, emits searchFinish).
    void searchAsyncFindsCoLocated();
    void searchAsyncNotFoundEmitsEmpty();
};

#endif // T_FUNSCRIPTSEARCH_H
