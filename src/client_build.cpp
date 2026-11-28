#include "client_build.h"
#include <cstring>
#include <vector>

namespace TriuneFCT3D {

namespace {

// ---------------------------------------------------------------------------
// Tested Triune client builds (SHA-256 of the file on disk).
//
// When Triune patches eqgame.exe or EQGraphicsDX9.dll, TriuneFCT3D installs no
// hooks until the new hash is listed here. Add a hash ONLY after re-verifying
// every RVA and byte signature in eq_offsets.h / fct_hooks.cpp against the new
// file (TriuneFCT3D_Tests.exe checks the signatures on the local install).
// ---------------------------------------------------------------------------
constexpr const char* kTestedEqGame[] = {
    "4A456734AF62B465660610794780E48AC3B0161F7B96E13AEE86267C45EA49A3", // 2026-11-28, 8,774,656 bytes
};
constexpr const char* kTestedEqGfx[] = {
    "164FC072547AAB752567BA88BF6936D0E328C44A16A1480F340D27AEF0BA6290", // 2026-11-28, 1,604,608 bytes
};

constexpr uint32_t kK[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u,
};

inline uint32_t Rotr(uint32_t x, int n) {
    return (x >> n) | (x << (32 - n));
}

bool HashInList(const char* hex, const char* const* list, size_t count) {
    if (!hex || !hex[0]) return false;
    for (size_t i = 0; i < count; ++i) {
        if (_stricmp(hex, list[i]) == 0) return true;
    }
    return false;
}

void ParsePeHeader(const uint8_t* buf, size_t len, ModuleIdentity& id) {
    if (len < sizeof(IMAGE_DOS_HEADER)) return;
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(buf);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0) return;
    size_t ntOff = static_cast<size_t>(dos->e_lfanew);
    if (ntOff + sizeof(IMAGE_NT_HEADERS32) > len) return;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(buf + ntOff);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return;
    id.timeDateStamp = nt->FileHeader.TimeDateStamp;
    if (nt->OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR32_MAGIC) {
        id.sizeOfImage = nt->OptionalHeader.SizeOfImage;
    }
}

} // namespace

Sha256::Sha256()
    : state{0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
            0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u},
      block{}, totalBytes(0), blockLen(0) {}

void Sha256::Transform(const uint8_t* chunk) {
    uint32_t w[64];
    for (int i = 0; i < 16; ++i) {
        w[i] = (static_cast<uint32_t>(chunk[i * 4]) << 24) |
               (static_cast<uint32_t>(chunk[i * 4 + 1]) << 16) |
               (static_cast<uint32_t>(chunk[i * 4 + 2]) << 8) |
               static_cast<uint32_t>(chunk[i * 4 + 3]);
    }
    for (int i = 16; i < 64; ++i) {
        uint32_t s0 = Rotr(w[i - 15], 7) ^ Rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = Rotr(w[i - 2], 17) ^ Rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = state[0], b = state[1], c = state[2], d = state[3];
    uint32_t e = state[4], f = state[5], g = state[6], h = state[7];
    for (int i = 0; i < 64; ++i) {
        uint32_t S1 = Rotr(e, 6) ^ Rotr(e, 11) ^ Rotr(e, 25);
        uint32_t ch = (e & f) ^ (~e & g);
        uint32_t t1 = h + S1 + ch + kK[i] + w[i];
        uint32_t S0 = Rotr(a, 2) ^ Rotr(a, 13) ^ Rotr(a, 22);
        uint32_t mj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t t2 = S0 + mj;
        h = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }
    state[0] += a; state[1] += b; state[2] += c; state[3] += d;
    state[4] += e; state[5] += f; state[6] += g; state[7] += h;
}

void Sha256::Update(const void* data, size_t len) {
    const auto* p = static_cast<const uint8_t*>(data);
    totalBytes += len;
    while (len > 0) {
        if (blockLen == 0 && len >= 64) {
            Transform(p);
            p += 64;
            len -= 64;
            continue;
        }
        size_t take = 64 - blockLen;
        if (take > len) take = len;
        std::memcpy(block + blockLen, p, take);
        blockLen += take;
        p += take;
        len -= take;
        if (blockLen == 64) {
            Transform(block);
            blockLen = 0;
        }
    }
}

void Sha256::Final(uint8_t out[32]) {
    uint64_t bits = totalBytes * 8u;
    block[blockLen++] = 0x80;
    if (blockLen > 56) {
        std::memset(block + blockLen, 0, 64 - blockLen);
        Transform(block);
        blockLen = 0;
    }
    std::memset(block + blockLen, 0, 56 - blockLen);
    for (int i = 0; i < 8; ++i) {
        block[56 + i] = static_cast<uint8_t>(bits >> (56 - 8 * i));
    }
    Transform(block);
    blockLen = 0;
    for (int i = 0; i < 8; ++i) {
        out[i * 4]     = static_cast<uint8_t>(state[i] >> 24);
        out[i * 4 + 1] = static_cast<uint8_t>(state[i] >> 16);
        out[i * 4 + 2] = static_cast<uint8_t>(state[i] >> 8);
        out[i * 4 + 3] = static_cast<uint8_t>(state[i]);
    }
}

void Sha256ToHex(const uint8_t digest[32], char outHex[65]) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    for (int i = 0; i < 32; ++i) {
        outHex[i * 2]     = kHex[digest[i] >> 4];
        outHex[i * 2 + 1] = kHex[digest[i] & 0x0F];
    }
    outHex[64] = '\0';
}

ModuleIdentity IdentifyFile(const wchar_t* path) {
    ModuleIdentity id{};
    if (!path || !path[0]) return id;
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (h == INVALID_HANDLE_VALUE) return id;

    std::vector<uint8_t> buf(256 * 1024);
    Sha256 sha;
    bool first = true;
    bool ok = true;
    for (;;) {
        DWORD got = 0;
        if (!ReadFile(h, buf.data(), static_cast<DWORD>(buf.size()), &got, nullptr)) {
            ok = false;
            break;
        }
        if (got == 0) break;
        if (first) {
            ParsePeHeader(buf.data(), got, id);
            first = false;
        }
        sha.Update(buf.data(), got);
    }
    CloseHandle(h);
    if (!ok) return ModuleIdentity{};

    uint8_t digest[32];
    sha.Final(digest);
    Sha256ToHex(digest, id.sha256);
    id.found = true;
    return id;
}

bool Sha256FileHex(const wchar_t* path, char outHex[65]) {
    ModuleIdentity id = IdentifyFile(path);
    if (!id.found) return false;
    std::memcpy(outHex, id.sha256, sizeof(id.sha256));
    return true;
}

bool IsTestedEqGameHash(const char* hex) {
    return HashInList(hex, kTestedEqGame, sizeof(kTestedEqGame) / sizeof(kTestedEqGame[0]));
}

bool IsTestedEqGfxHash(const char* hex) {
    return HashInList(hex, kTestedEqGfx, sizeof(kTestedEqGfx) / sizeof(kTestedEqGfx[0]));
}

const char* ClientCheck::ChangedFiles() const {
    if (!eqgameTested && !gfxTested) return "eqgame.exe and EQGraphicsDX9.dll";
    if (!eqgameTested) return "eqgame.exe";
    if (!gfxTested) return "EQGraphicsDX9.dll";
    return "";
}

ClientCheck CheckClientFiles(const wchar_t* eqgamePath, const wchar_t* gfxPath, const wchar_t* dinputPath) {
    ClientCheck c{};
    c.eqgame = IdentifyFile(eqgamePath);
    c.gfx    = IdentifyFile(gfxPath);
    if (dinputPath) c.dinput = IdentifyFile(dinputPath);
    c.eqgameTested = c.eqgame.found && IsTestedEqGameHash(c.eqgame.sha256);
    c.gfxTested    = c.gfx.found && IsTestedEqGfxHash(c.gfx.sha256);
    return c;
}

} // namespace TriuneFCT3D
