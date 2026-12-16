// SPDX-License-Identifier: MIT
#include "owui/firmware_update.h"

#include <cstring>

#include "cJSON.h"
#include "monocypher-ed25519.h"

namespace owui {
namespace {

constexpr uint32_t kK[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

inline uint32_t Rotr(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

std::string Str(const cJSON* o, const char* k) {
    const cJSON* v = cJSON_GetObjectItemCaseSensitive(o, k);
    return cJSON_IsString(v) ? v->valuestring : "";
}

int HexVal(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

int B64Val(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+' || c == '-') return 62;
    if (c == '/' || c == '_') return 63;
    return -1;
}

}  // namespace

// ---------------------------------------------------------------- SHA-256 (FIPS 180-4)

Sha256::Sha256() {
    static constexpr uint32_t kInit[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                          0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    std::memcpy(h_, kInit, sizeof h_);
}

void Sha256::Block(const uint8_t* p) {
    uint32_t w[64];
    for (int i = 0; i < 16; ++i)
        w[i] = uint32_t(p[4 * i]) << 24 | uint32_t(p[4 * i + 1]) << 16 | uint32_t(p[4 * i + 2]) << 8 | p[4 * i + 3];
    for (int i = 16; i < 64; ++i) {
        uint32_t s0 = Rotr(w[i - 15], 7) ^ Rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = Rotr(w[i - 2], 17) ^ Rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = h_[0], b = h_[1], c = h_[2], d = h_[3], e = h_[4], f = h_[5], g = h_[6], h = h_[7];
    for (int i = 0; i < 64; ++i) {
        uint32_t t1 = h + (Rotr(e, 6) ^ Rotr(e, 11) ^ Rotr(e, 25)) + ((e & f) ^ (~e & g)) + kK[i] + w[i];
        uint32_t t2 = (Rotr(a, 2) ^ Rotr(a, 13) ^ Rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    h_[0] += a; h_[1] += b; h_[2] += c; h_[3] += d; h_[4] += e; h_[5] += f; h_[6] += g; h_[7] += h;
}

void Sha256::Update(const void* data, size_t len) {
    const uint8_t* p = static_cast<const uint8_t*>(data);
    total_ += len;
    while (len > 0) {
        size_t n = 64 - buf_len_ < len ? 64 - buf_len_ : len;
        std::memcpy(buf_ + buf_len_, p, n);
        buf_len_ += n;
        p += n;
        len -= n;
        if (buf_len_ == 64) {
            Block(buf_);
            buf_len_ = 0;
        }
    }
}

std::array<uint8_t, 32> Sha256::Final() {
    uint64_t bits = total_ * 8;
    uint8_t pad = 0x80;
    Update(&pad, 1);
    uint8_t zero = 0;
    while (buf_len_ != 56) Update(&zero, 1);
    uint8_t len[8];
    for (int i = 0; i < 8; ++i) len[i] = uint8_t(bits >> (56 - 8 * i));
    Update(len, 8);
    std::array<uint8_t, 32> out{};
    for (int i = 0; i < 8; ++i)
        for (int j = 0; j < 4; ++j) out[4 * i + j] = uint8_t(h_[i] >> (24 - 8 * j));
    return out;
}

std::string Sha256::Hex(std::string_view data) {
    Sha256 s;
    s.Update(data.data(), data.size());
    auto d = s.Final();
    return ToHex(d.data(), d.size());
}

std::string ToHex(const uint8_t* p, size_t n) {
    static const char* kHex = "0123456789abcdef";
    std::string out;
    out.reserve(2 * n);
    for (size_t i = 0; i < n; ++i) {
        out += kHex[p[i] >> 4];
        out += kHex[p[i] & 15];
    }
    return out;
}

bool FromHex(std::string_view hex, uint8_t* out, size_t n) {
    if (hex.size() != 2 * n) return false;
    for (size_t i = 0; i < n; ++i) {
        int hi = HexVal(hex[2 * i]), lo = HexVal(hex[2 * i + 1]);
        if (hi < 0 || lo < 0) return false;
        out[i] = uint8_t(hi << 4 | lo);
    }
    return true;
}

bool FromBase64(std::string_view b64, uint8_t* out, size_t n) {
    size_t got = 0;
    uint32_t acc = 0;
    int bits = 0;
    for (char c : b64) {
        if (c == '=' || c == '\n' || c == '\r' || c == ' ') continue;
        int v = B64Val(c);
        if (v < 0) return false;
        acc = acc << 6 | uint32_t(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (got >= n) return false;
            out[got++] = uint8_t(acc >> bits);
        }
    }
    return got == n;
}

// ---------------------------------------------------------------- Versionen, Manifest

int CompareVersions(std::string_view a, std::string_view b) {
    auto next = [](std::string_view& s) {
        long v = 0;
        size_t i = 0;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9') v = v * 10 + (s[i++] - '0');
        while (i < s.size() && s[i] != '.') ++i;  // Zusätze wie „-rc1“ zählen nicht
        s.remove_prefix(i < s.size() ? i + 1 : i);
        return v;
    };
    if (!a.empty() && (a[0] == 'v' || a[0] == 'V')) a.remove_prefix(1);
    if (!b.empty() && (b[0] == 'v' || b[0] == 'V')) b.remove_prefix(1);
    while (!a.empty() || !b.empty()) {
        long x = next(a), y = next(b);
        if (x != y) return x < y ? -1 : 1;
    }
    return 0;
}

std::optional<OtaManifest> ParseOtaManifest(std::string_view json) {
    cJSON* j = cJSON_ParseWithLength(json.data(), json.size());
    if (!j) return std::nullopt;
    OtaManifest m;
    m.version = Str(j, "version");
    m.url = Str(j, "url");
    m.sha256 = Str(j, "sha256");
    m.signature = Str(j, "signature");
    m.notes = Str(j, "notes");
    const cJSON* sz = cJSON_GetObjectItemCaseSensitive(j, "size");
    if (cJSON_IsNumber(sz) && sz->valuedouble > 0) m.size = size_t(sz->valuedouble);
    cJSON_Delete(j);
    if (m.version.empty() || m.url.empty()) return std::nullopt;
    return m;
}

std::string OtaSignedMessage(std::string_view version, size_t size, std::string_view sha256_hex) {
    std::string s = "owui-ink-firmware\nversion=";
    s += version;
    s += "\nsize=" + std::to_string(size) + "\nsha256=";
    s += sha256_hex;
    s += "\n";
    return s;
}

const char* ToString(OtaCheck c) {
    switch (c) {
        case OtaCheck::Ok: return "ok";
        case OtaCheck::NotNewer: return "not_newer";
        case OtaCheck::NoKey: return "no_key";
        case OtaCheck::Unsigned: return "unsigned";
        case OtaCheck::BadSignature: return "bad_signature";
        case OtaCheck::BadManifest: return "bad_manifest";
        case OtaCheck::TooLarge: return "too_large";
    }
    return "?";
}

OtaCheck CheckOtaManifest(const OtaManifest& m, std::string_view current_version, std::string_view public_key_hex,
                          size_t max_size) {
    uint8_t digest[32];
    if (m.version.empty() || m.size == 0 || !FromHex(m.sha256, digest, 32)) return OtaCheck::BadManifest;
    if (CompareVersions(m.version, current_version) <= 0) return OtaCheck::NotNewer;
    if (m.size > max_size) return OtaCheck::TooLarge;
    uint8_t key[32];
    if (public_key_hex.empty() || !FromHex(public_key_hex, key, 32)) return OtaCheck::NoKey;
    if (m.signature.empty()) return OtaCheck::Unsigned;
    uint8_t sig[64];
    if (!FromBase64(m.signature, sig, 64)) return OtaCheck::BadSignature;
    // Kleinbuchstaben wie beim Signieren
    std::string hex = ToHex(digest, 32);
    std::string msg = OtaSignedMessage(m.version, m.size, hex);
    if (crypto_ed25519_check(sig, key, reinterpret_cast<const uint8_t*>(msg.data()), msg.size()) != 0)
        return OtaCheck::BadSignature;
    return OtaCheck::Ok;
}

OtaCheck EvaluateOtaManifest(std::string_view json, std::string_view current_version, std::string_view public_key_hex,
                             size_t max_size, OtaManifest* out) {
    auto m = ParseOtaManifest(json);
    if (!m) return OtaCheck::BadManifest;
    OtaCheck c = CheckOtaManifest(*m, current_version, public_key_hex, max_size);
    if (c == OtaCheck::Ok && out) *out = std::move(*m);
    return c;
}

bool OtaImageVerifier::Feed(const void* data, size_t len) {
    if (got_ + len > size_) return false;
    got_ += len;
    hash_.Update(data, len);
    return true;
}

OtaImageVerifier::Result OtaImageVerifier::Finish() {
    if (got_ != size_) return Result::SizeMismatch;
    auto d = hash_.Final();
    uint8_t want[32];
    if (!FromHex(sha_, want, 32) || std::memcmp(want, d.data(), 32) != 0) return Result::HashMismatch;
    return Result::Ok;
}

// ---------------------------------------------------------------- Rückfall

BootHealth::Decision BootHealth::Tick(int64_t now) {
    if (!pending_) return Decision::Nothing;
    if (ui_ >= 0 && server_ >= 0 && now - (ui_ > server_ ? ui_ : server_) >= kStableMs) {
        pending_ = false;
        return Decision::MarkValid;
    }
    if (server_ < 0 && net_ >= 0 && now - net_ >= kGiveUpMs) {
        pending_ = false;
        return Decision::Rollback;
    }
    return Decision::Nothing;
}

}  // namespace owui
