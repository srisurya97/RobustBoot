/*
 * rb-ks: keystore2 AIDL client — unwrap the /data metadata-encryption KEK through EvoX's OWN keystore2 + km_compat,
 * exactly as vold's KeyStorage.cpp does, instead of calling the keymaster@3.0 HAL directly (which refuses legacy-TEE
 * keys with -24). This is the faithful path: keystore2 is running in the chroot, wrapping the device's
 * android.hardware.keymaster@3.0 TA via libkm_compat.
 *
 *   rb-ks unwrap <keydir> <outfile>
 *
 * keydir = /metadata/vold/metadata_encryption/key (secdiscardable, keymaster_key_blob, encrypted_key, version).
 * The keymaster_key_blob is passed WHOLE, with its "pKMblob\0" prefix — km_compat strips it itself (the opposite of
 * the direct-HAL path). The 64-byte unwrapped key is written to outfile with umask 077 and is NEVER printed.
 */
#include <cstdio>
#include <cstring>
#include <cstdint>
#include <string>
#include <vector>
#include <optional>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>

#include <android/binder_manager.h>
#include <android/binder_process.h>
#include <android/binder_auto_utils.h>

#include <aidl/android/system/keystore2/IKeystoreService.h>
#include <aidl/android/system/keystore2/IKeystoreSecurityLevel.h>
#include <aidl/android/system/keystore2/IKeystoreOperation.h>
#include <aidl/android/system/keystore2/KeyDescriptor.h>
#include <aidl/android/system/keystore2/CreateOperationResponse.h>
#include <aidl/android/system/keystore2/Domain.h>
#include <aidl/android/hardware/security/keymint/SecurityLevel.h>
#include <aidl/android/hardware/security/keymint/KeyParameter.h>
#include <aidl/android/hardware/security/keymint/KeyParameterValue.h>
#include <aidl/android/hardware/security/keymint/Tag.h>
#include <aidl/android/hardware/security/keymint/KeyPurpose.h>
#include <aidl/android/hardware/security/keymint/BlockMode.h>
#include <aidl/android/hardware/security/keymint/PaddingMode.h>

using namespace aidl::android::system::keystore2;
namespace km = aidl::android::hardware::security::keymint;

static const char* kHashPrefix_secdiscardable = "Android secdiscardable SHA512";
static const size_t SHA512_CBLOCK = 128;
static const size_t SHA512_DIGEST_LENGTH = 64;

// ---- self-contained SHA-512 (no OpenSSL dependency) ----
namespace {
typedef struct { uint64_t h[8]; uint64_t len; uint8_t buf[128]; size_t n; } sha512_ctx;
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
    if (fd < 0) { fprintf(stderr, "rb-ks: cannot open %s\n", path.c_str()); return false; }
    out->clear(); char b[4096]; ssize_t n;
    while ((n = read(fd, b, sizeof b)) > 0) out->append(b, (size_t)n);
    close(fd); return true;
}

static km::KeyParameter kpPurpose(km::KeyPurpose v) {
    km::KeyParameter p; p.tag = km::Tag::PURPOSE;
    p.value = km::KeyParameterValue::make<km::KeyParameterValue::keyPurpose>(v);
    return p;
}
static km::KeyParameter kpBlockMode(km::BlockMode v) {
    km::KeyParameter p; p.tag = km::Tag::BLOCK_MODE;
    p.value = km::KeyParameterValue::make<km::KeyParameterValue::blockMode>(v);
    return p;
}
static km::KeyParameter kpPadding(km::PaddingMode v) {
    km::KeyParameter p; p.tag = km::Tag::PADDING;
    p.value = km::KeyParameterValue::make<km::KeyParameterValue::paddingMode>(v);
    return p;
}
static km::KeyParameter kpInt(km::Tag t, int32_t v) {
    km::KeyParameter p; p.tag = t;
    p.value = km::KeyParameterValue::make<km::KeyParameterValue::integer>(v);
    return p;
}
static km::KeyParameter kpBlob(km::Tag t, const std::string& v) {
    km::KeyParameter p; p.tag = t;
    p.value = km::KeyParameterValue::make<km::KeyParameterValue::blob>(
        std::vector<uint8_t>(v.begin(), v.end()));
    return p;
}

int main(int argc, char** argv) {
    if (argc < 4 || std::string(argv[1]) != "unwrap") {
        fprintf(stderr, "usage: rb-ks unwrap <keydir> <outfile>\n");
        return 2;
    }
    std::string dir = argv[2], out = argv[3];
    std::string secdiscardable, kmblob, encrypted;
    if (!slurp(dir + "/secdiscardable", &secdiscardable)) return 2;
    if (!slurp(dir + "/keymaster_key_blob", &kmblob)) return 2;   // WHOLE blob incl. "pKMblob\0" prefix
    if (!slurp(dir + "/encrypted_key", &encrypted)) return 2;
    if (encrypted.size() < 12 + 16) { fprintf(stderr, "rb-ks: encrypted_key too short\n"); return 2; }

    // appId = SHA512("Android secdiscardable SHA512"||secdiscardable); metadata key's secret is empty (no stretch).
    std::string appId = hashWithPrefix(kHashPrefix_secdiscardable, secdiscardable);
    std::string nonce = encrypted.substr(0, 12);
    std::string bodyAndMac = encrypted.substr(12);

    ABinderProcess_setThreadPoolMaxThreadCount(1);
    ABinderProcess_startThreadPool();

    ndk::SpAIBinder b(AServiceManager_getService("android.system.keystore2.IKeystoreService/default"));
    auto ks = IKeystoreService::fromBinder(b);
    if (!ks) { fprintf(stderr, "rb-ks: keystore2 service not found\n"); return 3; }

    std::shared_ptr<IKeystoreSecurityLevel> sl;
    auto st = ks->getSecurityLevel(km::SecurityLevel::TRUSTED_ENVIRONMENT, &sl);
    if (!st.isOk() || !sl) {
        fprintf(stderr, "rb-ks: getSecurityLevel: %s\n", st.getDescription().c_str());
        return 3;
    }

    KeyDescriptor kd;
    kd.domain = Domain::BLOB;
    kd.nspace = 100;   // VOLD_NAMESPACE — keystore2_key_contexts maps 100 -> u:object_r:vold_key (as vold does)
    kd.blob = std::vector<uint8_t>(kmblob.begin(), kmblob.end());

    std::vector<km::KeyParameter> params;
    params.push_back(kpPurpose(km::KeyPurpose::DECRYPT));
    params.push_back(kpBlockMode(km::BlockMode::GCM));
    params.push_back(kpPadding(km::PaddingMode::NONE));
    params.push_back(kpInt(km::Tag::MAC_LENGTH, 128));
    params.push_back(kpBlob(km::Tag::APPLICATION_ID, appId));
    params.push_back(kpBlob(km::Tag::NONCE, nonce));

    CreateOperationResponse resp;
    st = sl->createOperation(kd, params, /*forced=*/false, &resp);
    if (!st.isOk()) {
        fprintf(stderr, "rb-ks: createOperation(DECRYPT) failed: %s (exc=%d svc=%d)\n",
                st.getDescription().c_str(), st.getExceptionCode(), st.getServiceSpecificError());
        return 4;
    }
    if (!resp.iOperation) { fprintf(stderr, "rb-ks: no operation returned\n"); return 4; }
    if (resp.upgradedBlob)
        fprintf(stderr, "rb-ks: note: key required upgrade (%zu-byte upgraded blob available)\n",
                resp.upgradedBlob->size());

    std::vector<uint8_t> plain;
    std::optional<std::vector<uint8_t>> o1;
    st = resp.iOperation->update(std::vector<uint8_t>(bodyAndMac.begin(), bodyAndMac.end()), &o1);
    if (!st.isOk()) {
        fprintf(stderr, "rb-ks: update failed: %s (svc=%d)\n",
                st.getDescription().c_str(), st.getServiceSpecificError());
        resp.iOperation->abort();
        return 5;
    }
    if (o1) plain.insert(plain.end(), o1->begin(), o1->end());

    std::optional<std::vector<uint8_t>> o2;
    st = resp.iOperation->finish(std::nullopt, std::nullopt, &o2);
    if (!st.isOk()) {
        fprintf(stderr, "rb-ks: finish failed: %s (svc=%d)\n",
                st.getDescription().c_str(), st.getServiceSpecificError());
        return 6;
    }
    if (o2) plain.insert(plain.end(), o2->begin(), o2->end());

    umask(077);
    int fd = open(out.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) { fprintf(stderr, "rb-ks: cannot write %s\n", out.c_str()); return 7; }
    (void)!write(fd, plain.data(), plain.size());
    close(fd);
    fprintf(stderr, "rb-ks: SUCCESS — unwrapped %zu-byte metadata key to %s\n", plain.size(), out.c_str());
    return 0;
}
