#ifndef T_MEDIAACTIONS_H
#define T_MEDIAACTIONS_H

#include <QObject>

// Unit tests for MediaActions: the static action registry used to map
// gamepad/keyboard buttons to media and TCode actions.
//
// The registry is a set of static maps shared across the process, so the
// tests use unique action names and clean them up in cleanupTestCase.
class T_MediaActions : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void cleanupTestCase();

    void addAndHasTCodeAction();
    void addAndHasChannelProfileAction();
    void getOtherActionsByType();
    void getOtherActionsNoneMergesBoth();
    void removeAction();
    void editAction();
};

#endif // T_MEDIAACTIONS_H
