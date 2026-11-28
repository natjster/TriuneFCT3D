#include "fct_events.h"
#include "fct_config.h"
#include "fct_renderer.h"
#include "version.h"
#include <algorithm>
#include <cctype>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace TriuneFCT3D {

namespace {

char    g_logPath[MAX_PATH]{};
bool    g_cmdRegistered = false;
FctDiagnostics g_diag{};

bool    g_clientTested = true;
char    g_clientSummary[96]{};
char    g_clientChanged[64]{};
bool    g_announced = false;
DWORD   g_inGameSinceTick = 0;

// Colors (ARGB)
constexpr uint32_t kColYouMelee   = 0xFFFFF5D6u;
constexpr uint32_t kColYouSpell   = 0xFF68D8FFu;
constexpr uint32_t kColYouDot     = 0xFFC88CFFu;
constexpr uint32_t kColYouCrit    = 0xFFFFD030u;
constexpr uint32_t kColPet        = 0xFFA8E6CFu;
constexpr uint32_t kColIncoming   = 0xFFFF5252u;
constexpr uint32_t kColHeal       = 0xFF4DFF88u;
constexpr uint32_t kColHealCrit   = 0xFF98FFB8u;
constexpr uint32_t kColDefense    = 0xFFFFE082u;
constexpr uint32_t kColMiss       = 0xFFB0BEC5u;
constexpr uint32_t kColOther      = 0xFFD8D8D8u;
constexpr uint32_t kColLoot       = 0xFFFFD54Fu;
constexpr uint32_t kColSell       = 0xFF81C784u;

struct RingCrit {
    int   amount = 0;
    bool  isHeal = false;
    DWORD tick   = 0;
};

struct RingHit {
    int     amount = 0;
    FctKind kind   = FctKind::Melee;
    DWORD   tick   = 0;
};

CRITICAL_SECTION g_evtCs;
bool             g_evtCsInit = false;
RingCrit         g_recentCrits[16]{};
int              g_critWrite = 0;
RingHit          g_recentHits[32]{};
int              g_hitWrite  = 0;

void EnsureEvtCs() {
    if (!g_evtCsInit) {
        InitializeCriticalSection(&g_evtCs);
        g_evtCsInit = true;
    }
}

void RecordRecentCrit(int amount, bool isHeal) {
    if (amount <= 0) return;
    EnsureEvtCs();
    EnterCriticalSection(&g_evtCs);
    g_recentCrits[g_critWrite % 16] = { amount, isHeal, GetTickCount() };
    g_critWrite = (g_critWrite + 1) % 16;
    LeaveCriticalSection(&g_evtCs);
}

bool ConsumeRecentCrit(int amount, bool isHeal) {
    if (amount <= 0) return false;
    EnsureEvtCs();
    DWORD now = GetTickCount();
    bool found = false;
    EnterCriticalSection(&g_evtCs);
    for (auto& c : g_recentCrits) {
        if (c.amount == amount && c.isHeal == isHeal && (now - c.tick) <= 180) {
            c.amount = 0;
            found = true;
            break;
        }
    }
    LeaveCriticalSection(&g_evtCs);
    return found;
}

void RecordRecentHit(int amount, FctKind kind) {
    if (amount <= 0) return;
    EnsureEvtCs();
    EnterCriticalSection(&g_evtCs);
    g_recentHits[g_hitWrite % 32] = { amount, kind, GetTickCount() };
    g_hitWrite = (g_hitWrite + 1) % 32;
    LeaveCriticalSection(&g_evtCs);
}

bool WasRecentlyHandledByPacket(int amount, FctKind kind) {
    if (amount <= 0) return false;
    EnsureEvtCs();
    DWORD now = GetTickCount();
    bool found = false;
    EnterCriticalSection(&g_evtCs);
    for (auto& h : g_recentHits) {
        if (h.amount == amount && (now - h.tick) <= 180) {
            if (h.kind == kind || (kind == FctKind::Dot && h.kind == FctKind::Spell) ||
                (kind == FctKind::Heal && h.kind == FctKind::HealCrit)) {
                h.amount = 0;
                found = true;
                break;
            }
        }
    }
    LeaveCriticalSection(&g_evtCs);
    return found;
}

uint32_t ColorForKind(FctKind kind) {
    switch (kind) {
        case FctKind::Melee:    return kColYouMelee;
        case FctKind::Spell:    return kColYouSpell;
        case FctKind::Dot:      return kColYouDot;
        case FctKind::Crit:     return kColYouCrit;
        case FctKind::Pet:      return kColPet;
        case FctKind::Incoming: return kColIncoming;
        case FctKind::Heal:     return kColHeal;
        case FctKind::HealCrit: return kColHealCrit;
        case FctKind::Defense:  return kColDefense;
        case FctKind::Miss:     return kColMiss;
        case FctKind::Loot:     return kColLoot;
        case FctKind::Sell:     return kColSell;
    }
    return kColYouMelee;
}

bool CategoryAllowed(const FctConfig& cfg, FctCategory cat, bool isNumber) {
    int mode = 0;
    switch (cat) {
        case FctCategory::You:   mode = cfg.youHitText; break;
        case FctCategory::Self:  mode = cfg.selfHitText; break;
        case FctCategory::Other: mode = cfg.otherHitText; break;
        case FctCategory::Loot:  return cfg.lootText;
        case FctCategory::Sell:  return cfg.sellText;
    }
    if (mode <= 0) return false;
    if (mode == 2 && !isNumber) return false;
    return true;
}

void SpawnOnTargetOrPlayer(const char* text, FctCategory cat, FctKind kind,
                           EQPlayer* pAnchor, bool isCrit) {
    const FctConfig& cfg = GetFctConfig();
    if (!cfg.enabled) return;
    if (!pAnchor) pAnchor = GetLocalPlayer();
    if (!pAnchor) return;

    float wx = 0.0f, wy = 0.0f, wz = 0.0f;
    if (!TryGetSpawnHeadPos(pAnchor, wx, wy, wz)) return;

    uint32_t color = (cat == FctCategory::Other && kind != FctKind::Heal && kind != FctKind::HealCrit)
                         ? kColOther
                         : ColorForKind(kind);

    GetParticlePool().SpawnParticle(
        text, color, cat, kind,
        static_cast<uint16_t>(pAnchor->SpawnID),
        wx, wy, wz, GetCamera(), cfg, isCrit);

    ++g_diag.particlesSpawned;
    if (!g_diag.loggedFirstSpawn) {
        g_diag.loggedFirstSpawn = true;
        LogFct("First particle spawned: text=\"%s\" pos=(%.1f,%.1f,%.1f) cam=%p",
               text, wx, wy, wz, static_cast<const void*>(GetCamera()));
    }
}

bool ParseTrailingParenInt(const char* s, int& outVal) {
    const char* open = std::strchr(s, '(');
    if (!open) return false;
    char* endPtr = nullptr;
    long v = std::strtol(open + 1, &endPtr, 10);
    if (endPtr == open + 1 || *endPtr != ')' || v <= 0) return false;
    outVal = static_cast<int>(v);
    return true;
}

bool ParseLeadingInt(const char* s, int& outVal, const char** after = nullptr) {
    if (!s) return false;
    while (*s == ' ') ++s;
    if (!std::isdigit(static_cast<unsigned char>(*s))) return false;
    char* endPtr = nullptr;
    long v = std::strtol(s, &endPtr, 10);
    if (endPtr == s || v < 0) return false;
    outVal = static_cast<int>(v);
    if (after) *after = endPtr;
    return true;
}

bool StartsWith(const char* s, const char* prefix) {
    return s && prefix && std::strncmp(s, prefix, std::strlen(prefix)) == 0;
}

bool StartsWithI(const char* s, const char* prefix) {
    return s && prefix && _strnicmp(s, prefix, std::strlen(prefix)) == 0;
}

} // namespace

FctDiagnostics& GetDiagnostics() {
    return g_diag;
}

void SetClientStatus(bool tested, const char* summary, const char* changedFiles) {
    g_clientTested = tested;
    std::snprintf(g_clientSummary, sizeof(g_clientSummary), "%s", summary ? summary : "");
    std::snprintf(g_clientChanged, sizeof(g_clientChanged), "%s", changedFiles ? changedFiles : "");
}

bool IsClientTested() {
    return g_clientTested;
}

void MaybeAnnounceLoaded(int gameState) {
    if (g_announced) return;
    if (gameState != GAME_STATE_INGAME) {
        g_inGameSinceTick = 0;
        return;
    }
    DWORD now = GetTickCount();
    if (g_inGameSinceTick == 0) {
        g_inGameSinceTick = now ? now : 1;
        return;
    }
    if (now - g_inGameSinceTick < 3000) return;
    g_announced = true;
    PrintChat("[TriuneFCT3D] Version " TRIUNEFCT3D_VERSION " loaded - type /fct help for options.", 10);
    LogFct("Printed load message in chat");
}

void SetLogModuleHandle(HMODULE hMod) {
    char modPath[MAX_PATH]{};
    DWORD n = GetModuleFileNameA(hMod, modPath, MAX_PATH);
    if (n > 0 && n < MAX_PATH) {
        std::string s(modPath);
        size_t pos = s.find_last_of("\\/");
        if (pos != std::string::npos) {
            std::snprintf(g_logPath, sizeof(g_logPath), "%s\\triune_fct3d.log", s.substr(0, pos).c_str());
            return;
        }
    }
    std::snprintf(g_logPath, sizeof(g_logPath), "triune_fct3d.log");
}

void LogFct(const char* fmt, ...) {
    if (g_logPath[0] == '\0') return;
    FILE* f = std::fopen(g_logPath, "a");
    if (!f) return;
    SYSTEMTIME st{};
    GetLocalTime(&st);
    std::fprintf(f, "[%04u-%02u-%02u %02u:%02u:%02u] ",
                 st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    va_list ap;
    va_start(ap, fmt);
    std::vfprintf(f, fmt, ap);
    va_end(ap);
    std::fprintf(f, "\n");
    std::fclose(f);
}

void FormatCommaInt(int value, const char* prefix, const char* suffix, char* out, size_t outSz) {
    if (!out || outSz == 0) return;
    char raw[32];
    int absV = (value < 0) ? -value : value;
    std::snprintf(raw, sizeof(raw), "%d", absV);
    size_t len = std::strlen(raw);

    char formatted[40];
    size_t j = 0;
    for (size_t i = 0; i < len && j + 2 < sizeof(formatted); ++i) {
        if (i > 0 && ((len - i) % 3) == 0) {
            formatted[j++] = ',';
        }
        formatted[j++] = raw[i];
    }
    formatted[j] = '\0';

    std::snprintf(out, outSz, "%s%s%s", prefix ? prefix : "", formatted, suffix ? suffix : "");
}

void RegisterFctCommand() {
    if (g_cmdRegistered) return;
    HMODULE hDin = GetModuleHandleA("dinput8.dll");
    if (!hDin) return;
    using AddCmdFn = void(__cdecl*)(const char*, void(__cdecl*)(void*, const char*), BOOL, BOOL, BOOL);
    auto pAdd = reinterpret_cast<AddCmdFn>(GetProcAddress(hDin, "AddCommand"));
    if (pAdd) {
        pAdd("/fct", &HandleFctCommand, 0, 1, 0);
        g_cmdRegistered = true;
        LogFct("Registered /fct command via dinput8.dll");
    }
}

void UnregisterFctCommand() {
    if (!g_cmdRegistered) return;
    HMODULE hDin = GetModuleHandleA("dinput8.dll");
    if (hDin) {
        using RemCmdFn = BOOL(__cdecl*)(const char*);
        auto pRem = reinterpret_cast<RemCmdFn>(GetProcAddress(hDin, "RemoveCommand"));
        if (pRem) pRem("/fct");
    }
    g_cmdRegistered = false;
}

void PrintChat(const char* msg, DWORD color) {
    if (!msg) return;
    HMODULE hDin = GetModuleHandleA("dinput8.dll");
    if (!hDin) return;
    using WriteChatFn = void(__cdecl*)(const char*, DWORD);
    auto pWrite = reinterpret_cast<WriteChatFn>(GetProcAddress(hDin, "WriteChatColor"));
    if (pWrite) pWrite(msg, color);
}

void OnReportSuccessfulHit(const CombatDamage_Struct* hit) {
    if (!hit) return;
    ++g_diag.hitsReceived;
    const FctConfig& cfg = GetFctConfig();
    if (!cfg.enabled) return;

    EQPlayer* pMe     = GetLocalPlayer();
    EQPlayer* pTarget = GetSpawnByID(hit->target);
    EQPlayer* pSource = GetSpawnByID(hit->source);

    bool isMyPet = (pSource && pMe && pSource->HasMaster != 0 && pSource->MasterID == pMe->SpawnID);
    bool isYou   = (pMe && (pSource == pMe || isMyPet));
    bool isSelf  = (pMe && pTarget == pMe);

    FctCategory cat = FctCategory::Other;
    if (isYou)       cat = FctCategory::You;
    else if (isSelf) cat = FctCategory::Self;

    // 1. Positive damage
    if (hit->damage > 0) {
        if (!CategoryAllowed(cfg, cat, true)) return;
        bool isSpell = (hit->type == 0xE7);
        bool isCrit  = false;
        FctKind kind = FctKind::Melee;

        if (isSelf && !isYou) {
            kind = FctKind::Incoming;
        } else if (isMyPet) {
            kind = FctKind::Pet;
            isCrit = ConsumeRecentCrit(hit->damage, false);
        } else if (isYou) {
            isCrit = ConsumeRecentCrit(hit->damage, false);
            kind = isCrit ? FctKind::Crit : (isSpell ? FctKind::Spell : FctKind::Melee);
        } else {
            kind = isSpell ? FctKind::Spell : FctKind::Melee;
        }

        char buf[48];
        FormatCommaInt(hit->damage, isSelf && !isYou ? "-" : "", isCrit ? "!" : "", buf, sizeof(buf));
        RecordRecentHit(hit->damage, kind);
        SpawnOnTargetOrPlayer(buf, cat, kind, pTarget ? pTarget : pMe, isCrit);
        return;
    }

    // 2. Negative damage with type == 0xE7 => Heal
    if (hit->damage < 0 && hit->type == 0xE7) {
        int healAmt = -hit->damage;
        FctCategory healCat = isSelf ? FctCategory::Self : (isYou ? FctCategory::You : FctCategory::Other);
        if (!CategoryAllowed(cfg, healCat, true)) return;
        bool isCrit = ConsumeRecentCrit(healAmt, true);
        FctKind kind = isCrit ? FctKind::HealCrit : FctKind::Heal;

        char buf[48];
        FormatCommaInt(healAmt, "+", isCrit ? "!" : "", buf, sizeof(buf));
        RecordRecentHit(healAmt, kind);
        SpawnOnTargetOrPlayer(buf, healCat, kind, pTarget ? pTarget : pMe, isCrit);
        return;
    }

    // 3. Melee miss / defensive outcomes (damage <= 0 && type != 0xE7)
    if (hit->damage <= 0 && hit->type != 0xE7) {
        if (!isYou && !isSelf) return;
        if (!CategoryAllowed(cfg, cat, false)) return;

        const char* label = nullptr;
        FctKind kind = FctKind::Miss;
        switch (hit->damage) {
            case -1: label = "MISS";    kind = isSelf ? FctKind::Defense : FctKind::Miss; break;
            case -2: label = "BLOCK";   kind = FctKind::Defense; break;
            case -3: label = "PARRY";   kind = FctKind::Defense; break;
            case -4: label = "RIPOSTE"; kind = FctKind::Defense; break;
            case -5: label = "DODGE";   kind = FctKind::Defense; break;
            case -6: label = "INVULN";  kind = FctKind::Miss;    break;
            case -7: label = "ABSORB";  kind = FctKind::Defense; break;
            default: break;
        }
        if (label) {
            SpawnOnTargetOrPlayer(label, cat, kind, pTarget ? pTarget : pMe, false);
        }
    }
}

bool ParseChatLineForTest(const char* line, ParsedChatEvent& outEv) {
    outEv = ParsedChatEvent{};
    if (!line || !line[0]) return false;

    // 1. Crit announcements (matches both "You score..." and "<Name> scores...")
    if (const char* p = std::strstr(line, "a critical hit!")) {
        int amt = 0;
        if (ParseTrailingParenInt(p, amt)) {
            outEv.valid = true;
            outEv.isCrit = true;
            outEv.amount = amt;
            outEv.category = FctCategory::You;
            outEv.kind = FctKind::Crit;
            return true;
        }
    }
    if (const char* p = std::strstr(line, "a Crippling Blow!")) {
        int amt = 0;
        if (ParseTrailingParenInt(p, amt)) {
            outEv.valid = true;
            outEv.isCrit = true;
            outEv.amount = amt;
            outEv.category = FctCategory::You;
            outEv.kind = FctKind::Crit;
            return true;
        }
    }
    if (const char* p = std::strstr(line, "a Deadly Strike!")) {
        int amt = 0;
        if (ParseTrailingParenInt(p, amt)) {
            outEv.valid = true;
            outEv.isCrit = true;
            outEv.amount = amt;
            outEv.category = FctCategory::You;
            outEv.kind = FctKind::Crit;
            return true;
        }
    }
    if (const char* p = std::strstr(line, "a critical blast!")) {
        int amt = 0;
        if (ParseTrailingParenInt(p, amt)) {
            outEv.valid = true;
            outEv.isCrit = true;
            outEv.amount = amt;
            outEv.category = FctCategory::You;
            outEv.kind = FctKind::Crit;
            return true;
        }
    }
    if (const char* p = std::strstr(line, "an exceptional heal!")) {
        int amt = 0;
        if (ParseTrailingParenInt(p, amt)) {
            outEv.valid = true;
            outEv.isCrit = true;
            outEv.isCritHeal = true;
            outEv.amount = amt;
            outEv.category = FctCategory::You;
            outEv.kind = FctKind::HealCrit;
            return true;
        }
    }

    // 2. Outgoing DoT tick: "<mob> has taken <N> damage from your <spell>."
    if (const char* taken = std::strstr(line, " has taken ")) {
        const char* after = nullptr;
        int amt = 0;
        if (ParseLeadingInt(taken + 11, amt, &after) && StartsWith(after, " damage from your ")) {
            size_t mobLen = static_cast<size_t>(taken - line);
            if (mobLen > 0 && mobLen < sizeof(outEv.targetName)) {
                std::memcpy(outEv.targetName, line, mobLen);
                outEv.targetName[mobLen] = '\0';
                outEv.valid = true;
                outEv.amount = amt;
                outEv.category = FctCategory::You;
                outEv.kind = FctKind::Dot;
                FormatCommaInt(amt, "", "", outEv.displayText, sizeof(outEv.displayText));
                return true;
            }
        }
    }

    // 3. Self / outgoing heals
    if (StartsWithI(line, "You have been healed for ")) {
        int amt = 0;
        if (ParseLeadingInt(line + 25, amt)) {
            outEv.valid = true;
            outEv.amount = amt;
            outEv.category = FctCategory::Self;
            outEv.kind = FctKind::Heal;
            FormatCommaInt(amt, "+", "", outEv.displayText, sizeof(outEv.displayText));
            return true;
        }
    }
    if (StartsWithI(line, "You have healed ")) {
        const char* forPtr = std::strstr(line + 16, " for ");
        int amt = 0;
        if (forPtr && ParseLeadingInt(forPtr + 5, amt)) {
            size_t tgtLen = static_cast<size_t>(forPtr - (line + 16));
            if (tgtLen > 0 && tgtLen < sizeof(outEv.targetName)) {
                std::memcpy(outEv.targetName, line + 16, tgtLen);
                outEv.targetName[tgtLen] = '\0';
            }
            outEv.valid = true;
            outEv.amount = amt;
            outEv.category = FctCategory::You;
            outEv.kind = FctKind::Heal;
            FormatCommaInt(amt, "+", "", outEv.displayText, sizeof(outEv.displayText));
            return true;
        }
    }
    if (const char* hy = std::strstr(line, " healed you for ")) {
        int amt = 0;
        if (ParseLeadingInt(hy + 16, amt)) {
            outEv.valid = true;
            outEv.amount = amt;
            outEv.category = FctCategory::Self;
            outEv.kind = FctKind::Heal;
            FormatCommaInt(amt, "+", "", outEv.displayText, sizeof(outEv.displayText));
            return true;
        }
    }
    if (StartsWithI(line, "The gods have healed you for ")) {
        int amt = 0;
        if (ParseLeadingInt(line + 29, amt)) {
            outEv.valid = true;
            outEv.amount = amt;
            outEv.category = FctCategory::Self;
            outEv.kind = FctKind::Heal;
            FormatCommaInt(amt, "+", "", outEv.displayText, sizeof(outEv.displayText));
            return true;
        }
    }

    // 4. Mana absorb / resists
    if (StartsWithI(line, "Your mana has absorbed ")) {
        int amt = 0;
        if (ParseLeadingInt(line + 23, amt)) {
            outEv.valid = true;
            outEv.amount = amt;
            outEv.category = FctCategory::Self;
            outEv.kind = FctKind::Defense;
            FormatCommaInt(amt, "MANA ", "", outEv.displayText, sizeof(outEv.displayText));
            return true;
        }
    }
    if (StartsWithI(line, "Your target resisted")) {
        outEv.valid = true;
        outEv.category = FctCategory::You;
        outEv.kind = FctKind::Miss;
        std::snprintf(outEv.displayText, sizeof(outEv.displayText), "RESIST");
        return true;
    }
    if (StartsWithI(line, "You resist the ")) {
        outEv.valid = true;
        outEv.category = FctCategory::Self;
        outEv.kind = FctKind::Defense;
        std::snprintf(outEv.displayText, sizeof(outEv.displayText), "RESIST");
        return true;
    }

    // 5. LootText & SellText
    if (StartsWith(line, "--You have looted a ")) {
        const char* itemStart = line + 20;
        if (StartsWith(itemStart, "an ")) itemStart += 3;
        else if (*itemStart == ' ' ) ++itemStart;
        const char* end = std::strstr(itemStart, ".--");
        if (end && end > itemStart) {
            outEv.valid = true;
            outEv.category = FctCategory::Loot;
            outEv.kind = FctKind::Loot;
            size_t len = std::min<size_t>(static_cast<size_t>(end - itemStart), 38);
            std::snprintf(outEv.displayText, sizeof(outEv.displayText), "+%.*s", static_cast<int>(len), itemStart);
            return true;
        }
    }
    if (StartsWith(line, "--You have looted an ")) {
        const char* itemStart = line + 21;
        const char* end = std::strstr(itemStart, ".--");
        if (end && end > itemStart) {
            outEv.valid = true;
            outEv.category = FctCategory::Loot;
            outEv.kind = FctKind::Loot;
            size_t len = std::min<size_t>(static_cast<size_t>(end - itemStart), 38);
            std::snprintf(outEv.displayText, sizeof(outEv.displayText), "+%.*s", static_cast<int>(len), itemStart);
            return true;
        }
    }
    if (StartsWith(line, "You receive ")) {
        const char* rest = line + 12;
        if (std::strstr(rest, "platinum") || std::strstr(rest, "gold") ||
            std::strstr(rest, "silver") || std::strstr(rest, "copper")) {
            bool isSell = (std::strstr(rest, " from ") != nullptr && std::strstr(rest, " for ") != nullptr);
            outEv.valid = true;
            outEv.category = isSell ? FctCategory::Sell : FctCategory::Loot;
            outEv.kind = isSell ? FctKind::Sell : FctKind::Loot;
            // Extract concise coin summary up to " from " or "."
            const char* stop = isSell ? std::strstr(rest, " from ") : std::strchr(rest, '.');
            size_t len = stop ? static_cast<size_t>(stop - rest) : std::strlen(rest);
            len = std::min<size_t>(len, 42);
            std::snprintf(outEv.displayText, sizeof(outEv.displayText), "+%.*s", static_cast<int>(len), rest);
            return true;
        }
    }

    if (StartsWith(line, "[NMS] ")) {
        if (const char* sold = std::strstr(line + 6, " sold for ")) {
            const char* coinStart = sold + 10;
            const char* dot = std::strchr(coinStart, '.');
            size_t len = dot ? static_cast<size_t>(dot - coinStart) : std::strlen(coinStart);
            if (len > 0) {
                len = std::min<size_t>(len, 42);
                outEv.valid = true;
                outEv.category = FctCategory::Sell;
                outEv.kind = FctKind::Sell;
                std::snprintf(outEv.displayText, sizeof(outEv.displayText), "+%.*s", static_cast<int>(len), coinStart);
                return true;
            }
        }
    }

    return false;
}

void OnChatLine(const char* line, int /*color*/) {
    ++g_diag.chatLines;
    const FctConfig& cfg = GetFctConfig();
    if (!cfg.enabled || !line || !line[0]) return;

    ParsedChatEvent ev{};
    if (!ParseChatLineForTest(line, ev) || !ev.valid) return;

    if (ev.isCrit) {
        RecordRecentCrit(ev.amount, ev.isCritHeal);
        return;
    }

    bool isNum = (ev.amount > 0);
    if (!CategoryAllowed(cfg, ev.category, isNum)) return;

    if (ev.amount > 0 && WasRecentlyHandledByPacket(ev.amount, ev.kind)) {
        return;
    }

    EQPlayer* anchor = nullptr;
    if (ev.targetName[0] != '\0') {
        anchor = FindSpawnByName(ev.targetName, true);
    }
    if (!anchor) {
        anchor = (ev.category == FctCategory::You && ev.kind == FctKind::Miss)
                     ? GetTarget()
                     : GetLocalPlayer();
    }
    SpawnOnTargetOrPlayer(ev.displayText, ev.category, ev.kind, anchor, false);
}

void __cdecl HandleFctCommand(void* /*pChar*/, const char* szLine) {
    FctConfig& cfg = GetFctConfig();
    char cmd[64]{};
    char arg1[64]{};
    char arg2[64]{};
    int n = 0;
    if (szLine && szLine[0]) {
        n = std::sscanf(szLine, "%63s %63s %63s", cmd, arg1, arg2);
    }

    if (!g_clientTested) {
        // No hooks are installed; only explain (and allow unloading the idle DLL).
        if (n > 0 && _stricmp(cmd, "unload") == 0) {
            PrintChat("[TriuneFCT3D] Unloading...", 13);
            RequestUnload();
            return;
        }
        char msg[320];
        std::snprintf(msg, sizeof(msg),
                      "[TriuneFCT3D] Version " TRIUNEFCT3D_VERSION " is OFF: Project Triune updated %s and this "
                      "version has not been tested with the new build. Floating combat text stays off until a "
                      "TriuneFCT3D update supports it. (%s)",
                      g_clientChanged[0] ? g_clientChanged : "the client", g_clientSummary);
        PrintChat(msg, 13);
        return;
    }

    if (n <= 0 || _stricmp(cmd, "status") == 0) {
        char verMsg[160];
        std::snprintf(verMsg, sizeof(verMsg), "[TriuneFCT3D] Version " TRIUNEFCT3D_VERSION ", client build tested (%s)",
                      g_clientSummary);
        PrintChat(verMsg, 13);

        char msg[256];
        std::snprintf(msg, sizeof(msg),
                      "[TriuneFCT3D] Enabled=%d Occlude=%d You=%d Self=%d Other=%d Loot=%d Sell=%d Grav=%.2f Vel=%.1f..%.1f Ang=%.0f..%.0f",
                      cfg.enabled ? 1 : 0, cfg.occlude ? 1 : 0,
                      cfg.youHitText, cfg.selfHitText, cfg.otherHitText,
                      cfg.lootText ? 1 : 0, cfg.sellText ? 1 : 0,
                      cfg.gravity, cfg.minVelocity, cfg.maxVelocity, cfg.minAngle, cfg.maxAngle);
        PrintChat(msg, 13);

        char diagMsg[256];
        std::snprintf(diagMsg, sizeof(diagMsg),
                      "[TriuneFCT3D] Diag: frames=%u hits=%u spawned=%u draws=%u atlas=%d gs=%d vp=%ux%u hr=0x%08X",
                      g_diag.renderFrames, g_diag.hitsReceived, g_diag.particlesSpawned,
                      g_diag.drawCalls, g_diag.atlasReady ? 1 : 0, g_diag.lastGameState,
                      g_diag.lastVpW, g_diag.lastVpH, static_cast<unsigned>(g_diag.lastDrawHr));
        PrintChat(diagMsg, 13);
        return;
    }

    if (_stricmp(cmd, "help") == 0) {
        PrintChat("[TriuneFCT3D " TRIUNEFCT3D_VERSION "] /fct status | on|off | occlude on|off | you|self|other 0|1|2 | loot|sell on|off | gravity <f> | velocity <min> <max> | angle <min> <max> | scale <you|self|other> <f> | distance <f> | duration <f> | test | reload | unload", 13);
        return;
    }

    if (_stricmp(cmd, "on") == 0) {
        cfg.enabled = true;
        SaveFctConfig(cfg);
        PrintChat("[TriuneFCT3D] Enabled.", 10);
        return;
    }
    if (_stricmp(cmd, "off") == 0) {
        cfg.enabled = false;
        GetParticlePool().Clear();
        SaveFctConfig(cfg);
        PrintChat("[TriuneFCT3D] Disabled.", 13);
        return;
    }
    if (_stricmp(cmd, "occlude") == 0 && n >= 2) {
        cfg.occlude = (_stricmp(arg1, "on") == 0 || std::atoi(arg1) != 0);
        SaveFctConfig(cfg);
        PrintChat(cfg.occlude ? "[TriuneFCT3D] 3D Z-occlusion ON." : "[TriuneFCT3D] 3D Z-occlusion OFF.", 13);
        return;
    }
    if (_stricmp(cmd, "you") == 0 && n >= 2) {
        cfg.youHitText = std::clamp(std::atoi(arg1), 0, 2);
        SaveFctConfig(cfg);
        PrintChat("[TriuneFCT3D] Updated YouHitText.", 13);
        return;
    }
    if (_stricmp(cmd, "self") == 0 && n >= 2) {
        cfg.selfHitText = std::clamp(std::atoi(arg1), 0, 2);
        SaveFctConfig(cfg);
        PrintChat("[TriuneFCT3D] Updated SelfHitText.", 13);
        return;
    }
    if (_stricmp(cmd, "other") == 0 && n >= 2) {
        cfg.otherHitText = std::clamp(std::atoi(arg1), 0, 2);
        SaveFctConfig(cfg);
        PrintChat("[TriuneFCT3D] Updated OtherHitText.", 13);
        return;
    }
    if (_stricmp(cmd, "loot") == 0 && n >= 2) {
        cfg.lootText = (_stricmp(arg1, "on") == 0 || std::atoi(arg1) != 0);
        SaveFctConfig(cfg);
        PrintChat("[TriuneFCT3D] Updated LootText.", 13);
        return;
    }
    if (_stricmp(cmd, "sell") == 0 && n >= 2) {
        cfg.sellText = (_stricmp(arg1, "on") == 0 || std::atoi(arg1) != 0);
        SaveFctConfig(cfg);
        PrintChat("[TriuneFCT3D] Updated SellText.", 13);
        return;
    }
    if (_stricmp(cmd, "gravity") == 0 && n >= 2) {
        cfg.gravity = std::strtof(arg1, nullptr);
        cfg.Sanitize();
        SaveFctConfig(cfg);
        PrintChat("[TriuneFCT3D] Updated Gravity.", 13);
        return;
    }
    if (_stricmp(cmd, "velocity") == 0 && n >= 3) {
        cfg.minVelocity = std::strtof(arg1, nullptr);
        cfg.maxVelocity = std::strtof(arg2, nullptr);
        cfg.Sanitize();
        SaveFctConfig(cfg);
        PrintChat("[TriuneFCT3D] Updated Velocity.", 13);
        return;
    }
    if (_stricmp(cmd, "angle") == 0 && n >= 3) {
        cfg.minAngle = std::strtof(arg1, nullptr);
        cfg.maxAngle = std::strtof(arg2, nullptr);
        cfg.Sanitize();
        SaveFctConfig(cfg);
        PrintChat("[TriuneFCT3D] Updated Angle.", 13);
        return;
    }
    if (_stricmp(cmd, "scale") == 0 && n >= 3) {
        float sc = std::strtof(arg2, nullptr);
        if (_stricmp(arg1, "you") == 0)        cfg.youFontScale = sc;
        else if (_stricmp(arg1, "self") == 0)  cfg.selfFontScale = sc;
        else if (_stricmp(arg1, "other") == 0) cfg.otherFontScale = sc;
        cfg.Sanitize();
        SaveFctConfig(cfg);
        PrintChat("[TriuneFCT3D] Updated FontScale.", 13);
        return;
    }
    if (_stricmp(cmd, "distance") == 0 && n >= 2) {
        cfg.maxDistance = std::strtof(arg1, nullptr);
        cfg.Sanitize();
        SaveFctConfig(cfg);
        PrintChat("[TriuneFCT3D] Updated MaxDistance.", 13);
        return;
    }
    if (_stricmp(cmd, "duration") == 0 && n >= 2) {
        cfg.duration = std::strtof(arg1, nullptr);
        cfg.Sanitize();
        SaveFctConfig(cfg);
        PrintChat("[TriuneFCT3D] Updated Duration.", 13);
        return;
    }
    if (_stricmp(cmd, "reload") == 0) {
        LoadFctConfig(cfg);
        GetRenderer().InvalidateFont();
        PrintChat("[TriuneFCT3D] Reloaded [FloatingCombat] from eqclient.ini.", 10);
        return;
    }
    if (_stricmp(cmd, "test") == 0) {
        EQPlayer* anchor = GetTarget();
        if (!anchor) anchor = GetLocalPlayer();
        if (anchor) {
            SpawnOnTargetOrPlayer("345",   FctCategory::You,  FctKind::Melee, anchor, false);
            SpawnOnTargetOrPlayer("1,280", FctCategory::You,  FctKind::Spell, anchor, false);
            SpawnOnTargetOrPlayer("210",   FctCategory::You,  FctKind::Dot,   anchor, false);
            SpawnOnTargetOrPlayer("4,950!",FctCategory::You,  FctKind::Crit,  anchor, true);
            SpawnOnTargetOrPlayer("+820",  FctCategory::Self, FctKind::Heal,  GetLocalPlayer() ? GetLocalPlayer() : anchor, false);
            PrintChat("[TriuneFCT3D] Spawned 3D test burst.", 10);
        }
        return;
    }
    if (_stricmp(cmd, "unload") == 0) {
        if (RequestUnload()) {
            PrintChat("[TriuneFCT3D] Unloading...", 13);
        } else {
            // Another module hooked the same code after us; removing our patch or freeing
            // the DLL could crash it. Turn the FCT off for this session instead (not saved).
            cfg.enabled = false;
            GetParticlePool().Clear();
            PrintChat("[TriuneFCT3D] Can't unload safely: another add-on patched the same game code after "
                      "TriuneFCT3D. Turned floating combat text off for this session instead.", 13);
        }
        return;
    }

    PrintChat("[TriuneFCT3D] Unknown subcommand. Type /fct help.", 13);
}

} // namespace TriuneFCT3D
