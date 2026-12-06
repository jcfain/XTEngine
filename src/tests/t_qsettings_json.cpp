#include "t_qsettings_json.h"

#include <QSettings>
#include <QTemporaryDir>
#include <QTest>

#include "lib/tool/qsettings_json.h"

void T_QSettingsJson::jsonFormatIsUsable()
{
    // The format constant must be a non-native (plugin) format.
    QVERIFY(JSONSettingsFormatter::JsonFormat != QSettings::NativeFormat);
}

void T_QSettingsJson::scalarRoundTrip()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const QString path = tempDir.filePath("settings.json");

    {
        QSettings settings(path, JSONSettingsFormatter::JsonFormat);
        settings.setValue("string", "hello");
        settings.setValue("int", 42);
        settings.setValue("bool", true);
        settings.sync();
    }

    QSettings settings(path, JSONSettingsFormatter::JsonFormat);
    QCOMPARE(settings.value("string").toString(), QString("hello"));
    QCOMPARE(settings.value("int").toInt(), 42);
    QCOMPARE(settings.value("bool").toBool(), true);
}

void T_QSettingsJson::listRoundTrip()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const QString path = tempDir.filePath("settings.json");

    {
        QSettings settings(path, JSONSettingsFormatter::JsonFormat);
        settings.setValue("list", QStringList() << "a" << "b" << "c");
        settings.sync();
    }

    QSettings settings(path, JSONSettingsFormatter::JsonFormat);
    QCOMPARE(settings.value("list").toStringList(), QStringList() << "a" << "b" << "c");
}

void T_QSettingsJson::nestedKeyRoundTrip()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const QString path = tempDir.filePath("settings.json");

    {
        QSettings settings(path, JSONSettingsFormatter::JsonFormat);
        settings.setValue("section/inner", "value");
        settings.sync();
    }

    QSettings settings(path, JSONSettingsFormatter::JsonFormat);
    QCOMPARE(settings.value("section/inner").toString(), QString("value"));
}

void T_QSettingsJson::missingKeyReturnsDefault()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const QString path = tempDir.filePath("settings.json");

    QSettings settings(path, JSONSettingsFormatter::JsonFormat);
    QCOMPARE(settings.value("does/not/exist", "fallback").toString(), QString("fallback"));
}
