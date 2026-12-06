#include "t_loghandler.h"

#include <QTest>

#include "lib/handler/loghandler.h"

void T_LogHandler::getLevelMapsAllLevels()
{
    QCOMPARE(LogHandler::getLevel(XLogLevel::Debuging), QString("Debug"));
    QCOMPARE(LogHandler::getLevel(XLogLevel::Information), QString("Information"));
    QCOMPARE(LogHandler::getLevel(XLogLevel::Warning), QString("Warning"));
    QCOMPARE(LogHandler::getLevel(XLogLevel::Critical), QString("Error"));
}

void T_LogHandler::userDebugFlagRoundTrips()
{
    const bool original = LogHandler::getUserDebug();
    LogHandler::setUserDebug(true);
    QVERIFY(LogHandler::getUserDebug());
    LogHandler::setUserDebug(false);
    QVERIFY(!LogHandler::getUserDebug());
    // Restore so other tests see the default state.
    LogHandler::setUserDebug(original);
}

void T_LogHandler::logFunctionsDoNotCrash()
{
    // These write to the Qt message handler / in-memory store only.
    LogHandler::Debug("test debug message");
    LogHandler::Info("test info message");
    LogHandler::Warn("test warn message");
    LogHandler::Error("test error message");
    QVERIFY(true);
}
