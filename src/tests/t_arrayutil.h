#ifndef T_ARRAYUTIL_H
#define T_ARRAYUTIL_H

#include <QObject>

// Unit tests for ArrayUtil: generic FindByValue lookup over a QList.
class T_ArrayUtil : public QObject
{
    Q_OBJECT

private slots:
    void findByValueFound();
    void findByValueNotFound();
    void findByValueReturnsFirstMatch();
};

#endif // T_ARRAYUTIL_H
