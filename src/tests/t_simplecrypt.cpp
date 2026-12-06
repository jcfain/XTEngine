#include "t_simplecrypt.h"

#include <QTest>

#include "lib/tool/simplecrypt.h"

void T_SimpleCrypt::encryptDecryptStringRoundTrip()
{
    SimpleCrypt encryptor(0x1234567890ABCDEF);
    const QString plaintext = "hello world";
    const QString encrypted = encryptor.encryptToString(plaintext);
    QVERIFY(!encrypted.isEmpty());
    QVERIFY(encrypted != plaintext);

    SimpleCrypt decryptor(0x1234567890ABCDEF);
    QCOMPARE(decryptor.decryptToString(encrypted), plaintext);
}

void T_SimpleCrypt::encryptDecryptByteArrayRoundTrip()
{
    SimpleCrypt encryptor(0xFEDCBA0987654321);
    const QByteArray plaintext = QByteArray::fromBase64("aGVsbG8=\x00\x01\x02binary");
    const QByteArray encrypted = encryptor.encryptToByteArray(plaintext);
    QVERIFY(!encrypted.isEmpty());

    SimpleCrypt decryptor(0xFEDCBA0987654321);
    QCOMPARE(decryptor.decryptToByteArray(encrypted), plaintext);
}

void T_SimpleCrypt::encryptDecryptEmptyStringRoundTrip()
{
    SimpleCrypt encryptor(0x0123456789ABCDEF);
    const QString encrypted = encryptor.encryptToString(QString());
    QVERIFY(!encrypted.isEmpty());

    SimpleCrypt decryptor(0x0123456789ABCDEF);
    QCOMPARE(decryptor.decryptToString(encrypted), QString());
}

void T_SimpleCrypt::encryptDecryptUnicodeStringRoundTrip()
{
    SimpleCrypt encryptor(0x0123456789ABCDEF);
    const QString plaintext = QString::fromUtf8("héllo wörld 世界");
    const QString encrypted = encryptor.encryptToString(plaintext);

    SimpleCrypt decryptor(0x0123456789ABCDEF);
    QCOMPARE(decryptor.decryptToString(encrypted), plaintext);
}

void T_SimpleCrypt::noKeyFailsWithNoKeyError()
{
    SimpleCrypt encryptor;
    QVERIFY(!encryptor.hasKey());

    const QByteArray encrypted = encryptor.encryptToByteArray(QStringLiteral("data"));
    QVERIFY(encrypted.isEmpty());
    QCOMPARE(encryptor.lastError(), SimpleCrypt::ErrorNoKeySet);

    SimpleCrypt decryptor;
    const QByteArray decrypted = decryptor.decryptToByteArray(encrypted);
    QVERIFY(decrypted.isEmpty());
    QCOMPARE(decryptor.lastError(), SimpleCrypt::ErrorNoKeySet);
}

void T_SimpleCrypt::hasKeyReflectsKeyState()
{
    SimpleCrypt encryptor;
    QVERIFY(!encryptor.hasKey());

    encryptor.setKey(0x1234);
    QVERIFY(encryptor.hasKey());
}

void T_SimpleCrypt::wrongKeyFailsIntegrityCheck()
{
    SimpleCrypt encryptor(0x1111111111111111);
    const QString encrypted = encryptor.encryptToString(QStringLiteral("secret"));
    QVERIFY(!encrypted.isEmpty());

    SimpleCrypt decryptor(0x2222222222222222);
    QCOMPARE(decryptor.decryptToString(encrypted), QString());
    QCOMPARE(decryptor.lastError(), SimpleCrypt::ErrorIntegrityFailed);
}

void T_SimpleCrypt::checksumModeRoundTrip()
{
    SimpleCrypt encryptor(0x0123456789ABCDEF);
    encryptor.setIntegrityProtectionMode(SimpleCrypt::ProtectionChecksum);
    const QString encrypted = encryptor.encryptToString(QStringLiteral("checksum mode"));

    SimpleCrypt decryptor(0x0123456789ABCDEF);
    QCOMPARE(decryptor.decryptToString(encrypted), QStringLiteral("checksum mode"));
}

void T_SimpleCrypt::hashModeRoundTrip()
{
    SimpleCrypt encryptor(0x0123456789ABCDEF);
    encryptor.setIntegrityProtectionMode(SimpleCrypt::ProtectionHash);
    const QString encrypted = encryptor.encryptToString(QStringLiteral("hash mode"));

    SimpleCrypt decryptor(0x0123456789ABCDEF);
    QCOMPARE(decryptor.decryptToString(encrypted), QStringLiteral("hash mode"));
}

void T_SimpleCrypt::hashModeWrongKeyFailsIntegrityCheck()
{
    SimpleCrypt encryptor(0x1111111111111111);
    encryptor.setIntegrityProtectionMode(SimpleCrypt::ProtectionHash);
    const QString encrypted = encryptor.encryptToString(QStringLiteral("secret"));

    SimpleCrypt decryptor(0x2222222222222222);
    QCOMPARE(decryptor.decryptToString(encrypted), QString());
    QCOMPARE(decryptor.lastError(), SimpleCrypt::ErrorIntegrityFailed);
}

void T_SimpleCrypt::compressionNeverRoundTrip()
{
    SimpleCrypt encryptor(0x0123456789ABCDEF);
    encryptor.setCompressionMode(SimpleCrypt::CompressionNever);
    const QString encrypted = encryptor.encryptToString(QStringLiteral("short"));

    SimpleCrypt decryptor(0x0123456789ABCDEF);
    QCOMPARE(decryptor.decryptToString(encrypted), QStringLiteral("short"));
}

void T_SimpleCrypt::compressionAlwaysRoundTrip()
{
    SimpleCrypt encryptor(0x0123456789ABCDEF);
    encryptor.setCompressionMode(SimpleCrypt::CompressionAlways);
    // Even a short string must round-trip when compression is forced on.
    const QString encrypted = encryptor.encryptToString(QStringLiteral("short"));

    SimpleCrypt decryptor(0x0123456789ABCDEF);
    QCOMPARE(decryptor.decryptToString(encrypted), QStringLiteral("short"));
}

void T_SimpleCrypt::encryptionIsNotDeterministic()
{
    // A random prefix byte is prepended before encryption, so two encryptions
    // of the same plaintext with the same key produce different ciphertexts.
    SimpleCrypt encryptor(0x0123456789ABCDEF);
    const QString first = encryptor.encryptToString(QStringLiteral("same"));
    const QString second = encryptor.encryptToString(QStringLiteral("same"));
    QVERIFY(first != second);
}

void T_SimpleCrypt::lastErrorClearedAfterSuccess()
{
    SimpleCrypt encryptor(0x0123456789ABCDEF);
    encryptor.encryptToString(QStringLiteral("ok"));
    QCOMPARE(encryptor.lastError(), SimpleCrypt::ErrorNoError);

    SimpleCrypt decryptor(0x0123456789ABCDEF);
    decryptor.decryptToString(encryptor.encryptToString(QStringLiteral("ok")));
    QCOMPARE(decryptor.lastError(), SimpleCrypt::ErrorNoError);
}
