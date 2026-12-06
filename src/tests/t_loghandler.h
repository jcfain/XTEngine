#ifndef T_LOGHANDLER_H
#define T_LOGHANDLER_H

#include <QObject>

// Unit tests for LogHandler: the static logging facade.
//
// The level mapping and the user-debug flag are tested directly; the log
// functions are exercised for side-effect-freeness (they only write to the
// Qt message handler / an in-memory store, never to the real user settings).
class T_LogHandler : public QObject
{
    Q_OBJECT

private slots:
    void getLevelMapsAllLevels();
    void userDebugFlagRoundTrips();
    void logFunctionsDoNotCrash();
};

#endif // T_LOGHANDLER_H
