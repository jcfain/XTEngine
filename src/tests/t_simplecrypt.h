#ifndef T_SIMPLECRYPT_H
#define T_SIMPLECRYPT_H

#include <QObject>

// Unit tests for SimpleCrypt: the AES-based string/byte-array encryption
// helper (round-trips, key handling, integrity modes, compression modes).
class T_SimpleCrypt : public QObject
{
    Q_OBJECT

private slots:
    // Basic round-trips.
    void encryptDecryptStringRoundTrip();
    void encryptDecryptByteArrayRoundTrip();
    void encryptDecryptEmptyStringRoundTrip();
    void encryptDecryptUnicodeStringRoundTrip();

    // Key handling.
    void noKeyFailsWithNoKeyError();
    void hasKeyReflectsKeyState();
    void wrongKeyFailsIntegrityCheck();

    // Integrity protection modes.
    void checksumModeRoundTrip();
    void hashModeRoundTrip();
    void hashModeWrongKeyFailsIntegrityCheck();

    // Compression modes.
    void compressionNeverRoundTrip();
    void compressionAlwaysRoundTrip();

    // Behavioural properties.
    void encryptionIsNotDeterministic();
    void lastErrorClearedAfterSuccess();
};

#endif // T_SIMPLECRYPT_H
