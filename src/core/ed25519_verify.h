#pragma once

#include <QByteArray>
#include <QByteArrayView>

namespace mvpview {

// Verifies an RFC 8032 Ed25519 signature over `message` using a 32-byte raw public key
// and a 64-byte raw signature. Rejects non-canonical scalars (S >= L) and invalid points.
[[nodiscard]] bool verifyEd25519Signature(QByteArrayView publicKey,
                                          QByteArrayView message,
                                          QByteArrayView signature);

} // namespace mvpview
