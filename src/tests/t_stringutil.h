#ifndef T_STRINGUTIL_H
#define T_STRINGUTIL_H

#include <QObject>

// Unit tests for StringUtil: string similarity (Levenshtein-based).
class T_StringUtil : public QObject
{
    Q_OBJECT

private slots:
    void similarityIdenticalStrings();
    void similarityBothEmpty();
    void similarityKnownEditDistance();
    void similarityOneEdit();
    void similarityEmptyVsNonEmpty();
};

#endif // T_STRINGUTIL_H
