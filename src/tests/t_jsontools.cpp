#include "t_jsontools.h"

#include <QJsonArray>
#include <QTest>

#include "lib/tool/jsontools.h"

void T_JsonTools::toStringListEmptyArray()
{
    QStringList result = JsonTools::toStringList(QJsonArray());
    QVERIFY(result.isEmpty());
}

void T_JsonTools::toStringListStrings()
{
    QJsonArray array;
    array.append("alpha");
    array.append("beta");
    array.append("gamma");

    QStringList result = JsonTools::toStringList(array);
    QCOMPARE(result, QStringList() << "alpha" << "beta" << "gamma");
}

void T_JsonTools::toStringListNonStringValues()
{
    // Non-string values are converted with QJsonValue::toString(), which
    // returns an empty string for non-string JSON values.
    QJsonArray array;
    array.append("text");
    array.append(42);
    array.append(3.5);

    QStringList result = JsonTools::toStringList(array);
    QCOMPARE(result, QStringList() << "text" << QString() << QString());
}
