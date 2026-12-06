#ifndef T_CRYPTHANDLER_H
#define T_CRYPTHANDLER_H

#include <QObject>

// Unit tests for CryptHandler: password hashing (Keccak-512) and verification.
class T_CryptHandler : public QObject
{
    Q_OBJECT

private slots:
    // encryptPass - deterministic Keccak-512 hex.
    void encryptPassIsDeterministic();
    void encryptPassMatchesKeccak512();
    void encryptPassProduces128HexChars();

    // checkPass - verifies a password against a stored hash.
    void checkPassCorrectPassword();
    void checkPassIncorrectPassword();
};

#endif // T_CRYPTHANDLER_H
