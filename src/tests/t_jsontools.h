#ifndef T_JSONTOOLS_H
#define T_JSONTOOLS_H

#include <QObject>

// Unit tests for JsonTools: small JSON conversion helpers.
class T_JsonTools : public QObject
{
    Q_OBJECT

private slots:
    void toStringListEmptyArray();
    void toStringListStrings();
    void toStringListNonStringValues();
};

#endif // T_JSONTOOLS_H
