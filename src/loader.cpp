#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <cstdarg>
#include <cstdio>
#include <cwchar>
#include <cwctype>
#include <set>
#include <string>
#include <vector>
#include "client_build.h"
#include "version.h"

namespace {

std::wstring g_logPath;
bool g_quiet = false; // --quiet: log errors only, no message boxes

void LogLine(const wchar_t* fmt, ...) {
    if (g_logPath.empty()) return;
    FILE* f = _wfopen(g_logPath.c_str(), L"a+, ccs=UTF-8");
    if (!f) return;
    SYSTEMTIME st{};
    GetLocalTime(&st);
    fwprintf(f, L"[%04u-%02u-%02u %02u:%02u:%02u] ",
             st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    va_list ap;
    va_start(ap, fmt);
    vfwprintf(f, fmt, ap);
    va_end(ap);
    fwprintf(f, L"\n");
    fclose(f);
}

// Errors the player must see. The loader has no console (-mwindows), so before
// this existed every failure below went only to loader.log.
enum class UserError { MissingDll, WrongFolder, Elevation, InjectFailed, UntestedClient, Count };
bool g_shown[static_cast<int>(UserError::Count)]{};

void ShowUserError(UserError kind, const wchar_t* fmt, ...) {
    wchar_t text[2048];
    va_list ap;
    va_start(ap, fmt);
    _vsnwprintf(text, sizeof(text) / sizeof(text[0]) - 1, fmt, ap);
    va_end(ap);
    text[sizeof(text) / sizeof(text[0]) - 1] = L'\0';

    int idx = static_cast<int>(kind);
    if (g_shown[idx]) return;
    g_shown[idx] = true;
    LogLine(L"Shown to user: %s", text);
    if (g_quiet) return;
    MessageBoxW(nullptr, text, L"TriuneFCT3D " TRIUNEFCT3D_VERSION_W,
                MB_OK | MB_ICONWARNING | MB_SETFOREGROUND | MB_TOPMOST);
}

std::wstring GetExeDir() {
    wchar_t buf[MAX_PATH]{};
    DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return L".";
    std::wstring s(buf);
    size_t pos = s.find_last_of(L"\\/");
    return (pos == std::wstring::npos) ? L"." : s.substr(0, pos);
}

std::wstring DirOf(const std::wstring& path) {
    size_t pos = path.find_last_of(L"\\/");
    return (pos == std::wstring::npos) ? L"." : path.substr(0, pos);
}

std::wstring NormalizeFullPath(const std::wstring& p) {
    wchar_t full[MAX_PATH]{};
    DWORD n = GetFullPathNameW(p.c_str(), MAX_PATH, full, nullptr);
    return (n > 0 && n < MAX_PATH) ? std::wstring(full) : p;
}

bool EqualsIgnoreCase(const std::wstring& a, const std::wstring& b) {
    return _wcsicmp(a.c_str(), b.c_str()) == 0;
}

bool FileExists(const std::wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

// One loader per install folder (two Triune installs on one PC each get their own).
std::wstring InstallMutexName(const std::wstring& eqExePath) {
    uint32_t h = 2166136261u; // FNV-1a over the lower-cased path
    for (wchar_t c : eqExePath) {
        wchar_t lc = static_cast<wchar_t>(towlower(c));
        h = (h ^ static_cast<uint32_t>(lc & 0xFF)) * 16777619u;
        h = (h ^ static_cast<uint32_t>((lc >> 8) & 0xFF)) * 16777619u;
    }
    wchar_t name[64];
    _snwprintf(name, 63, L"Local\\TriuneFCT3D_Loader_%08X", h);
    name[63] = L'\0';
    return name;
}

// 1 = elevated, 0 = not elevated, -1 = unknown
int ProcessElevation(HANDLE hProc) {
    HANDLE tok = nullptr;
    if (!OpenProcessToken(hProc, TOKEN_QUERY, &tok)) return -1;
    TOKEN_ELEVATION te{};
    DWORD sz = 0;
    BOOL ok = GetTokenInformation(tok, TokenElevation, &te, sizeof(te), &sz);
    CloseHandle(tok);
    return ok ? (te.TokenIsElevated ? 1 : 0) : -1;
}

int TargetElevation(DWORD pid) {
    HANDLE hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hp) return -1;
    int e = ProcessElevation(hp);
    CloseHandle(hp);
    return e;
}

struct ModuleStatus {
    bool  hasGfx    = false;
    bool  hasDinput = false;
    bool  hasFct    = false;
    bool  ok        = false;
    DWORD error     = 0; // GetLastError() when the snapshot failed
    std::wstring gfxPath;
    std::wstring dinputPath;
};

ModuleStatus CheckTargetModules(DWORD pid) {
    ModuleStatus st{};
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    if (snap == INVALID_HANDLE_VALUE) {
        st.error = GetLastError();
        return st;
    }
    MODULEENTRY32W me{};
    me.dwSize = sizeof(me);
    if (Module32FirstW(snap, &me)) {
        st.ok = true;
        do {
            if (_wcsicmp(me.szModule, L"EQGraphicsDX9.dll") == 0) {
                st.hasGfx = true;
                st.gfxPath = me.szExePath;
            } else if (_wcsicmp(me.szModule, L"dinput8.dll") == 0) {
                st.hasDinput = true;
                st.dinputPath = me.szExePath;
            } else if (_wcsicmp(me.szModule, L"TriuneFCT3D.dll") == 0) {
                st.hasFct = true;
            }
        } while (Module32NextW(snap, &me));
    } else {
        st.error = GetLastError();
    }
    CloseHandle(snap);
    return st;
}

struct InjectResult {
    bool           ok    = false;
    const wchar_t* stage = L"";
    DWORD          error = 0;
};

InjectResult InjectDll(DWORD pid, const std::wstring& dllPath) {
    InjectResult r{};
    HANDLE hProc = OpenProcess(
        PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION |
        PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ,
        FALSE, pid);
    if (!hProc) {
        r.stage = L"OpenProcess";
        r.error = GetLastError();
        LogLine(L"OpenProcess(pid=%lu) failed: err=%lu", pid, r.error);
        return r;
    }

    size_t byteLen = (dllPath.size() + 1) * sizeof(wchar_t);
    void* remoteBuf = VirtualAllocEx(hProc, nullptr, byteLen, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!remoteBuf) {
        r.stage = L"VirtualAllocEx";
        r.error = GetLastError();
        LogLine(L"VirtualAllocEx(pid=%lu) failed: err=%lu", pid, r.error);
        CloseHandle(hProc);
        return r;
    }

    SIZE_T written = 0;
    if (!WriteProcessMemory(hProc, remoteBuf, dllPath.c_str(), byteLen, &written) || written != byteLen) {
        r.stage = L"WriteProcessMemory";
        r.error = GetLastError();
        LogLine(L"WriteProcessMemory(pid=%lu) failed: err=%lu", pid, r.error);
        VirtualFreeEx(hProc, remoteBuf, 0, MEM_RELEASE);
        CloseHandle(hProc);
        return r;
    }

    HMODULE hK32 = GetModuleHandleW(L"kernel32.dll");
    auto pLoadLibraryW = reinterpret_cast<LPTHREAD_START_ROUTINE>(GetProcAddress(hK32, "LoadLibraryW"));
    if (!pLoadLibraryW) {
        r.stage = L"GetProcAddress(LoadLibraryW)";
        r.error = GetLastError();
        LogLine(L"GetProcAddress(LoadLibraryW) failed");
        VirtualFreeEx(hProc, remoteBuf, 0, MEM_RELEASE);
        CloseHandle(hProc);
        return r;
    }

    HANDLE hThread = CreateRemoteThread(hProc, nullptr, 0, pLoadLibraryW, remoteBuf, 0, nullptr);
    if (!hThread) {
        r.stage = L"CreateRemoteThread";
        r.error = GetLastError();
        LogLine(L"CreateRemoteThread(pid=%lu) failed: err=%lu", pid, r.error);
        VirtualFreeEx(hProc, remoteBuf, 0, MEM_RELEASE);
        CloseHandle(hProc);
        return r;
    }

    DWORD waitRc = WaitForSingleObject(hThread, 15000);
    DWORD exitCode = 0;
    if (waitRc == WAIT_OBJECT_0) {
        GetExitCodeThread(hThread, &exitCode);
    }

    CloseHandle(hThread);
    // Only free the path buffer once the remote LoadLibraryW has finished with it.
    if (waitRc == WAIT_OBJECT_0) VirtualFreeEx(hProc, remoteBuf, 0, MEM_RELEASE);
    CloseHandle(hProc);

    if (waitRc == WAIT_OBJECT_0 && exitCode != 0) {
        LogLine(L"Injected TriuneFCT3D.dll into eqgame.exe (pid=%lu, hModule=0x%08lX)", pid, exitCode);
        r.ok = true;
        return r;
    }
    r.stage = (waitRc == WAIT_OBJECT_0) ? L"LoadLibraryW in game process" : L"waiting for LoadLibraryW";
    r.error = waitRc;
    LogLine(L"LoadLibraryW remote call failed in pid=%lu (wait=%lu, exit=0x%08lX)", pid, waitRc, exitCode);
    return r;
}

void ReportAccessDenied(DWORD pid, const wchar_t* stage) {
    int target = TargetElevation(pid);
    int self = ProcessElevation(GetCurrentProcess());
    LogLine(L"Access denied at %s (pid=%lu, gameElevated=%d, loaderElevated=%d)", stage, pid, target, self);
    if (target == 1 && self != 1) {
        ShowUserError(UserError::Elevation,
                      L"TriuneFCT3D could not attach to EverQuest because the game is running as "
                      L"administrator and this launcher is not (Windows error 5).\n\n"
                      L"Run the game and Play_Triune_FCT.bat at the same privilege level: both normally "
                      L"(recommended), or both as administrator.\n\n"
                      L"The game itself is not affected; it just runs without floating combat text.");
    } else {
        ShowUserError(UserError::Elevation,
                      L"TriuneFCT3D could not attach to EverQuest: Windows denied access (error 5 at %s).\n\n"
                      L"This usually means the game runs as administrator and the launcher does not. Run the game "
                      L"and Play_Triune_FCT.bat at the same privilege level (both normally is recommended).\n\n"
                      L"If they already match, antivirus software may be blocking it. Details are in:\n%s\n\n"
                      L"The game itself is not affected; it just runs without floating combat text.",
                      stage, g_logPath.c_str());
    }
}

// Returns true when the running client files are a build this release was tested on.
bool CheckClientBuild(DWORD pid, const std::wstring& eqExePath, const ModuleStatus& ms) {
    std::wstring gfx = ms.gfxPath.empty() ? DirOf(eqExePath) + L"\\EQGraphicsDX9.dll" : ms.gfxPath;
    TriuneFCT3D::ClientCheck chk = TriuneFCT3D::CheckClientFiles(
        eqExePath.c_str(), gfx.c_str(), ms.dinputPath.empty() ? nullptr : ms.dinputPath.c_str());
    LogLine(L"Client (pid=%lu): eqgame.exe sha256=%hs ts=0x%08lX [%ls]", pid,
            chk.eqgame.found ? chk.eqgame.sha256 : "unreadable", chk.eqgame.timeDateStamp,
            chk.eqgameTested ? L"tested" : L"NOT TESTED");
    LogLine(L"Client (pid=%lu): EQGraphicsDX9.dll sha256=%hs ts=0x%08lX [%ls]", pid,
            chk.gfx.found ? chk.gfx.sha256 : "unreadable", chk.gfx.timeDateStamp,
            chk.gfxTested ? L"tested" : L"NOT TESTED");
    LogLine(L"Client (pid=%lu): dinput8.dll sha256=%hs ts=0x%08lX [logged only]", pid,
            chk.dinput.found ? chk.dinput.sha256 : "unreadable", chk.dinput.timeDateStamp);
    if (chk.Ok()) return true;

    LogLine(L"Not injecting into pid=%lu: untested client build (%hs changed)", pid, chk.ChangedFiles());
    ShowUserError(UserError::UntestedClient,
                  L"TriuneFCT3D %ls was not loaded: Project Triune has updated %hs, and this version of "
                  L"TriuneFCT3D has not been tested with the new build.\n\n"
                  L"Floating combat text stays off until a TriuneFCT3D update supports this client. "
                  L"The game itself is not affected.",
                  TRIUNEFCT3D_VERSION_W, chk.ChangedFiles());
    return false;
}

void EnumMatchingProcesses(const std::wstring& expectedEqExe,
                           std::vector<DWORD>& outEqPids,
                           bool& outPatcherRunning) {
    outEqPids.clear();
    outPatcherRunning = false;

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return;

    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, L"nmspatcher.exe") == 0) {
                outPatcherRunning = true;
            } else if (_wcsicmp(pe.szExeFile, L"eqgame.exe") == 0) {
                HANDLE hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
                if (hp) {
                    wchar_t imgPath[MAX_PATH]{};
                    DWORD sz = MAX_PATH;
                    if (QueryFullProcessImageNameW(hp, 0, imgPath, &sz)) {
                        if (EqualsIgnoreCase(NormalizeFullPath(imgPath), expectedEqExe)) {
                            outEqPids.push_back(pe.th32ProcessID);
                        }
                    }
                    CloseHandle(hp);
                }
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
}

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    bool autoExit   = false;
    bool injectOnce = false;

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv) {
        for (int i = 1; i < argc; ++i) {
            if (_wcsicmp(argv[i], L"--auto-exit") == 0)   autoExit = true;
            if (_wcsicmp(argv[i], L"--inject-once") == 0) injectOnce = true;
            if (_wcsicmp(argv[i], L"--quiet") == 0)       g_quiet = true;
        }
        LocalFree(argv);
    }

    std::wstring loaderDir = GetExeDir();
    g_logPath = loaderDir + L"\\loader.log";
    std::wstring dllPath = NormalizeFullPath(loaderDir + L"\\TriuneFCT3D.dll");
    std::wstring eqExePath = NormalizeFullPath(loaderDir + L"\\..\\..\\eqgame.exe");
    std::wstring patcherPath = NormalizeFullPath(loaderDir + L"\\..\\..\\nmspatcher.exe");

    if (!FileExists(dllPath)) {
        LogLine(L"ERROR: Missing DLL at %s", dllPath.c_str());
        ShowUserError(UserError::MissingDll,
                      L"TriuneFCT3D.dll was not found next to the launcher:\n%s\n\n"
                      L"Extract the TriuneFCT3D zip into your Project Triune folder again. If the file "
                      L"disappears again, your antivirus may have quarantined it (see README.txt).",
                      dllPath.c_str());
        return 1;
    }

    // A brand-new install may not have eqgame.exe until the patcher runs, so the
    // folder is only "wrong" when neither the game nor the patcher is there.
    if (!FileExists(eqExePath) && !FileExists(patcherPath)) {
        LogLine(L"ERROR: eqgame.exe / nmspatcher.exe not found at %s", eqExePath.c_str());
        ShowUserError(UserError::WrongFolder,
                      L"TriuneFCT3D is not inside your Project Triune folder.\n\n"
                      L"The launcher must be at:\n<your Triune folder>\\extra\\TriuneFCT3D\\TriuneFCT3DLoader.exe\n\n"
                      L"but no eqgame.exe was found at:\n%s\n\n"
                      L"Extract the zip into the folder that contains eqgame.exe, then start the game with "
                      L"Play_Triune_FCT.bat from that folder.",
                      eqExePath.c_str());
        return 1;
    }

    HANDLE hMutex = nullptr;
    if (!injectOnce) {
        std::wstring mutexName = InstallMutexName(eqExePath);
        hMutex = CreateMutexW(nullptr, TRUE, mutexName.c_str());
        if (GetLastError() == ERROR_ALREADY_EXISTS) {
            if (hMutex) CloseHandle(hMutex);
            return 0;
        }
    }

    LogLine(L"TriuneFCT3DLoader " TRIUNEFCT3D_VERSION_W " started (autoExit=%d, injectOnce=%d, target=%s)",
            autoExit ? 1 : 0, injectOnce ? 1 : 0, eqExePath.c_str());

    std::set<DWORD> injectedPids;
    std::set<DWORD> failedPids;
    bool everSawEq = false;
    ULONGLONG startTick = GetTickCount64();
    ULONGLONG lastPatcherTick = startTick;

    for (;;) {
        std::vector<DWORD> eqPids;
        bool patcherRunning = false;
        EnumMatchingProcesses(eqExePath, eqPids, patcherRunning);

        if (patcherRunning) lastPatcherTick = GetTickCount64();
        if (!eqPids.empty()) everSawEq = true;

        std::set<DWORD> liveSet(eqPids.begin(), eqPids.end());
        for (auto it = injectedPids.begin(); it != injectedPids.end();) {
            if (liveSet.find(*it) == liveSet.end()) it = injectedPids.erase(it);
            else ++it;
        }
        for (auto it = failedPids.begin(); it != failedPids.end();) {
            if (liveSet.find(*it) == liveSet.end()) it = failedPids.erase(it);
            else ++it;
        }

        for (DWORD pid : eqPids) {
            if (injectedPids.count(pid) || failedPids.count(pid)) continue;
            ModuleStatus ms = CheckTargetModules(pid);
            if (!ms.ok) {
                if (ms.error == ERROR_ACCESS_DENIED) {
                    ReportAccessDenied(pid, L"reading the game's module list");
                    failedPids.insert(pid);
                }
                continue; // other errors (e.g. ERROR_PARTIAL_COPY while starting up) are transient
            }
            if (ms.hasFct) {
                LogLine(L"eqgame.exe (pid=%lu) already has TriuneFCT3D.dll loaded", pid);
                injectedPids.insert(pid);
                continue;
            }
            if (ms.hasGfx && ms.hasDinput) {
                if (!CheckClientBuild(pid, eqExePath, ms)) {
                    failedPids.insert(pid);
                    continue;
                }
                InjectResult r = InjectDll(pid, dllPath);
                if (r.ok) {
                    injectedPids.insert(pid);
                } else {
                    failedPids.insert(pid);
                    if (r.error == ERROR_ACCESS_DENIED) {
                        ReportAccessDenied(pid, r.stage);
                    } else {
                        ShowUserError(UserError::InjectFailed,
                                      L"TriuneFCT3D could not be loaded into EverQuest (step: %s, code %lu).\n\n"
                                      L"Antivirus software sometimes blocks this. Details are in:\n%s\n\n"
                                      L"The game itself is not affected; it just runs without floating combat text.",
                                      r.stage, r.error, g_logPath.c_str());
                    }
                }
            }
        }

        if (injectOnce) {
            LogLine(L"--inject-once complete (seenEq=%zu, injected=%zu)", eqPids.size(), injectedPids.size());
            break;
        }

        if (autoExit) {
            ULONGLONG now = GetTickCount64();
            if (everSawEq && eqPids.empty() && !patcherRunning) {
                LogLine(L"All eqgame.exe instances closed; auto-exiting cleanly.");
                break;
            }
            if (!everSawEq && !patcherRunning && (now - lastPatcherTick) > 600000ULL) {
                LogLine(L"No eqgame.exe launched within 10 minutes after patcher closed; exiting.");
                break;
            }
        }

        Sleep(500);
    }

    if (hMutex) CloseHandle(hMutex);
    return 0;
}
