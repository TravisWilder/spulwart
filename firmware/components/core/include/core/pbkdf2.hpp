// PBKDF2-HMAC-SHA256 with 32 bytes of output (one block) over a block function given by the caller:
// on the device the hash hardware, in the tests a small one in C++. Every round takes two blocks,
// because the state after the key (inner and outer) is computed only once.
//
// Sources: RFC 8018 (PBKDF2), RFC 2104 (HMAC), FIPS 180-4 (padding of SHA-256).
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace core::pbkdf2 {

struct alignas(4) State { uint8_t b[32]; };   // as in the finished hash value
struct alignas(4) Block { uint8_t b[64]; };

// Sha:  void block(const State *from, const Block &data, State &to);   from == nullptr: beginning
// Wait: void operator()(); called every round, for a break now and then
template <typename Sha>
void finish(Sha &sha, const State *from, size_t before, const uint8_t *data, size_t len, State &out)
{
    const uint64_t bits = (static_cast<uint64_t>(before) + len) * 8;
    State s;
    if (from != nullptr) s = *from;
    bool begun = from != nullptr, marked = false;
    for (;;) {
        Block b = {};
        const size_t n = len < sizeof(b.b) ? len : sizeof(b.b);
        if (n > 0) memcpy(b.b, data, n);
        data += n;
        len -= n;
        if (n < sizeof(b.b) && !marked) {
            b.b[n] = 0x80;
            marked = true;
        }
        const bool last = marked && n < 56;   // room for the length
        if (last) for (int i = 0; i < 8; i++) b.b[63 - i] = static_cast<uint8_t>(bits >> (8 * i));
        State next;
        sha.block(begun ? &s : nullptr, b, next);
        s = next;
        begun = true;
        if (last) break;
    }
    out = s;
}

template <typename Sha, typename Wait>
void derive(Sha &sha, const uint8_t *password, size_t password_len, const uint8_t *salt, size_t salt_len,
            uint32_t rounds, uint8_t out[32], Wait wait)
{
    Block key = {};
    if (password_len <= sizeof(key.b)) {
        memcpy(key.b, password, password_len);
    } else {
        State h;
        finish(sha, nullptr, 0, password, password_len, h);
        memcpy(key.b, h.b, sizeof(h.b));
    }
    Block pad;
    State inner, outer;
    for (size_t i = 0; i < sizeof(pad.b); i++) pad.b[i] = key.b[i] ^ 0x36;
    sha.block(nullptr, pad, inner);
    for (size_t i = 0; i < sizeof(pad.b); i++) pad.b[i] = key.b[i] ^ 0x5c;
    sha.block(nullptr, pad, outer);

    // First round: salt and block number 1; the salt may be longer than a block.
    State u;
    {
        Block head = {};
        size_t fill = 0, total = 0;
        State s = inner;
        const auto add = [&](uint8_t c) {
            head.b[fill++] = c;
            total++;
            if (fill == sizeof(head.b)) {
                State next;
                sha.block(&s, head, next);
                s = next;
                fill = 0;
            }
        };
        for (size_t i = 0; i < salt_len; i++) add(salt[i]);
        for (const uint8_t c : {0, 0, 0, 1}) add(c);
        finish(sha, &s, sizeof(pad.b) + total - fill, head.b, fill, u);
        finish(sha, &outer, sizeof(pad.b), u.b, sizeof(u.b), u);
    }
    memcpy(out, u.b, sizeof(u.b));

    // All further rounds: 32 bytes of data after the 64 of the key, always the same padding.
    Block b = {};
    b.b[32] = 0x80;
    b.b[62] = 0x03;   // (64 + 32) * 8 bits
    for (uint32_t i = 1; i < rounds; i++) {
        State s;
        memcpy(b.b, u.b, sizeof(u.b));
        sha.block(&inner, b, s);
        memcpy(b.b, s.b, sizeof(s.b));
        sha.block(&outer, b, u);
        for (size_t k = 0; k < sizeof(u.b); k++) out[k] ^= u.b[k];
        wait();
    }
    // Nothing of the password stays on the stack.
    for (void *p : {static_cast<void *>(&key), static_cast<void *>(&pad), static_cast<void *>(&b)}) {
        volatile uint8_t *v = static_cast<volatile uint8_t *>(p);
        for (size_t i = 0; i < sizeof(Block); i++) v[i] = 0;
    }
}

}  // namespace core::pbkdf2
