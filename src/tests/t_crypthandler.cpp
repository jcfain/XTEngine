#include "t_crypthandler.h"

#include <QCryptographicHash>
#include <QTest>

#include "lib/handler/crypthandler.h"

void T_CryptHandler::encryptPassIsDeterministic()
{
    QCOMPARE(CryptHandler::encryptPass("password"), CryptHandler::encryptPass("password"));
}

void T_CryptHandler::encryptPassMatchesKeccak512()
{
    // encryptPass is a plain Keccak-512 of the UTF-8 password, in hex.
    const QString pass = "s3cret!";
    QCOMPARE(CryptHandler::encryptPass(pass),
             QString(QCryptographicHash::hash(pass.toUtf8(), QCryptographicHash::Keccak_512).toHex()));
}

void T_CryptHandler::encryptPassProduces128HexChars()
{
    // Keccak-512 is 512 bits = 64 bytes = 128 hex characters.
    const QString hash = CryptHandler::encryptPass("anything");
    QCOMPARE(hash.length(), 128);
    for(int i = 0; i < hash.length(); i++) {
        QVERIFY2(hash.at(i).isDigit() || (hash.at(i) >= 'a' && hash.at(i) <= 'f'),
                 qPrintable(QString("non-hex char at %1: %2").arg(i).arg(hash.at(i).toLatin1())));
    }
}

void T_CryptHandler::checkPassCorrectPassword()
{
    const QString hashed = CryptHandler::encryptPass("correct horse battery staple");
    QCOMPARE(CryptHandler::checkPass("correct horse battery staple", hashed),
             PasswordResponse::CORRECT);
}

void T_CryptHandler::checkPassIncorrectPassword()
{
    const QString hashed = CryptHandler::encryptPass("correct horse battery staple");
    QCOMPARE(CryptHandler::checkPass("wrong", hashed), PasswordResponse::INCORRECT);
}
