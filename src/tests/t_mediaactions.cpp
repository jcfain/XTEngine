#include "t_mediaactions.h"

#include <QTest>

#include "lib/lookup/MediaActions.h"

// Unique names so the tests never collide with actions registered elsewhere.
static const QString kTCodeAction = "TestTCodeAction_12345";
static const QString kProfileAction = "TestProfileAction_12345";
static const QString kTCodeActionRenamed = "TestTCodeActionRenamed_12345";

void T_MediaActions::initTestCase()
{
    // Start from a clean slate for the test-specific actions.
    MediaActions::RemoveOtherAction(kTCodeAction, ActionType::TCODE);
    MediaActions::RemoveOtherAction(kTCodeActionRenamed, ActionType::TCODE);
    MediaActions::RemoveOtherAction(kProfileAction, ActionType::CHANNEL_PROFILE);
}

void T_MediaActions::cleanupTestCase()
{
    MediaActions::RemoveOtherAction(kTCodeAction, ActionType::TCODE);
    MediaActions::RemoveOtherAction(kTCodeActionRenamed, ActionType::TCODE);
    MediaActions::RemoveOtherAction(kProfileAction, ActionType::CHANNEL_PROFILE);
}

void T_MediaActions::addAndHasTCodeAction()
{
    MediaActions::AddOtherAction(kTCodeAction, "Test TCode", ActionType::TCODE);
    QVERIFY(MediaActions::HasOtherAction(kTCodeAction, ActionType::TCODE));
    // A TCode action is not a channel-profile action.
    QVERIFY(!MediaActions::HasOtherAction(kTCodeAction, ActionType::CHANNEL_PROFILE));
}

void T_MediaActions::addAndHasChannelProfileAction()
{
    MediaActions::AddOtherAction(kProfileAction, "Test Profile", ActionType::CHANNEL_PROFILE);
    QVERIFY(MediaActions::HasOtherAction(kProfileAction, ActionType::CHANNEL_PROFILE));
    QVERIFY(!MediaActions::HasOtherAction(kProfileAction, ActionType::TCODE));
}

void T_MediaActions::getOtherActionsByType()
{
    MediaActions::AddOtherAction(kTCodeAction, "Test TCode", ActionType::TCODE);
    MediaActions::AddOtherAction(kProfileAction, "Test Profile", ActionType::CHANNEL_PROFILE);

    QMap<QString, QString> tcode = MediaActions::GetOtherActions(ActionType::TCODE);
    QVERIFY(tcode.contains(kTCodeAction));
    QVERIFY(!tcode.contains(kProfileAction));

    QMap<QString, QString> profile = MediaActions::GetOtherActions(ActionType::CHANNEL_PROFILE);
    QVERIFY(profile.contains(kProfileAction));
    QVERIFY(!profile.contains(kTCodeAction));
}

void T_MediaActions::getOtherActionsNoneMergesBoth()
{
    MediaActions::AddOtherAction(kTCodeAction, "Test TCode", ActionType::TCODE);
    MediaActions::AddOtherAction(kProfileAction, "Test Profile", ActionType::CHANNEL_PROFILE);

    QMap<QString, QString> all = MediaActions::GetOtherActions(ActionType::NONE);
    QVERIFY(all.contains(kTCodeAction));
    QVERIFY(all.contains(kProfileAction));
}

void T_MediaActions::removeAction()
{
    MediaActions::AddOtherAction(kTCodeAction, "Test TCode", ActionType::TCODE);
    QVERIFY(MediaActions::HasOtherAction(kTCodeAction, ActionType::TCODE));

    MediaActions::RemoveOtherAction(kTCodeAction, ActionType::TCODE);
    QVERIFY(!MediaActions::HasOtherAction(kTCodeAction, ActionType::TCODE));
}

void T_MediaActions::editAction()
{
    MediaActions::AddOtherAction(kTCodeAction, "Test TCode", ActionType::TCODE);
    QVERIFY(MediaActions::HasOtherAction(kTCodeAction, ActionType::TCODE));

    MediaActions::EditOtherAction(kTCodeAction, kTCodeActionRenamed, "Renamed", ActionType::TCODE);
    QVERIFY(!MediaActions::HasOtherAction(kTCodeAction, ActionType::TCODE));
    QVERIFY(MediaActions::HasOtherAction(kTCodeActionRenamed, ActionType::TCODE));
    QCOMPARE(MediaActions::GetOtherActions(ActionType::TCODE).value(kTCodeActionRenamed),
             QString("Renamed"));
}
