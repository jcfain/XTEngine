#ifndef T_QSETTINGS_JSON_H
#define T_QSETTINGS_JSON_H

#include <QObject>

// Unit tests for JSONSettingsFormatter: the JSON QSettings backend used for
// settings import/export.
//
// Values are round-tripped through a QSettings instance using the JSON format
// against a temporary file, covering scalars, lists and nested keys.
class T_QSettingsJson : public QObject
{
    Q_OBJECT

private slots:
    void jsonFormatIsUsable();
    void scalarRoundTrip();
    void listRoundTrip();
    void nestedKeyRoundTrip();
    void missingKeyReturnsDefault();
};

#endif // T_QSETTINGS_JSON_H
