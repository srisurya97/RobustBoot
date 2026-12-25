// rb-km.cpp: unwrap a vold key blob through the installed Android's own stock
// keymaster@3.0 HIDL service (see docs/design/UNLOCK.md). This is exactly the path TWRP's
// crypto/fscrypt/KeyStorage.cpp takes: getService -> begin(DECRYPT) -> update -> finish.
// No proprietary code is shipped and no key is ever printed: the plaintext key is
// written only to the output file, with umask 077.
//
//   rb-km probe                     call getHardwareFeatures, print the HAL name (no key material)
//   rb-km unwrap <keydir> <outfile> read version/secdiscardable/stretching/encrypted_key/
//                                   keymaster_key_blob from keydir, decrypt, write the raw key
//
// Built with the NDK against the device's own HIDL libraries; run inside the read-only
// chroot that rb-unlock-env.sh sets up, after servicemanager and the keymaster service.

#include <android/hardware/keymaster/3.0/IKeymasterDevice.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

using ::android::sp;
using ::android::hardware::hidl_string;
using ::android::hardware::hidl_vec;
using ::android::hardware::keymaster::V3_0::Algorithm;
using ::android::hardware::keymaster::V3_0::BlockMode;
using ::android::hardware::keymaster::V3_0::ErrorCode;
using ::android::hardware::keymaster::V3_0::IKeymasterDevice;
using ::android::hardware::keymaster::V3_0::KeyCharacteristics;
using ::android::hardware::keymaster::V3_0::KeyParameter;
using ::android::hardware::keymaster::V3_0::KeyPurpose;
using ::android::hardware::keymaster::V3_0::PaddingMode;
using ::android::hardware::keymaster::V3_0::Tag;

// ---- constants from KeyStorage.cpp ----
static const size_t GCM_NONCE_BYTES = 12;
static const size_t GCM_MAC_BYTES = 16;
static const char kPkmBlob[8] = {'p', 'K', 'M', 'b', 'l', 'o', 'b', '\0'};
static const char* kHashPrefix_secdiscardable = "Android secdiscardable SHA512";
static const size_t SHA512_CBLOCK = 128;
static const size_t SHA512_DIGEST_LENGTH = 64;

// ---- self-contained SHA-512 (no OpenSSL dependency) ----
namespace {
typedef struct {
    uint64_t h[8];
    uint64_t len;
    uint8_t buf[128];
    size_t n;
} sha512_ctx;
static const uint64_t K512[80] = {
    0x428a2f98d728ae22ULL, 0x7137449123ef65cdULL, 0xb5c0fbcfec4d3b2fULL, 0xe9b5dba58189dbbcULL,
    0x3956c25bf348b538ULL, 0x59f111f1b605d019ULL, 0x923f82a4af194f9bULL, 0xab1c5ed5da6d8118ULL,
    0xd807aa98a3030242ULL, 0x12835b0145706fbeULL, 0x243185be4ee4b28cULL, 0x550c7dc3d5ffb4e2ULL,
    0x72be5d74f27b896fULL, 0x80deb1fe3b1696b1ULL, 0x9bdc06a725c71235ULL, 0xc19bf174cf692694ULL,
    0xe49b69c19ef14ad2ULL, 0xefbe4786384f25e3ULL, 0x0fc19dc68b8cd5b5ULL, 0x240ca1cc77ac9c65ULL,
    0x2de92c6f592b0275ULL, 0x4a7484aa6ea6e483ULL, 0x5cb0a9dcbd41fbd4ULL, 0x76f988da831153b5ULL,
    0x983e5152ee66dfabULL, 0xa831c66d2db43210ULL, 0xb00327c898fb213fULL, 0xbf597fc7beef0ee4ULL,
    0xc6e00bf33da88fc2ULL, 0xd5a79147930aa725ULL, 0x06ca6351e003826fULL, 0x142929670a0e6e70ULL,
    0x27b70a8546d22ffcULL, 0x2e1b21385c26c926ULL, 0x4d2c6dfc5ac42aedULL, 0x53380d139d95b3dfULL,
    0x650a73548baf63deULL, 0x766a0abb3c77b2a8ULL, 0x81c2c92e47edaee6ULL, 0x92722c851482353bULL,
    0xa2bfe8a14cf10364ULL, 0xa81a664bbc423001ULL, 0xc24b8b70d0f89791ULL, 0xc76c51a30654be30ULL,
    0xd192e819d6ef5218ULL, 0xd69906245565a910ULL, 0xf40e35855771202aULL, 0x106aa07032bbd1b8ULL,
    0x19a4c116b8d2d0c8ULL, 0x1e376c085141ab53ULL, 0x2748774cdf8eeb99ULL, 0x34b0bcb5e19b48a8ULL,
    0x391c0cb3c5c95a63ULL, 0x4ed8aa4ae3418acbULL, 0x5b9cca4f7763e373ULL, 0x682e6ff3d6b2b8a3ULL,
    0x748f82ee5defb2fcULL, 0x78a5636f43172f60ULL, 0x84c87814a1f0ab72ULL, 0x8cc702081a6439ecULL,
    0x90befffa23631e28ULL, 0xa4506cebde82bde9ULL, 0xbef9a3f7b2c67915ULL, 0xc67178f2e372532bULL,
    0xca273eceea26619cULL, 0xd186b8c721c0c207ULL, 0xeada7dd6cde0eb1eULL, 0xf57d4f7fee6ed178ULL,
    0x06f067aa72176fbaULL, 0x0a637dc5a2c898a6ULL, 0x113f9804bef90daeULL, 0x1b710b35131c471bULL,
    0x28db77f523047d84ULL, 0x32caab7b40c72493ULL, 0x3c9ebe0a15c9bebcULL, 0x431d67c49c100d4cULL,
    0x4cc5d4becb3e42b6ULL, 0x597f299cfc657e2aULL, 0x5fcb6fab3ad6faecULL, 0x6c44198c4a475817ULL};
static inline uint64_t ror(uint64_t x, int n) { return (x >> n) | (x << (64 - n)); }
static void sha512_init(sha512_ctx* c) {
    c->h[0] = 0x6a09e667f3bcc908ULL; c->h[1] = 0xbb67ae8584caa73bULL;
    c->h[2] = 0x3c6ef372fe94f82bULL; c->h[3] = 0xa54ff53a5f1d36f1ULL;
    c->h[4] = 0x510e527fade682d1ULL; c->h[5] = 0x9b05688c2b3e6c1fULL;
    c->h[6] = 0x1f83d9abfb41bd6bULL; c->h[7] = 0x5be0cd19137e2179ULL;
    c->len = 0; c->n = 0;
}
static void sha512_block(sha512_ctx* c, const uint8_t* p) {
    uint64_t w[80], a, b, d, e, f, g, h, t1, t2, cc;
    for (int i = 0; i < 16; i++)
        w[i] = ((uint64_t)p[i*8]<<56)|((uint64_t)p[i*8+1]<<48)|((uint64_t)p[i*8+2]<<40)|
               ((uint64_t)p[i*8+3]<<32)|((uint64_t)p[i*8+4]<<24)|((uint64_t)p[i*8+5]<<16)|
               ((uint64_t)p[i*8+6]<<8)|((uint64_t)p[i*8+7]);
    for (int i = 16; i < 80; i++) {
        uint64_t s0 = ror(w[i-15],1)^ror(w[i-15],8)^(w[i-15]>>7);
        uint64_t s1 = ror(w[i-2],19)^ror(w[i-2],61)^(w[i-2]>>6);
        w[i] = w[i-16]+s0+w[i-7]+s1;
    }
    a=c->h[0]; b=c->h[1]; cc=c->h[2]; d=c->h[3]; e=c->h[4]; f=c->h[5]; g=c->h[6]; h=c->h[7];
    for (int i = 0; i < 80; i++) {
        uint64_t S1 = ror(e,14)^ror(e,18)^ror(e,41);
        uint64_t ch = (e&f)^((~e)&g);
        t1 = h+S1+ch+K512[i]+w[i];
        uint64_t S0 = ror(a,28)^ror(a,34)^ror(a,39);
        uint64_t maj = (a&b)^(a&cc)^(b&cc);
        t2 = S0+maj;
        h=g; g=f; f=e; e=d+t1; d=cc; cc=b; b=a; a=t1+t2;
    }
    c->h[0]+=a; c->h[1]+=b; c->h[2]+=cc; c->h[3]+=d; c->h[4]+=e; c->h[5]+=f; c->h[6]+=g; c->h[7]+=h;
}
static void sha512_update(sha512_ctx* c, const uint8_t* p, size_t n) {
    c->len += n;
    while (n) {
        size_t k = 128 - c->n; if (k > n) k = n;
        memcpy(c->buf + c->n, p, k); c->n += k; p += k; n -= k;
        if (c->n == 128) { sha512_block(c, c->buf); c->n = 0; }
    }
}
static void sha512_final(sha512_ctx* c, uint8_t out[64]) {
    uint64_t bits = c->len * 8; uint8_t pad = 0x80;
    sha512_update(c, &pad, 1); pad = 0;
    while (c->n != 112) sha512_update(c, &pad, 1);
    uint8_t lb[16]; memset(lb, 0, 8);
    for (int i = 0; i < 8; i++) lb[8+i] = (uint8_t)(bits >> (56 - 8*i));
    sha512_update(c, lb, 16);
    for (int i = 0; i < 8; i++)
        for (int j = 0; j < 8; j++) out[i*8+j] = (uint8_t)(c->h[i] >> (56 - 8*j));
}
}  // namespace

// hashWithPrefix: SHA512( prefix resized to 128 (zero-padded) || data )
static std::string hashWithPrefix(const char* prefix, const std::string& data) {
    std::string hp = prefix;
    hp.resize(SHA512_CBLOCK, '\0');
    sha512_ctx c; sha512_init(&c);
    sha512_update(&c, (const uint8_t*)hp.data(), hp.size());
    sha512_update(&c, (const uint8_t*)data.data(), data.size());
    uint8_t res[SHA512_DIGEST_LENGTH];
    sha512_final(&c, res);
    return std::string((const char*)res, SHA512_DIGEST_LENGTH);
}

static bool slurp(const std::string& path, std::string* out) {
    int fd = open(path.c_str(), O_RDONLY);
    if (fd < 0) { fprintf(stderr, "rb-km: cannot open %s\n", path.c_str()); return false; }
    out->clear(); char b[65536]; ssize_t r;
    while ((r = read(fd, b, sizeof b)) > 0) out->append(b, r);
    close(fd);
    return r >= 0;
}

static KeyParameter enumParam(Tag t, uint32_t v) {
    KeyParameter p; p.tag = t; p.f.integer = v; return p;
}
static KeyParameter blobParam(Tag t, const std::string& v) {
    KeyParameter p; p.tag = t;
    p.blob = hidl_vec<uint8_t>((const uint8_t*)v.data(), (const uint8_t*)v.data() + v.size());
    return p;
}

static int cmd_probe() {
    sp<IKeymasterDevice> km = IKeymasterDevice::getService();
    if (km == nullptr) { fprintf(stderr, "rb-km: getService returned null\n"); return 2; }
    int rc = 1;
    auto ret = km->getHardwareFeatures(
        [&](bool secure, bool, bool, bool, bool, const hidl_string& name,
            const hidl_string& author) {
            printf("rb-km: HAL ok: name='%s' author='%s' secure=%d\n",
                   name.c_str(), author.c_str(), secure);
            rc = 0;
        });
    if (!ret.isOk()) { fprintf(stderr, "rb-km: transport error: %s\n", ret.description().c_str()); return 2; }
    return rc;
}

// GCM round so update() consumes everything, as TWRP's updateCompletely does.
static bool updateAll(sp<IKeymasterDevice>& km, uint64_t handle, const std::string& in,
                      std::string* out) {
    size_t off = 0;
    while (off < in.size()) {
        ErrorCode err = ErrorCode::UNKNOWN_ERROR; uint32_t consumed = 0; bool got = false;
        std::string chunk = in.substr(off);
        hidl_vec<uint8_t> v((const uint8_t*)chunk.data(), (const uint8_t*)chunk.data()+chunk.size());
        auto ret = km->update(handle, hidl_vec<KeyParameter>(), v,
            [&](ErrorCode e, uint32_t c, const hidl_vec<KeyParameter>&, const hidl_vec<uint8_t>& o) {
                err = e; consumed = c; out->append((const char*)o.data(), o.size()); got = true;
            });
        if (!ret.isOk()) { fprintf(stderr, "rb-km: update transport error\n"); return false; }
        if (!got || err != ErrorCode::OK) {
            fprintf(stderr, "rb-km: update error %d\n", (int32_t)err); return false;
        }
        if (consumed == 0) { fprintf(stderr, "rb-km: update consumed 0 bytes\n"); return false; }
        off += consumed;
    }
    return true;
}

// Print a KeyParameter's tag and value. BYTES values print length only (no key material).
static void printParam(const KeyParameter& p) {
    uint32_t t = (uint32_t)p.tag, ty = t & 0xF0000000u;
    printf("    tag=0x%08x", t);
    if (ty == 0x10000000u || ty == 0x20000000u) printf(" enum=%u", p.f.integer);
    else if (ty == 0x30000000u || ty == 0x40000000u) printf(" uint=%u", p.f.integer);
    else if (ty == 0x50000000u || ty == 0xA0000000u) printf(" ulong=%llu", (unsigned long long)p.f.longInteger);
    else if (ty == 0x60000000u) printf(" date=%llu", (unsigned long long)p.f.dateTime);
    else if (ty == 0x70000000u) printf(" bool=%d", (int)p.f.boolValue);
    else if (ty == 0x90000000u) printf(" bytes[%zu]", (size_t)p.blob.size());
    printf("\n");
}

// chars: dump the stored key's authorization lists (policy only: algorithm, purposes,
// datetimes, origin, OS binding). No key material is read or printed.
static int cmd_chars(const char* keydir) {
    std::string dir = keydir, secdiscardable, kmblob;
    if (!slurp(dir + "/secdiscardable", &secdiscardable)) return 2;
    if (!slurp(dir + "/keymaster_key_blob", &kmblob)) return 2;
    std::string appId = hashWithPrefix(kHashPrefix_secdiscardable, secdiscardable);
    if (kmblob.size() >= sizeof(kPkmBlob) && memcmp(kmblob.data(), kPkmBlob, sizeof(kPkmBlob)) == 0)
        kmblob.erase(0, sizeof(kPkmBlob));
    sp<IKeymasterDevice> km = IKeymasterDevice::getService();
    if (km == nullptr) { fprintf(stderr, "rb-km: getService null\n"); return 2; }
    hidl_vec<uint8_t> keyv((const uint8_t*)kmblob.data(), (const uint8_t*)kmblob.data()+kmblob.size());
    // Try several client-id variants to isolate whether -24 depends on APPLICATION_ID.
    struct { const char* label; std::string id; } tries[] = {
        {"computed-appId", appId}, {"empty-appId", std::string()},
    };
    for (auto& t : tries) {
        hidl_vec<uint8_t> cid((const uint8_t*)t.id.data(), (const uint8_t*)t.id.data()+t.id.size());
        ErrorCode err = ErrorCode::UNKNOWN_ERROR; bool got = false;
        auto ret = km->getKeyCharacteristics(keyv, cid, hidl_vec<uint8_t>(),
            [&](ErrorCode e, const KeyCharacteristics& kc) {
                err = e; got = true;
                printf("  [%s] softwareEnforced:\n", t.label); for (size_t i=0;i<kc.softwareEnforced.size();i++) printParam(kc.softwareEnforced[i]);
                printf("  [%s] teeEnforced:\n", t.label);      for (size_t i=0;i<kc.teeEnforced.size();i++)      printParam(kc.teeEnforced[i]);
            });
        if (!ret.isOk()) { fprintf(stderr, "rb-km: [%s] transport error\n", t.label); continue; }
        if (!got || err != ErrorCode::OK) { fprintf(stderr, "rb-km: [%s] getKeyCharacteristics error %d\n", t.label, (int32_t)err); continue; }
        printf("rb-km: [%s] OK\n", t.label); return 0;
    }
    return 1;
}

// selftest: generate a throwaway AES-256-GCM key and round-trip encrypt/decrypt through
// this service, to prove the keymaster path itself works independent of the stored key.
static int cmd_selftest() {
    sp<IKeymasterDevice> km = IKeymasterDevice::getService();
    if (km == nullptr) { fprintf(stderr, "rb-km: getService null\n"); return 2; }
    std::string appId = "rb-km-selftest";
    std::vector<KeyParameter> gp;
    gp.push_back(enumParam(Tag::ALGORITHM, (uint32_t)Algorithm::AES));
    gp.push_back(enumParam(Tag::KEY_SIZE, 256));
    gp.push_back(enumParam(Tag::PURPOSE, (uint32_t)KeyPurpose::ENCRYPT));
    gp.push_back(enumParam(Tag::PURPOSE, (uint32_t)KeyPurpose::DECRYPT));
    gp.push_back(enumParam(Tag::BLOCK_MODE, (uint32_t)BlockMode::GCM));
    gp.push_back(enumParam(Tag::PADDING, (uint32_t)PaddingMode::NONE));
    gp.push_back(enumParam(Tag::MIN_MAC_LENGTH, 128));
    { KeyParameter p; p.tag = Tag::NO_AUTH_REQUIRED; p.f.boolValue = true; gp.push_back(p); }
    gp.push_back(blobParam(Tag::APPLICATION_ID, appId));

    std::string blob;
    { ErrorCode e = ErrorCode::UNKNOWN_ERROR; bool got=false;
      auto r = km->generateKey(hidl_vec<KeyParameter>(gp),
        [&](ErrorCode er, const hidl_vec<uint8_t>& kb, const KeyCharacteristics&){ e=er; blob.assign((const char*)kb.data(), kb.size()); got=true; });
      if (!r.isOk()) { fprintf(stderr, "rb-km: generate transport error\n"); return 2; }
      if (!got || e != ErrorCode::OK) {
          fprintf(stderr, "rb-km: generateKey(AES-GCM) error %d; trying AES-CBC...\n", (int32_t)e);
          std::vector<KeyParameter> cp;
          cp.push_back(enumParam(Tag::ALGORITHM, (uint32_t)Algorithm::AES));
          cp.push_back(enumParam(Tag::KEY_SIZE, 256));
          cp.push_back(enumParam(Tag::PURPOSE, (uint32_t)KeyPurpose::ENCRYPT));
          cp.push_back(enumParam(Tag::PURPOSE, (uint32_t)KeyPurpose::DECRYPT));
          cp.push_back(enumParam(Tag::BLOCK_MODE, 2 /*CBC*/));
          cp.push_back(enumParam(Tag::PADDING, (uint32_t)PaddingMode::NONE));
          { KeyParameter p; p.tag = Tag::NO_AUTH_REQUIRED; p.f.boolValue = true; cp.push_back(p); }
          ErrorCode e2=ErrorCode::UNKNOWN_ERROR; bool g2=false;
          auto r2 = km->generateKey(hidl_vec<KeyParameter>(cp),
            [&](ErrorCode er, const hidl_vec<uint8_t>&, const KeyCharacteristics&){ e2=er; g2=true; });
          fprintf(stderr, "rb-km: generateKey(AES-CBC) %s error %d\n", r2.isOk()?"":"(transport)", (int32_t)e2);
          (void)g2; return 1;
      }
    }
    printf("rb-km: selftest generated %zu-byte key\n", blob.size());
    hidl_vec<uint8_t> keyv((const uint8_t*)blob.data(), (const uint8_t*)blob.data()+blob.size());

    // encrypt
    std::vector<KeyParameter> ep;
    ep.push_back(enumParam(Tag::BLOCK_MODE, (uint32_t)BlockMode::GCM));
    ep.push_back(enumParam(Tag::PADDING, (uint32_t)PaddingMode::NONE));
    ep.push_back(enumParam(Tag::MAC_LENGTH, 128));
    ep.push_back(blobParam(Tag::APPLICATION_ID, appId));
    std::string nonce, ct;
    { ErrorCode e=ErrorCode::UNKNOWN_ERROR; uint64_t h=0; bool got=false;
      auto r = km->begin(KeyPurpose::ENCRYPT, keyv, hidl_vec<KeyParameter>(ep),
        [&](ErrorCode er, const hidl_vec<KeyParameter>& op, uint64_t oh){ e=er; h=oh; got=true;
            for (size_t i=0;i<op.size();i++) if (op[i].tag==Tag::NONCE) nonce.assign((const char*)op[i].blob.data(), op[i].blob.size()); });
      if (!r.isOk() || !got || e!=ErrorCode::OK) { fprintf(stderr, "rb-km: selftest encrypt begin error %d\n", (int32_t)e); return 1; }
      if (!updateAll(km, h, "hello keymaster", &ct)) return 1;
      ErrorCode fe=ErrorCode::UNKNOWN_ERROR; bool fg=false;
      km->finish(h, hidl_vec<KeyParameter>(), hidl_vec<uint8_t>(), hidl_vec<uint8_t>(),
        [&](ErrorCode er, const hidl_vec<KeyParameter>&, const hidl_vec<uint8_t>& o){ fe=er; ct.append((const char*)o.data(), o.size()); fg=true; });
      if (!fg || fe!=ErrorCode::OK) { fprintf(stderr, "rb-km: selftest encrypt finish error %d\n", (int32_t)fe); return 1; }
    }
    // decrypt
    std::vector<KeyParameter> dp = ep;
    dp.push_back(blobParam(Tag::NONCE, nonce));
    std::string pt;
    { ErrorCode e=ErrorCode::UNKNOWN_ERROR; uint64_t h=0; bool got=false;
      auto r = km->begin(KeyPurpose::DECRYPT, keyv, hidl_vec<KeyParameter>(dp),
        [&](ErrorCode er, const hidl_vec<KeyParameter>&, uint64_t oh){ e=er; h=oh; got=true; });
      if (!r.isOk() || !got || e!=ErrorCode::OK) { fprintf(stderr, "rb-km: selftest decrypt begin error %d\n", (int32_t)e); return 1; }
      if (!updateAll(km, h, ct, &pt)) return 1;
      ErrorCode fe=ErrorCode::UNKNOWN_ERROR; bool fg=false;
      km->finish(h, hidl_vec<KeyParameter>(), hidl_vec<uint8_t>(), hidl_vec<uint8_t>(),
        [&](ErrorCode er, const hidl_vec<KeyParameter>&, const hidl_vec<uint8_t>& o){ fe=er; pt.append((const char*)o.data(), o.size()); fg=true; });
      if (!fg || fe!=ErrorCode::OK) { fprintf(stderr, "rb-km: selftest decrypt finish error %d\n", (int32_t)fe); return 1; }
    }
    km->deleteKey(keyv);
    bool ok = (pt == "hello keymaster");
    printf("rb-km: selftest round-trip %s\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}

static int cmd_unwrap(const char* keydir, const char* outfile) {
    std::string dir = keydir;
    std::string version, secdiscardable, encrypted, kmblob;
    if (!slurp(dir + "/version", &version)) return 2;
    if (version != "1") { fprintf(stderr, "rb-km: unexpected version '%s'\n", version.c_str()); return 2; }
    if (!slurp(dir + "/secdiscardable", &secdiscardable)) return 2;
    if (!slurp(dir + "/encrypted_key", &encrypted)) return 2;
    if (!slurp(dir + "/keymaster_key_blob", &kmblob)) return 2;

    // appId = secdiscardable_hash + stretched; for the metadata key the secret is empty,
    // so stretched is empty and appId is just the 64-byte hash.
    std::string appId = hashWithPrefix(kHashPrefix_secdiscardable, secdiscardable);

    // A12+: strip the "pKMblob\0" prefix keystore2 adds.
    if (kmblob.size() >= sizeof(kPkmBlob) && memcmp(kmblob.data(), kPkmBlob, sizeof(kPkmBlob)) == 0)
        kmblob.erase(0, sizeof(kPkmBlob));

    if (encrypted.size() < GCM_NONCE_BYTES + GCM_MAC_BYTES) {
        fprintf(stderr, "rb-km: encrypted_key too short\n"); return 2;
    }
    std::string nonce = encrypted.substr(0, GCM_NONCE_BYTES);
    std::string bodyAndMac = encrypted.substr(GCM_NONCE_BYTES);

    sp<IKeymasterDevice> km = IKeymasterDevice::getService();
    if (km == nullptr) { fprintf(stderr, "rb-km: getService returned null\n"); return 2; }

    // begin(DECRYPT): GCM / NONE / MAC_LENGTH=128 / APPLICATION_ID / NONCE (TWRP's set).
    std::vector<KeyParameter> params;
    params.push_back(enumParam(Tag::BLOCK_MODE, (uint32_t)BlockMode::GCM));
    params.push_back(enumParam(Tag::PADDING, (uint32_t)PaddingMode::NONE));
    params.push_back(enumParam(Tag::MAC_LENGTH, GCM_MAC_BYTES * 8));
    params.push_back(blobParam(Tag::APPLICATION_ID, appId));
    params.push_back(blobParam(Tag::NONCE, nonce));

    ErrorCode beginErr = ErrorCode::UNKNOWN_ERROR; uint64_t handle = 0; bool got = false;
    hidl_vec<uint8_t> keyv((const uint8_t*)kmblob.data(), (const uint8_t*)kmblob.data()+kmblob.size());
    auto ret = km->begin(KeyPurpose::DECRYPT, keyv, hidl_vec<KeyParameter>(params),
        [&](ErrorCode e, const hidl_vec<KeyParameter>&, uint64_t h) { beginErr = e; handle = h; got = true; });
    if (!ret.isOk()) { fprintf(stderr, "rb-km: begin transport error: %s\n", ret.description().c_str()); return 2; }
    if (!got || beginErr != ErrorCode::OK) { fprintf(stderr, "rb-km: begin error %d\n", (int32_t)beginErr); return 1; }

    std::string plain;
    if (!updateAll(km, handle, bodyAndMac, &plain)) return 1;

    ErrorCode finErr = ErrorCode::UNKNOWN_ERROR; bool fgot = false;
    auto fret = km->finish(handle, hidl_vec<KeyParameter>(), hidl_vec<uint8_t>(), hidl_vec<uint8_t>(),
        [&](ErrorCode e, const hidl_vec<KeyParameter>&, const hidl_vec<uint8_t>& o) {
            finErr = e; plain.append((const char*)o.data(), o.size()); fgot = true;
        });
    if (!fret.isOk()) { fprintf(stderr, "rb-km: finish transport error\n"); return 2; }
    if (!fgot || finErr != ErrorCode::OK) { fprintf(stderr, "rb-km: finish error %d\n", (int32_t)finErr); return 1; }

    // Write the raw key only to the output file, never to stdout.
    umask(077);
    int fd = open(outfile, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) { fprintf(stderr, "rb-km: cannot write %s\n", outfile); return 2; }
    const char* p = plain.data(); size_t left = plain.size();
    while (left) { ssize_t w = write(fd, p, left); if (w <= 0) { close(fd); return 2; } p += w; left -= w; }
    close(fd);
    fprintf(stderr, "rb-km: wrote %zu-byte key to %s\n", plain.size(), outfile);
    return 0;
}

// Decrypt the metadata key using an ALREADY-LOADED blob (kmblob stripped) + appId + nonce/bodyAndMac.
static int do_decrypt(sp<IKeymasterDevice>& km, const std::string& kmblob, const std::string& appId,
                      const std::string& nonce, const std::string& bodyAndMac, const char* outfile,
                      const std::string& authToken = "") {
    std::vector<KeyParameter> params;
    if (!authToken.empty()) params.push_back(blobParam(Tag::AUTH_TOKEN, authToken));
    params.push_back(enumParam(Tag::BLOCK_MODE, (uint32_t)BlockMode::GCM));
    params.push_back(enumParam(Tag::PADDING, (uint32_t)PaddingMode::NONE));
    params.push_back(enumParam(Tag::MAC_LENGTH, GCM_MAC_BYTES * 8));
    if (!appId.empty()) params.push_back(blobParam(Tag::APPLICATION_ID, appId));
    params.push_back(blobParam(Tag::NONCE, nonce));
    ErrorCode beginErr = ErrorCode::UNKNOWN_ERROR; uint64_t handle = 0; bool got = false;
    hidl_vec<uint8_t> keyv((const uint8_t*)kmblob.data(), (const uint8_t*)kmblob.data()+kmblob.size());
    auto ret = km->begin(KeyPurpose::DECRYPT, keyv, hidl_vec<KeyParameter>(params),
        [&](ErrorCode e, const hidl_vec<KeyParameter>&, uint64_t h) { beginErr = e; handle = h; got = true; });
    if (!ret.isOk()) { fprintf(stderr, "rb-km: begin transport error: %s\n", ret.description().c_str()); return 2; }
    if (!got || beginErr != ErrorCode::OK) { fprintf(stderr, "rb-km: begin error %d\n", (int32_t)beginErr); return 1; }
    std::string plain;
    if (!updateAll(km, handle, bodyAndMac, &plain)) return 1;
    ErrorCode finErr = ErrorCode::UNKNOWN_ERROR; bool fgot = false;
    auto fret = km->finish(handle, hidl_vec<KeyParameter>(), hidl_vec<uint8_t>(), hidl_vec<uint8_t>(),
        [&](ErrorCode e, const hidl_vec<KeyParameter>&, const hidl_vec<uint8_t>& o) {
            finErr = e; plain.append((const char*)o.data(), o.size()); fgot = true; });
    if (!fret.isOk()) { fprintf(stderr, "rb-km: finish transport error\n"); return 2; }
    if (!fgot || finErr != ErrorCode::OK) { fprintf(stderr, "rb-km: finish error %d\n", (int32_t)finErr); return 1; }
    umask(077);
    int fd = open(outfile, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) { fprintf(stderr, "rb-km: cannot write %s\n", outfile); return 2; }
    const char* p = plain.data(); size_t left = plain.size();
    while (left) { ssize_t w = write(fd, p, left); if (w <= 0) { close(fd); return 2; } p += w; left -= w; }
    close(fd);
    fprintf(stderr, "rb-km: wrote %zu-byte key to %s\n", plain.size(), outfile);
    return 0;
}

// Test TWRP's success path: upgradeKey(blob, APPLICATION_ID) -> re-wrapped blob -> decrypt that.
static int cmd_upgrade(const char* keydir, const char* outfile) {
    std::string dir = keydir;
    std::string version, secdiscardable, encrypted, kmblob;
    if (!slurp(dir + "/version", &version)) return 2;
    if (!slurp(dir + "/secdiscardable", &secdiscardable)) return 2;
    if (!slurp(dir + "/encrypted_key", &encrypted)) return 2;
    if (!slurp(dir + "/keymaster_key_blob", &kmblob)) return 2;
    std::string appId = hashWithPrefix(kHashPrefix_secdiscardable, secdiscardable);
    if (kmblob.size() >= sizeof(kPkmBlob) && memcmp(kmblob.data(), kPkmBlob, sizeof(kPkmBlob)) == 0)
        kmblob.erase(0, sizeof(kPkmBlob));
    std::string nonce = encrypted.substr(0, GCM_NONCE_BYTES);
    std::string bodyAndMac = encrypted.substr(GCM_NONCE_BYTES);

    sp<IKeymasterDevice> km = IKeymasterDevice::getService();
    if (km == nullptr) { fprintf(stderr, "rb-km: getService null\n"); return 2; }

    std::vector<KeyParameter> up;
    up.push_back(blobParam(Tag::APPLICATION_ID, appId));
    ErrorCode upErr = ErrorCode::UNKNOWN_ERROR; std::string newBlob; bool ugot = false;
    hidl_vec<uint8_t> keyv((const uint8_t*)kmblob.data(), (const uint8_t*)kmblob.data()+kmblob.size());
    auto ret = km->upgradeKey(keyv, hidl_vec<KeyParameter>(up),
        [&](ErrorCode e, const hidl_vec<uint8_t>& nb) { upErr = e; newBlob.assign((const char*)nb.data(), nb.size()); ugot = true; });
    if (!ret.isOk()) { fprintf(stderr, "rb-km: upgradeKey transport error: %s\n", ret.description().c_str()); return 2; }
    fprintf(stderr, "rb-km: upgradeKey -> err=%d newBlob=%zu bytes\n", (int32_t)upErr, newBlob.size());
    if (!ugot || upErr != ErrorCode::OK || newBlob.empty()) return 1;
    // Decrypt with the upgraded blob.
    return do_decrypt(km, newBlob, appId, nonce, bodyAndMac, outfile);
}

// AES-GCM decryption of <data file> (nonce | ciphertext | tag) with a Keymaster blob that has no application id: the
// key keystore2 keeps for LockSettings ("synthetic_password_<id>"). With a screen lock it wants Gatekeeper's auth token.
static int cmd_gcm(const char* blobfile, const char* datafile, const char* outfile, const char* tokenfile) {
    std::string kmblob, data, token;
    if (tokenfile && !slurp(tokenfile, &token)) return 2;
    if (!slurp(blobfile, &kmblob) || !slurp(datafile, &data)) return 2;
    if (kmblob.size() >= sizeof(kPkmBlob) && memcmp(kmblob.data(), kPkmBlob, sizeof(kPkmBlob)) == 0)
        kmblob.erase(0, sizeof(kPkmBlob));
    if (data.size() < GCM_NONCE_BYTES + GCM_MAC_BYTES) { fprintf(stderr, "rb-km: %s is too short\n", datafile); return 2; }
    sp<IKeymasterDevice> km = IKeymasterDevice::getService();
    if (km == nullptr) { fprintf(stderr, "rb-km: getService null\n"); return 2; }
    return do_decrypt(km, kmblob, "", data.substr(0, GCM_NONCE_BYTES), data.substr(GCM_NONCE_BYTES), outfile, token);
}

int main(int argc, char** argv) {
    if (argc >= 2 && strcmp(argv[1], "probe") == 0) return cmd_probe();
    if (argc >= 2 && strcmp(argv[1], "selftest") == 0) return cmd_selftest();
    if (argc == 3 && strcmp(argv[1], "chars") == 0) return cmd_chars(argv[2]);
    if (argc == 4 && strcmp(argv[1], "unwrap") == 0) return cmd_unwrap(argv[2], argv[3]);
    if (argc == 4 && strcmp(argv[1], "upgrade") == 0) return cmd_upgrade(argv[2], argv[3]);
    if ((argc == 5 || argc == 6) && strcmp(argv[1], "gcm") == 0) return cmd_gcm(argv[2], argv[3], argv[4], argc == 6 ? argv[5] : nullptr);
    fprintf(stderr, "usage: rb-km probe | selftest | chars <keydir> | unwrap <keydir> <outfile> | upgrade <keydir> <outfile> | gcm <blob> <data> <outfile> [auth token]\n");
    return 2;
}
