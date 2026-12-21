#include "core/ed25519_verify.h"

#include <QCryptographicHash>

#include <array>
#include <cstddef>
#include <cstdint>

namespace mvpview {
namespace {

// Field element modulo p = 2^255 - 19 using 16 limbs of 16 bits each (radix 2^16).
using Fe = std::array<int64_t, 16>;

// Curve order L = 2^252 + 27742317777372353535851937790883648493 (little-endian).
constexpr std::array<uint8_t, 32> kOrderL{
    0xed, 0xd3, 0xf5, 0x5c, 0x1a, 0x63, 0x12, 0x58,
    0xd6, 0x9c, 0xf7, 0xa2, 0xde, 0xf9, 0xde, 0x14,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10,
};

// Prime p = 2^255 - 19 (little-endian).
constexpr std::array<uint8_t, 32> kPrimeP{
    0xed, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x7f,
};

// Twisted Edwards constant d = -121665 / 121666 mod p.
constexpr Fe kConstD{
    0x78a3, 0x1359, 0x4dca, 0x75eb, 0xd8ab, 0x4141, 0x0a4d, 0x0070,
    0xe898, 0x7779, 0x4079, 0x8cc7, 0xfe73, 0x2b6f, 0x6cee, 0x5203,
};

// 2 * d mod p.
constexpr Fe kConstD2{
    0xf159, 0x26b2, 0x9b94, 0xebd6, 0xb156, 0x8283, 0x149a, 0x00e0,
    0xd130, 0xeef3, 0x80f2, 0x198e, 0xfce7, 0x56df, 0xd9dc, 0x2406,
};

// Base point B = (Bx, By) from RFC 8032 Section 5.1.
constexpr Fe kBaseX{
    0xd51a, 0x8f25, 0x2d60, 0xc956, 0xa7b2, 0x9525, 0xc760, 0x692c,
    0xdc5c, 0xfdd6, 0xe231, 0xc0a4, 0x53fe, 0xcd6e, 0x36d3, 0x2169,
};
constexpr Fe kBaseY{
    0x6658, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666,
    0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666,
};

// sqrt(-1) mod p = 2^((p-1)/4) mod p.
constexpr Fe kSqrtM1{
    0xa0b0, 0x4a0e, 0x1b27, 0xc4ee, 0xe478, 0xad2f, 0x1806, 0x2f43,
    0xd7a7, 0x3dfb, 0x0099, 0x2b4d, 0xdf0b, 0x4fc1, 0x2480, 0x2b83,
};

constexpr Fe kFeZero{};
constexpr Fe kFeOne{1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};

void feCarry(Fe& o) {
    for (std::size_t i = 0; i < 16; ++i) {
        o[i] += int64_t{1} << 16;
        const int64_t c = o[i] >> 16;
        if (i < 15) {
            o[i + 1] += c - 1;
        } else {
            o[0] += 38 * (c - 1);
        }
        o[i] -= c << 16;
    }
}

void feSwap(Fe& p, Fe& q, int64_t bit) {
    const int64_t mask = ~(bit - 1);
    for (std::size_t i = 0; i < 16; ++i) {
        const int64_t t = mask & (p[i] ^ q[i]);
        p[i] ^= t;
        q[i] ^= t;
    }
}

Fe feAdd(const Fe& a, const Fe& b) {
    Fe o{};
    for (std::size_t i = 0; i < 16; ++i) o[i] = a[i] + b[i];
    return o;
}

Fe feSub(const Fe& a, const Fe& b) {
    Fe o{};
    for (std::size_t i = 0; i < 16; ++i) o[i] = a[i] - b[i];
    return o;
}

Fe feMul(const Fe& a, const Fe& b) {
    std::array<int64_t, 31> t{};
    for (std::size_t i = 0; i < 16; ++i) {
        for (std::size_t j = 0; j < 16; ++j) {
            t[i + j] += a[i] * b[j];
        }
    }
    for (std::size_t i = 0; i < 15; ++i) {
        t[i] += 38 * t[i + 16];
    }
    Fe o{};
    for (std::size_t i = 0; i < 16; ++i) o[i] = t[i];
    feCarry(o);
    feCarry(o);
    return o;
}

Fe feSq(const Fe& a) { return feMul(a, a); }

Fe feInvert(const Fe& z) {
    Fe c = z;
    for (int i = 253; i >= 0; --i) {
        c = feSq(c);
        if (i != 2 && i != 4) c = feMul(c, z);
    }
    return c;
}

Fe fePow2523(const Fe& z) {
    Fe c = z;
    for (int i = 250; i >= 0; --i) {
        c = feSq(c);
        if (i != 1) c = feMul(c, z);
    }
    return c;
}

std::array<uint8_t, 32> feToBytes(const Fe& n) {
    Fe t = n;
    feCarry(t);
    feCarry(t);
    feCarry(t);
    for (int j = 0; j < 2; ++j) {
        Fe m{};
        m[0] = t[0] - 0xffed;
        for (std::size_t i = 1; i < 15; ++i) {
            m[i] = t[i] - 0xffff - ((m[i - 1] >> 16) & 1);
            m[i - 1] &= 0xffff;
        }
        m[15] = t[15] - 0x7fff - ((m[14] >> 16) & 1);
        const int64_t b = (m[15] >> 16) & 1;
        m[14] &= 0xffff;
        feSwap(t, m, 1 - b);
    }
    std::array<uint8_t, 32> out{};
    for (std::size_t i = 0; i < 16; ++i) {
        out[2 * i] = static_cast<uint8_t>(t[i] & 0xff);
        out[2 * i + 1] = static_cast<uint8_t>((t[i] >> 8) & 0xff);
    }
    return out;
}

Fe feFromBytesUnchecked(const uint8_t* bytes) {
    Fe o{};
    for (std::size_t i = 0; i < 16; ++i) {
        o[i] = static_cast<int64_t>(bytes[2 * i]) |
               (static_cast<int64_t>(bytes[2 * i + 1]) << 8);
    }
    o[15] &= 0x7fff;
    return o;
}

bool bytesLessThan(const uint8_t* a, const std::array<uint8_t, 32>& limit) {
    for (int i = 31; i >= 0; --i) {
        const auto idx = static_cast<std::size_t>(i);
        if (a[idx] != limit[idx]) return a[idx] < limit[idx];
    }
    return false;
}

bool feEqual(const Fe& a, const Fe& b) {
    return feToBytes(a) == feToBytes(b);
}

struct Point {
    Fe x = kFeZero;
    Fe y = kFeOne;
    Fe z = kFeOne;
    Fe t = kFeZero;
};

Point pointAdd(const Point& p, const Point& q) {
    const Fe a = feMul(feSub(p.y, p.x), feSub(q.y, q.x));
    const Fe b = feMul(feAdd(p.y, p.x), feAdd(q.y, q.x));
    const Fe c = feMul(feMul(p.t, q.t), kConstD2);
    const Fe d = feMul(feAdd(p.z, p.z), q.z);
    const Fe e = feSub(b, a);
    const Fe f = feSub(d, c);
    const Fe g = feAdd(d, c);
    const Fe h = feAdd(b, a);
    return Point{feMul(e, f), feMul(h, g), feMul(g, f), feMul(e, h)};
}

void pointConditionalSwap(Point& p, Point& q, int64_t bit) {
    feSwap(p.x, q.x, bit);
    feSwap(p.y, q.y, bit);
    feSwap(p.z, q.z, bit);
    feSwap(p.t, q.t, bit);
}

Point pointScalarMul(Point base, const std::array<uint8_t, 32>& scalar) {
    Point acc{};
    for (int i = 255; i >= 0; --i) {
        const int64_t bit =
            (scalar[static_cast<std::size_t>(i / 8)] >> (i & 7)) & 1;
        pointConditionalSwap(acc, base, bit);
        base = pointAdd(base, acc);
        acc = pointAdd(acc, acc);
        pointConditionalSwap(acc, base, bit);
    }
    return acc;
}

std::array<uint8_t, 32> pointEncode(const Point& p) {
    const Fe invZ = feInvert(p.z);
    const Fe x = feMul(p.x, invZ);
    const Fe y = feMul(p.y, invZ);
    std::array<uint8_t, 32> out = feToBytes(y);
    const auto xBytes = feToBytes(x);
    out[31] ^= static_cast<uint8_t>((xBytes[0] & 1U) << 7U);
    return out;
}

bool pointDecode(const uint8_t* bytes, Point& out) {
    std::array<uint8_t, 32> yCanonical{};
    for (std::size_t i = 0; i < 32; ++i) yCanonical[i] = bytes[i];
    const uint8_t signBit = static_cast<uint8_t>(yCanonical[31] >> 7U);
    yCanonical[31] &= 0x7f;
    // RFC 8032 Section 5.1.3: y must be strictly less than p.
    if (!bytesLessThan(yCanonical.data(), kPrimeP)) return false;

    const Fe y = feFromBytesUnchecked(yCanonical.data());
    const Fe y2 = feSq(y);
    const Fe u = feSub(y2, kFeOne);                 // y^2 - 1
    const Fe v = feAdd(feMul(kConstD, y2), kFeOne); // d*y^2 + 1
    const Fe v2 = feSq(v);
    const Fe v4 = feSq(v2);
    const Fe uv7 = feMul(feMul(u, v), feMul(v2, v4)); // u * v^7
    Fe x = feMul(feMul(u, feMul(v, v2)), fePow2523(uv7)); // u*v^3*(u*v^7)^((p-5)/8)

    const Fe vx2 = feMul(v, feSq(x));
    if (!feEqual(vx2, u)) {
        if (!feEqual(vx2, feSub(kFeZero, u))) return false;
        x = feMul(x, kSqrtM1);
    }

    const auto xBytes = feToBytes(x);
    bool xIsZero = true;
    for (uint8_t b : xBytes) {
        if (b != 0) {
            xIsZero = false;
            break;
        }
    }
    if (xIsZero && signBit != 0) return false;
    if ((xBytes[0] & 1U) != signBit) {
        x = feSub(kFeZero, x);
    }

    out.x = x;
    out.y = y;
    out.z = kFeOne;
    out.t = feMul(x, y);
    return true;
}

// Reduces a 64-byte little-endian integer modulo L (TweetNaCl modL).
std::array<uint8_t, 32> reduceScalarModL(const uint8_t* hash64) {
    std::array<int64_t, 64> x{};
    for (std::size_t i = 0; i < 64; ++i) x[i] = hash64[i];
    for (std::size_t i = 63; i >= 32; --i) {
        int64_t carry = 0;
        const std::size_t base = i - 32;
        for (std::size_t j = base; j < i - 12; ++j) {
            x[j] += carry - 16 * x[i] * static_cast<int64_t>(kOrderL[j - base]);
            carry = (x[j] + 128) >> 8;
            x[j] -= carry * 256;
        }
        x[i - 12] += carry;
        x[i] = 0;
    }
    int64_t carry = 0;
    for (std::size_t j = 0; j < 32; ++j) {
        x[j] += carry - (x[31] >> 4) * static_cast<int64_t>(kOrderL[j]);
        carry = x[j] >> 8;
        x[j] &= 255;
    }
    for (std::size_t j = 0; j < 32; ++j) {
        x[j] -= carry * static_cast<int64_t>(kOrderL[j]);
    }
    std::array<uint8_t, 32> out{};
    for (std::size_t i = 0; i < 32; ++i) {
        if (i < 31) x[i + 1] += x[i] >> 8;
        out[i] = static_cast<uint8_t>(x[i] & 0xff);
    }
    return out;
}

} // namespace

bool verifyEd25519Signature(QByteArrayView publicKey,
                            QByteArrayView message,
                            QByteArrayView signature) {
    if (publicKey.size() != 32 || signature.size() != 64) return false;
    const auto* pkBytes = reinterpret_cast<const uint8_t*>(publicKey.data());
    const auto* sigBytes = reinterpret_cast<const uint8_t*>(signature.data());
    const uint8_t* rBytes = sigBytes;
    const uint8_t* sBytes = sigBytes + 32;

    // RFC 8032 Section 5.1.7: strictly reject S >= L.
    if (!bytesLessThan(sBytes, kOrderL)) return false;

    Point aPoint;
    if (!pointDecode(pkBytes, aPoint)) return false;

    Point rPoint;
    if (!pointDecode(rBytes, rPoint)) return false;

    // h = SHA-512(R || A || M) mod L.
    QCryptographicHash hasher(QCryptographicHash::Sha512);
    hasher.addData(QByteArrayView(signature.data(), 32));
    hasher.addData(publicKey);
    hasher.addData(message);
    const QByteArray digest = hasher.result();
    if (digest.size() != 64) return false;
    const std::array<uint8_t, 32> k =
        reduceScalarModL(reinterpret_cast<const uint8_t*>(digest.constData()));

    std::array<uint8_t, 32> s{};
    for (std::size_t i = 0; i < 32; ++i) s[i] = sBytes[i];

    // Check [S]B == R + [k]A by encoding both sides canonically.
    const Point base{kBaseX, kBaseY, kFeOne, feMul(kBaseX, kBaseY)};
    const Point lhs = pointScalarMul(base, s);
    const Point rhs = pointAdd(rPoint, pointScalarMul(aPoint, k));
    return pointEncode(lhs) == pointEncode(rhs);
}

} // namespace mvpview
