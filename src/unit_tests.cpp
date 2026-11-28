#include "client_build.h"
#include "eq_offsets.h"
#include "fct_config.h"
#include "fct_events.h"
#include "fct_physics.h"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

using namespace TriuneFCT3D;

namespace TriuneFCT3D {
bool RequestUnload() { return true; }
}

namespace {

int g_pass = 0;
int g_fail = 0;

void Check(bool cond, const char* name) {
    if (cond) {
        ++g_pass;
    } else {
        ++g_fail;
        std::printf("FAIL: %s\n", name);
    }
}

bool Near(float a, float b, float eps = 1e-3f) {
    return std::fabs(a - b) <= eps;
}

bool ReadPeFileRvaBytes(const char* path, uintptr_t rva, uint8_t* out, size_t len) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    f.seekg(0, std::ios::end);
    size_t sz = static_cast<size_t>(f.tellg());
    f.seekg(0, std::ios::beg);
    std::vector<uint8_t> buf(sz);
    if (!f.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(sz))) return false;
    if (sz < 0x100) return false;

    uint32_t peOff = 0;
    std::memcpy(&peOff, buf.data() + 0x3C, 4);
    uint16_t numSec = 0, optSz = 0;
    std::memcpy(&numSec, buf.data() + peOff + 6, 2);
    std::memcpy(&optSz, buf.data() + peOff + 20, 2);
    size_t secOff = peOff + 24 + optSz;

    for (uint16_t i = 0; i < numSec; ++i) {
        size_t s = secOff + i * 40;
        uint32_t va = 0, rs = 0, rp = 0;
        std::memcpy(&va, buf.data() + s + 12, 4);
        std::memcpy(&rs, buf.data() + s + 16, 4);
        std::memcpy(&rp, buf.data() + s + 20, 4);
        if (rva >= va && rva + len <= va + rs) {
            size_t fileOff = rp + (rva - va);
            std::memcpy(out, buf.data() + fileOff, len);
            return true;
        }
    }
    return false;
}

std::string GetExeDir() {
    char buf[MAX_PATH]{};
    GetModuleFileNameA(nullptr, buf, MAX_PATH);
    std::string s(buf);
    size_t pos = s.find_last_of("\\/");
    return (pos == std::string::npos) ? "." : s.substr(0, pos);
}

void TestBinarySignatures(const std::string& dir) {
    std::string eqExe = dir + "\\..\\..\\eqgame.exe";
    std::string eqGfx = dir + "\\..\\..\\EQGraphicsDX9.dll";

    uint8_t bHit[5]{};
    Check(ReadPeFileRvaBytes(eqExe.c_str(), RVA_ReportSuccessfulHit, bHit, 5), "Read eqgame.exe ReportSuccessfulHit");
    static constexpr uint8_t kExpHit[5] = { 0xB8, 0xC4, 0x13, 0x00, 0x00 };
    Check(std::memcmp(bHit, kExpHit, 5) == 0, "eqgame.exe ReportSuccessfulHit bytes == B8 C4 13 00 00");

    uint8_t bDsp[6]{};
    Check(ReadPeFileRvaBytes(eqExe.c_str(), RVA_dsp_chat, bDsp, 6), "Read eqgame.exe dsp_chat");
    static constexpr uint8_t kExpDsp[6] = { 0x64, 0xA1, 0x00, 0x00, 0x00, 0x00 };
    Check(std::memcmp(bDsp, kExpDsp, 6) == 0, "eqgame.exe dsp_chat bytes == 64 A1 00 00 00 00");

    uint8_t bRender[5]{};
    Check(ReadPeFileRvaBytes(eqGfx.c_str(), RVA_Render3DTextCall, bRender, 5), "Read EQGraphicsDX9.dll Render3DTextCall");
    static constexpr uint8_t kExpRen[5] = { 0xE8, 0x54, 0x6B, 0x01, 0x00 };
    Check(std::memcmp(bRender, kExpRen, 5) == 0, "EQGraphicsDX9.dll Render3DTextCall bytes == E8 54 6B 01 00");
}

std::string Sha256Hex(const void* data, size_t len) {
    Sha256 sha;
    sha.Update(data, len);
    uint8_t d[32];
    sha.Final(d);
    char hex[65];
    Sha256ToHex(d, hex);
    return hex;
}

void TestSha256() {
    Check(Sha256Hex("", 0) == "E3B0C44298FC1C149AFBF4C8996FB92427AE41E4649B934CA495991B7852B855", "SHA-256 empty");
    Check(Sha256Hex("abc", 3) == "BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD", "SHA-256 abc");
    const char* m448 = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    Check(Sha256Hex(m448, std::strlen(m448)) == "248D6A61D20638B8E5C026930C3E6039A33CE45964FF2167F6ECEDD419DB06C1",
          "SHA-256 448-bit message (padding spills into a second block)");

    // One million 'a', fed in uneven chunks to exercise the block-buffer paths.
    std::vector<char> a(1000000, 'a');
    Sha256 sha;
    size_t off = 0;
    static constexpr size_t kChunks[] = { 1, 63, 64, 65, 127, 4096, 7 };
    for (size_t i = 0; off < a.size(); ++i) {
        size_t take = std::min(kChunks[i % 7], a.size() - off);
        sha.Update(a.data() + off, take);
        off += take;
    }
    uint8_t d[32];
    sha.Final(d);
    char hex[65];
    Sha256ToHex(d, hex);
    Check(std::strcmp(hex, "CDC76E5C9914FB9281A1C7E284D73E67F1809A48A497200E046D39CCC7112CD0") == 0,
          "SHA-256 one million 'a' (chunked)");
}

void TestClientBuildCheck(const std::string& dir) {
    Check(IsTestedEqGameHash("4a456734af62b465660610794780e48ac3b0161f7b96e13aee86267c45ea49a3"),
          "Tested eqgame hash matches case-insensitively");
    Check(!IsTestedEqGameHash("0000000000000000000000000000000000000000000000000000000000000000"),
          "Unknown eqgame hash rejected");
    Check(!IsTestedEqGfxHash("") && !IsTestedEqGfxHash(nullptr), "Empty gfx hash rejected");

    // Compatibility check against the local install, like TestBinarySignatures.
    std::wstring wdir(dir.begin(), dir.end());
    std::wstring eqExe = wdir + L"\\..\\..\\eqgame.exe";
    std::wstring eqGfx = wdir + L"\\..\\..\\EQGraphicsDX9.dll";
    ClientCheck chk = CheckClientFiles(eqExe.c_str(), eqGfx.c_str(), nullptr);
    Check(chk.eqgame.found && chk.gfx.found, "Hash local eqgame.exe and EQGraphicsDX9.dll");
    Check(chk.Ok(), "Local client build is a tested build");
    Check(chk.eqgame.timeDateStamp != 0 && chk.eqgame.sizeOfImage != 0 &&
              chk.gfx.timeDateStamp != 0 && chk.gfx.sizeOfImage != 0,
          "PE TimeDateStamp/SizeOfImage read from client files");
    if (!chk.Ok()) {
        std::printf("  eqgame.exe        sha256=%s\n  EQGraphicsDX9.dll sha256=%s\n", chk.eqgame.sha256, chk.gfx.sha256);
    }

    ClientCheck missing = CheckClientFiles(L"C:\\nonexistent\\eqgame.exe", eqGfx.c_str(), nullptr);
    Check(!missing.eqgame.found && !missing.Ok() && std::strcmp(missing.ChangedFiles(), "eqgame.exe") == 0,
          "Missing eqgame.exe fails the check");
}

void TestCameraProjection() {
    CCamera cam{};
    cam.nearClip = 1.0f;
    cam.farClip  = 1000.0f;
    cam.projQ    = cam.farClip / (cam.farClip - cam.nearClip);
    cam.viewLeft = 0.0f;
    cam.viewTop  = 0.0f;
    cam.halfW    = 960.0f;
    cam.halfH    = 540.0f;
    cam.viewportW = 1920;
    cam.viewportH = 1080;
    cam.posX = 0.0f; cam.posY = 0.0f; cam.posZ = 0.0f;
    // Looking down +Y: forward=(0,1,0), right=(1,0,0), up=(0,0,1)
    cam.m48 = 0.0f; cam.m54 = 1.0f; cam.m60 = 0.0f;
    cam.m6c = 1.0f; cam.m70 = 0.0f; cam.m74 = 0.0f;
    cam.m78 = 0.0f; cam.m7c = 0.0f; cam.m80 = 1.0f;

    float sx = 0, sy = 0, z = 0, rhw = 0, vz = 0;
    Check(ProjectWorldToScreen(&cam, 0.0f, 10.0f, 0.0f, sx, sy, z, rhw, vz), "Project center point");
    Check(Near(sx, 960.0f) && Near(sy, 540.0f) && Near(vz, 10.0f) && Near(rhw, 0.1f), "Center point coords");
    Check(z > 0.8f && z < 0.99f, "Center point ndcZ in (0.8, 0.99)");

    float sxFar = 0, syFar = 0, zFar = 0, rhwFar = 0, vzFar = 0;
    Check(ProjectWorldToScreen(&cam, 0.0f, 50.0f, 0.0f, sxFar, syFar, zFar, rhwFar, vzFar), "Project far point");
    Check(z < zFar, "Closer point ndcZ < farther point ndcZ");

    // Point to the right (+X) and up (+Z)
    Check(ProjectWorldToScreen(&cam, 5.0f, 10.0f, 2.0f, sx, sy, z, rhw, vz), "Project off-center point");
    Check(sx > 960.0f && sy < 540.0f, "Off-center screen quadrant");

    // Behind camera
    Check(!ProjectWorldToScreen(&cam, 0.0f, -5.0f, 0.0f, sx, sy, z, rhw, vz), "Reject behind-camera point");

    // Viewport offset
    cam.viewLeft = 100.0f; cam.viewTop = 50.0f;
    Check(ProjectWorldToScreen(&cam, 0.0f, 10.0f, 0.0f, sx, sy, z, rhw, vz), "Project with viewport offset");
    Check(Near(sx, 1060.0f) && Near(sy, 590.0f), "Viewport offset applied");
}

void TestPhysics() {
    FctConfig cfg{};
    cfg.enabled = true;
    cfg.minVelocity = 4.0f;
    cfg.maxVelocity = 4.0f;
    cfg.minAngle = 90.0f;
    cfg.maxAngle = 90.0f; // Straight up
    cfg.gravity = 4.0f;
    cfg.drag = 0.98f;
    cfg.duration = 1.0f;
    cfg.maxDistance = 200.0f;
    cfg.Sanitize();

    CCamera cam{};
    cam.posX = 0; cam.posY = 0; cam.posZ = 0;
    cam.m6c = 1.0f; cam.m70 = 0.0f;

    FctParticlePool pool;
    // Distance cull at > 200 units (205^2 > 40000)
    pool.SpawnParticle("FAR", 0xFFFFFFFFu, FctCategory::You, FctKind::Melee, 1, 205.0f, 0.0f, 0.0f, &cam, cfg);
    Check(pool.ActiveCount() == 0, "Distance cull > 200 units");

    // Spawn inside range
    pool.SpawnParticle("123", 0xFFFFFFFFu, FctCategory::You, FctKind::Melee, 1, 10.0f, 0.0f, 5.0f, &cam, cfg);
    Check(pool.ActiveCount() == 1, "Spawn particle inside range");

    // Step 0.5s (30 ticks at 1/60s)
    for (int i = 0; i < 30; ++i) {
        pool.Step(1.0f / 60.0f, cfg, false);
    }
    FctRenderSnapshot snap[4];
    int n = pool.CopyRenderSnapshots(snap, 4);
    Check(n == 1, "Particle alive at 0.5s");
    Check(snap[0].wz > 5.5f, "Particle rose under ballistic arc");
    Check(Near(snap[0].alpha, 1.0f), "Alpha == 1.0 before 60% duration");

    // Alpha fade check at 80% duration
    Check(Near(FctParticlePool::ComputeAlpha(0.8f, 1.0f), 0.5f), "Alpha == 0.5 at 80% duration");

    // Step past 1.0s expiration
    for (int i = 0; i < 35; ++i) {
        pool.Step(1.0f / 60.0f, cfg, false);
    }
    Check(pool.ActiveCount() == 0, "Particle expires after duration");

    // Overflow eviction check (> 256 particles)
    for (int i = 0; i < 300; ++i) {
        pool.SpawnParticle("99", 0xFFFFFFFFu, FctCategory::You, FctKind::Melee, 1, 10.0f, 0.0f, 5.0f, &cam, cfg);
    }
    Check(pool.ActiveCount() == FctParticlePool::kMaxParticles, "Pool caps cleanly at 256");
    pool.Clear();
    Check(pool.ActiveCount() == 0, "Pool Clear()");
}

void TestChatAndConfig(const std::string& dir) {
    char buf[48]{};
    FormatCommaInt(1234567, "+", "!", buf, sizeof(buf));
    Check(std::strcmp(buf, "+1,234,567!") == 0, "FormatCommaInt +1,234,567!");

    ParsedChatEvent ev{};
    Check(ParseChatLineForTest("You score a critical hit! (4512)", ev) && ev.isCrit && ev.amount == 4512, "Parse melee crit");
    Check(ParseChatLineForTest("a goblin has taken 210 damage from your Chords of Dissonance.", ev) &&
              ev.kind == FctKind::Dot && ev.amount == 210 && std::strcmp(ev.targetName, "a goblin") == 0,
          "Parse DoT tick");
    Check(ParseChatLineForTest("You have been healed for 850 points.", ev) &&
              ev.kind == FctKind::Heal && std::strcmp(ev.displayText, "+850") == 0,
          "Parse self heal");
    Check(ParseChatLineForTest("--You have looted a Rust-Covered Sword.--", ev) &&
              ev.kind == FctKind::Loot && std::strcmp(ev.displayText, "+Rust-Covered Sword") == 0,
          "Parse loot item");
    Check(ParseChatLineForTest("You receive 12 platinum, 3 gold from Merchant Bob for Fine Steel Sword.", ev) &&
              ev.kind == FctKind::Sell,
          "Parse sell coin");
    Check(ParseChatLineForTest("[NMS] Windstone sold for 17 platinum.", ev) &&
              ev.valid && ev.kind == FctKind::Sell && ev.category == FctCategory::Sell &&
              std::strcmp(ev.displayText, "+17 platinum") == 0,
          "Parse NMS sell coin");

    std::string tmpIni = dir + "\\test_temp_fct.ini";
    DeleteFileA(tmpIni.c_str());

    FctConfig c1{};
    c1.occlude = false;
    c1.gravity = 4.25f;
    c1.youHitText = 2;
    c1.Sanitize();
    Check(SaveFctConfig(c1, tmpIni.c_str()), "SaveFctConfig temp INI");

    FctConfig c2{};
    Check(LoadFctConfig(c2, tmpIni.c_str()), "LoadFctConfig temp INI");
    Check(!c2.occlude && Near(c2.gravity, 4.25f) && c2.youHitText == 2, "Config INI round-trip");
    DeleteFileA(tmpIni.c_str());
}

void TestLoadDllImage(const std::string& dir) {
    std::string dllPath = dir + "\\TriuneFCT3D.dll";
    HMODULE h = LoadLibraryExA(dllPath.c_str(), nullptr, DONT_RESOLVE_DLL_REFERENCES);
    Check(h != nullptr, "LoadLibraryExA(TriuneFCT3D.dll, DONT_RESOLVE_DLL_REFERENCES)");
    if (h) FreeLibrary(h);
}

} // namespace

int main() {
    std::string dir = GetExeDir();
    TestBinarySignatures(dir);
    TestSha256();
    TestClientBuildCheck(dir);
    TestCameraProjection();
    TestPhysics();
    TestChatAndConfig(dir);
    TestLoadDllImage(dir);

    std::printf("TriuneFCT3D_Tests: %d passed, %d failed\n", g_pass, g_fail);
    return (g_fail == 0) ? 0 : 1;
}
