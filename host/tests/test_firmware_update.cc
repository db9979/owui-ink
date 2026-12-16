// Sichere Updates: SHA-256, Ed25519-Signatur (gegen tools/ota/ota_sign.py), kein Downgrade, Rückfall.
#include "owui/firmware_update.h"

#include <string>

#include "check.h"

using namespace owui;

// Mit ota_sign.py und dem Testschlüssel bytes(0..31) erzeugt – NUR für Tests
static const char* kPub = "03a107bff3ce10be1d70dd18e74bc09967e4d6309ba50d5f1ddc8664125531b8";
static const char* kSig = "HxWRqKqWtMDDeGkVccjzI1Gz4jqJyXvzoClMpz9ZZYTGygiL6fgUWTjHqGGyarVMaA8JvGHsEpkM+b9x4TdgBQ==";
static const char* kSha = "20a2285d4ef4c171f6b285d82866b616b4d3a4c4e3f4372e96bc2d73d0fff7d3";

static std::string Image() {
    std::string s;
    for (int i = 0; i < 100; ++i) s += "OWUI-Ink Testimage ";
    return s;
}

static void TestSha256() {
    CHECK_EQ(Sha256::Hex(""), std::string("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));
    CHECK_EQ(Sha256::Hex("abc"), std::string("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
    CHECK_EQ(Sha256::Hex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"),
             std::string("248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"));
    std::string m(1000000, 'a');
    CHECK_EQ(Sha256::Hex(m), std::string("cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0"));
    CHECK_EQ(Sha256::Hex(Image()), std::string(kSha));
    // in Stücken
    Sha256 s;
    std::string img = Image();
    for (size_t i = 0; i < img.size(); i += 7) s.Update(img.data() + i, std::min<size_t>(7, img.size() - i));
    auto d = s.Final();
    CHECK_EQ(ToHex(d.data(), 32), std::string(kSha));
}

static void TestVersions() {
    CHECK(CompareVersions("0.10.0", "0.9.0") > 0);
    CHECK(CompareVersions("0.9.0", "0.10.0") < 0);
    CHECK(CompareVersions("1.0", "1.0.0") == 0);
    CHECK(CompareVersions("v1.2.3", "1.2.3") == 0);
    CHECK(CompareVersions("1.2.3-rc1", "1.2.3") == 0);
    CHECK(CompareVersions("2.0.0", "1.99.99") > 0);
}

static OtaManifest Manifest() {
    auto m = ParseOtaManifest(std::string(R"({"version":"0.12.0","url":"/api/ota/firmware/0.12.0/owui-ink.bin","size":1900,"sha256":")") +
                              kSha + R"(","signature":")" + kSig + R"(","notes":"Test"})");
    CHECK(m.has_value());
    return m ? *m : OtaManifest{};
}

static void TestManifestCheck() {
    OtaManifest m = Manifest();
    CHECK_EQ(m.size, size_t(1900));
    CHECK_EQ(OtaSignedMessage("0.12.0", 1900, kSha),
             std::string("owui-ink-firmware\nversion=0.12.0\nsize=1900\nsha256=") + kSha + "\n");
    const size_t kMax = 0x500000;
    CHECK(CheckOtaManifest(m, "0.11.0", kPub, kMax) == OtaCheck::Ok);
    CHECK(CheckOtaManifest(m, "0.12.0", kPub, kMax) == OtaCheck::NotNewer);   // gleiche Version
    CHECK(CheckOtaManifest(m, "0.13.0", kPub, kMax) == OtaCheck::NotNewer);   // kein Downgrade
    CHECK(CheckOtaManifest(m, "0.11.0", "", kMax) == OtaCheck::NoKey);        // ohne Schlüssel keine Updates
    CHECK(CheckOtaManifest(m, "0.11.0", kPub, 1000) == OtaCheck::TooLarge);
    OtaManifest u = m;
    u.signature.clear();
    CHECK(CheckOtaManifest(u, "0.11.0", kPub, kMax) == OtaCheck::Unsigned);
    // Manipulationen: Version, Größe, Prüfsumme, Signatur, fremder Schlüssel
    OtaManifest t = m;
    t.version = "0.12.1";
    CHECK(CheckOtaManifest(t, "0.11.0", kPub, kMax) == OtaCheck::BadSignature);
    t = m;
    t.size = 1901;
    CHECK(CheckOtaManifest(t, "0.11.0", kPub, kMax) == OtaCheck::BadSignature);
    t = m;
    t.sha256[0] = t.sha256[0] == '0' ? '1' : '0';
    CHECK(CheckOtaManifest(t, "0.11.0", kPub, kMax) == OtaCheck::BadSignature);
    t = m;
    t.signature[5] = t.signature[5] == 'A' ? 'B' : 'A';
    CHECK(CheckOtaManifest(t, "0.11.0", kPub, kMax) == OtaCheck::BadSignature);
    std::string other = kPub;
    other[0] = other[0] == '0' ? '1' : '0';
    CHECK(CheckOtaManifest(m, "0.11.0", other, kMax) == OtaCheck::BadSignature);
    t = m;
    t.sha256 = "zz";
    CHECK(CheckOtaManifest(t, "0.11.0", kPub, kMax) == OtaCheck::BadManifest);
    CHECK(!ParseOtaManifest("kein json").has_value());
    CHECK(!ParseOtaManifest(R"({"version":"1"})").has_value());
}

static void TestEvaluateAndPolicy() {
    const size_t kMax = 0x500000;
    std::string json = std::string(R"({"version":"0.12.0","url":"/api/ota/firmware/0.12.0/owui-ink.bin","size":1900,"sha256":")") +
                       kSha + R"(","signature":")" + kSig + R"(","signed":true,"notes":"Neu"})";
    OtaManifest m;
    CHECK(EvaluateOtaManifest(json, "0.11.0", kPub, kMax, &m) == OtaCheck::Ok);
    CHECK_EQ(m.version, std::string("0.12.0"));
    CHECK_EQ(m.notes, std::string("Neu"));
    OtaManifest none;
    CHECK(EvaluateOtaManifest(json, "0.12.0", kPub, kMax, &none) == OtaCheck::NotNewer);
    CHECK(none.version.empty());                                                     // nur bei Ok gefüllt
    CHECK(EvaluateOtaManifest(json, "0.11.0", "", kMax, &none) == OtaCheck::NoKey);
    CHECK(EvaluateOtaManifest("", "0.11.0", kPub, kMax, &none) == OtaCheck::BadManifest);
    CHECK(EvaluateOtaManifest(R"({"detail":"Keine Firmware gefunden"})", "0.11.0", kPub, kMax, &none) == OtaCheck::BadManifest);
    CHECK(EvaluateOtaManifest(json, "0.11.0", kPub, kMax, nullptr) == OtaCheck::Ok);
    // von selbst nur am Strom, in Ruhe und nicht nach einem Fehlschlag
    CHECK(OtaPolicy::AutoInstall(true, true, false));
    CHECK(!OtaPolicy::AutoInstall(false, true, false));
    CHECK(!OtaPolicy::AutoInstall(true, false, false));
    CHECK(!OtaPolicy::AutoInstall(true, true, true));
    CHECK(OtaPolicy::ManualAllowed(false, 50));
    CHECK(!OtaPolicy::ManualAllowed(false, 10));
    CHECK(OtaPolicy::ManualAllowed(true, 5));
    CHECK(OtaPolicy::ManualAllowed(false, -1));
}

static void TestImageVerifier() {
    OtaManifest m = Manifest();
    std::string img = Image();
    OtaImageVerifier v(m);
    CHECK(v.Feed(img.data(), 1000));
    CHECK(v.Feed(img.data() + 1000, 900));
    CHECK(v.Finish() == OtaImageVerifier::Result::Ok);
    OtaImageVerifier w(m);
    CHECK(w.Feed(img.data(), 1900));
    CHECK(!w.Feed("x", 1));  // mehr als angekündigt
    OtaImageVerifier x(m);
    x.Feed(img.data(), 1899);
    CHECK(x.Finish() == OtaImageVerifier::Result::SizeMismatch);
    std::string bad = img;
    bad[100] ^= 1;
    OtaImageVerifier y(m);
    y.Feed(bad.data(), bad.size());
    CHECK(y.Finish() == OtaImageVerifier::Result::HashMismatch);
}

static void TestBootHealth() {
    using D = BootHealth::Decision;
    BootHealth h;
    h.Start(false, 0);
    CHECK(h.Tick(999999) == D::Nothing);  // normaler Start
    // neues Image: gesund erst nach UI + Server + stabil
    h.Start(true, 0);
    h.UiReady(2000);
    h.NetworkUp(3000);
    CHECK(h.Tick(10000) == D::Nothing);
    h.ServerReached(5000);
    CHECK(h.Tick(19999) == D::Nothing);
    CHECK(h.Tick(20000) == D::MarkValid);
    CHECK(!h.pending());
    CHECK(h.Tick(30000) == D::Nothing);
    // Netz da, Server nie erreicht → zurück zur alten Version
    BootHealth g;
    g.Start(true, 0);
    g.UiReady(1000);
    g.NetworkUp(2000);
    CHECK(g.Tick(2000 + BootHealth::kGiveUpMs - 1) == D::Nothing);
    CHECK(g.Tick(2000 + BootHealth::kGiveUpMs) == D::Rollback);
    // ohne Netz: abwarten (Netzproblem ist kein Firmwarefehler)
    BootHealth n;
    n.Start(true, 0);
    n.UiReady(1000);
    CHECK(n.Tick(3600000) == D::Nothing);
}

int main() {
    TestEvaluateAndPolicy();
    TestSha256();
    TestVersions();
    TestManifestCheck();
    TestImageVerifier();
    TestBootHealth();
    TEST_MAIN_END();
}
