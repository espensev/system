// TrustedInstallerShell.cpp
// Launches the portable Windows Terminal when available, otherwise PowerShell 7
// or cmd.exe, as NT SERVICE\TrustedInstaller.
// - Requires admin (manifest: requireAdministrator)
// - No external tools, uses CreateProcessWithTokenW
// - Intended to be signed with SevIQ code-signing cert

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <Shellapi.h>
#include <TlHelp32.h>

#include <string>
#include <vector>

#include "TiShellCommandLine.h"

#pragma comment(lib, "Shell32.lib")

namespace {
constexpr wchar_t kPortableTerminalPath[] =
    L"D:\\Devtools\\terminal-shell-portable\\WindowsTerminal.exe";
}

// RAII handle wrapper for automatic cleanup
class HandleGuard {
    HANDLE h;
public:
    explicit HandleGuard(HANDLE handle = nullptr) : h(handle) {}
    ~HandleGuard() { if (h && h != INVALID_HANDLE_VALUE) CloseHandle(h); }

    HandleGuard(const HandleGuard&) = delete;
    HandleGuard& operator=(const HandleGuard&) = delete;

    HANDLE get() const { return h; }
    HANDLE* ptr() { return &h; }
    void reset(HANDLE handle = nullptr) {
        if (h && h != INVALID_HANDLE_VALUE) CloseHandle(h);
        h = handle;
    }
    HANDLE release() {
        HANDLE temp = h;
        h = nullptr;
        return temp;
    }
};

// SC_HANDLE wrapper
class ServiceHandleGuard {
    SC_HANDLE h;
public:
    explicit ServiceHandleGuard(SC_HANDLE handle = nullptr) : h(handle) {}
    ~ServiceHandleGuard() { if (h) CloseServiceHandle(h); }

    ServiceHandleGuard(const ServiceHandleGuard&) = delete;
    ServiceHandleGuard& operator=(const ServiceHandleGuard&) = delete;

    SC_HANDLE get() const { return h; }
    operator bool() const { return h != nullptr; }
};

static inline BOOL IsRunningAsAdmin() {
    BOOL isAdmin = FALSE;
    PSID adminGroup = nullptr;
    SID_IDENTIFIER_AUTHORITY ntAuthority = SECURITY_NT_AUTHORITY;

    if (AllocateAndInitializeSid(&ntAuthority, 2,
        SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_ADMINS,
        0, 0, 0, 0, 0, 0, &adminGroup)) {
        CheckTokenMembership(nullptr, adminGroup, &isAdmin);
        FreeSid(adminGroup);
    }
    return isAdmin;
}

// Faster: single pass, early exit
static DWORD FindProcessIdByName(const wchar_t* name) {
    HandleGuard snap(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (snap.get() == INVALID_HANDLE_VALUE) return 0;

    PROCESSENTRY32W pe{ sizeof(pe) };

    if (Process32FirstW(snap.get(), &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, name) == 0) {
                return pe.th32ProcessID;
            }
        } while (Process32NextW(snap.get(), &pe));
    }
    return 0;
}

// Inlined and simplified
static inline DWORD GetServiceProcessId(SC_HANDLE svc) {
    SERVICE_STATUS_PROCESS ssp{};
    DWORD bytes = 0;

    return (QueryServiceStatusEx(svc, SC_STATUS_PROCESS_INFO,
        reinterpret_cast<LPBYTE>(&ssp),
        sizeof(ssp), &bytes) &&
        ssp.dwCurrentState == SERVICE_RUNNING) ? ssp.dwProcessId : 0;
}

// Optimized: fewer early returns, cleaner flow
static BOOL EnsureTrustedInstallerRunning(DWORD* outPid) {
    ServiceHandleGuard scm(OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT));
    if (!scm) return FALSE;

    ServiceHandleGuard svc(OpenServiceW(scm.get(), L"TrustedInstaller",
        SERVICE_START | SERVICE_QUERY_STATUS));
    if (!svc) return FALSE;

    DWORD pid = GetServiceProcessId(svc.get());
    if (pid != 0) {
        *outPid = pid;
        return TRUE;
    }

    // Try starting service
    if (!StartServiceW(svc.get(), 0, nullptr)) {
        if (GetLastError() != ERROR_SERVICE_ALREADY_RUNNING) {
            return FALSE;
        }
    }

    // Poll for service start - reduced sleep time for faster response
    for (int i = 0; i < 20; ++i) {
        Sleep(150);  // 150ms instead of 250ms
        pid = GetServiceProcessId(svc.get());
        if (pid != 0) {
            *outPid = pid;
            return TRUE;
        }
    }

    return FALSE;
}

static inline BOOL SetTokenSessionId(HANDLE hToken) {
    DWORD sessionId;
    return ProcessIdToSessionId(GetCurrentProcessId(), &sessionId) &&
        SetTokenInformation(hToken, TokenSessionId, &sessionId, sizeof(sessionId));
}

static BOOL EnableDebugPrivilege() {
    HandleGuard hToken;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY,
        hToken.ptr())) {
        return FALSE;
    }

    TOKEN_PRIVILEGES tp{};
    tp.PrivilegeCount = 1;
    tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;

    if (!LookupPrivilegeValueW(nullptr, SE_DEBUG_NAME, &tp.Privileges[0].Luid)) {
        return FALSE;
    }

    return AdjustTokenPrivileges(hToken.get(), FALSE, &tp, sizeof(tp), nullptr, nullptr) &&
        GetLastError() == ERROR_SUCCESS;
}

// Error display helper to reduce code duplication
static inline void ShowError(const wchar_t* msg, const wchar_t* title = L"TrustedInstallerShell") {
    MessageBoxW(nullptr, msg, title, MB_ICONERROR);
}

static void ShowUsage() {
    MessageBoxW(
        nullptr,
        L"Usage:\n"
        L"  TrustedInstallerShell.exe\n"
        L"  TrustedInstallerShell.exe --wt <absolute-WindowsTerminal.exe>\n"
        L"  TrustedInstallerShell.exe --profile <name-or-guid>\n"
        L"  TrustedInstallerShell.exe --wt <path> --profile <name-or-guid> "
        L"[-- <extra-WT-arguments...>]\n\n"
        L"With no arguments, the launcher prefers the built-in portable Windows "
        L"Terminal path, then PowerShell 7, then cmd.exe.",
        L"TrustedInstallerShell - Usage",
        MB_ICONINFORMATION);
}

static void ShowInvalidArguments(const std::wstring & message) {
    std::wstring fullMessage = message;
    fullMessage.append(L"\n\nUse --help for usage.");
    ShowError(fullMessage.c_str(), L"TrustedInstallerShell - Invalid Arguments");
}

static BOOL GetCommandLineArguments(std::vector<std::wstring> & arguments) {
    int argumentCount = 0;
    LPWSTR* argumentList = CommandLineToArgvW(GetCommandLineW(), &argumentCount);
    if (!argumentList) {
        return FALSE;
    }

    arguments.clear();
    if (argumentCount > 1) {
        arguments.reserve(static_cast<size_t>(argumentCount - 1));
    }
    for (int index = 1; index < argumentCount; ++index) {
        arguments.emplace_back(argumentList[index]);
    }

    LocalFree(argumentList);
    return TRUE;
}

static BOOL FileExists(const wchar_t* path) {
    DWORD attributes = GetFileAttributesW(path);
    return attributes != INVALID_FILE_ATTRIBUTES &&
        (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

static BOOL TryPowerShellPathUnder(const wchar_t* basePath, const wchar_t* relativePath, wchar_t* outPath, size_t outPathCch) {
    if (!basePath || !basePath[0]) {
        return FALSE;
    }

    if (wcscpy_s(outPath, outPathCch, basePath) != 0 ||
        wcscat_s(outPath, outPathCch, relativePath) != 0) {
        return FALSE;
    }

    return FileExists(outPath);
}

static BOOL TryEnvironmentPowerShellPath(
    const wchar_t* environmentName,
    const wchar_t* relativePath,
    wchar_t* outPath,
    size_t outPathCch) {
    wchar_t basePath[MAX_PATH];
    DWORD len = GetEnvironmentVariableW(environmentName, basePath, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) {
        return FALSE;
    }

    return TryPowerShellPathUnder(basePath, relativePath, outPath, outPathCch);
}

static BOOL TryInstalledPowerShellPath(const wchar_t* environmentName, wchar_t* outPath, size_t outPathCch) {
    return TryEnvironmentPowerShellPath(environmentName, L"\\PowerShell\\7\\pwsh.exe", outPath, outPathCch);
}

static BOOL TryPathPowerShell(wchar_t* outPath, size_t outPathCch) {
    DWORD len = SearchPathW(nullptr, L"pwsh.exe", nullptr,
        static_cast<DWORD>(outPathCch), outPath, nullptr);

    if (len == 0 || len >= outPathCch) {
        return FALSE;
    }

    return FileExists(outPath);
}

static BOOL ResolvePowerShellPath(wchar_t* outPath, size_t outPathCch) {
    return TryInstalledPowerShellPath(L"ProgramW6432", outPath, outPathCch) ||
        TryInstalledPowerShellPath(L"ProgramFiles", outPath, outPathCch) ||
        TryInstalledPowerShellPath(L"ProgramFiles(x86)", outPath, outPathCch) ||
        TryEnvironmentPowerShellPath(L"LOCALAPPDATA", L"\\Microsoft\\PowerShell\\7\\pwsh.exe", outPath, outPathCch) ||
        TryPathPowerShell(outPath, outPathCch);
}

static BOOL ResolveCmdPath(wchar_t* outPath, size_t outPathCch) {
    UINT len = GetSystemDirectoryW(outPath, static_cast<UINT>(outPathCch));
    if (len == 0 || len >= outPathCch) {
        return wcscpy_s(outPath, outPathCch, L"C:\\Windows\\System32\\cmd.exe") == 0;
    }

    return wcscat_s(outPath, outPathCch, L"\\cmd.exe") == 0;
}

static BOOL ResolvePortableTerminalPath(wchar_t* outPath, size_t outPathCch) {
    if (!FileExists(kPortableTerminalPath)) {
        return FALSE;
    }

    return wcscpy_s(outPath, outPathCch, kPortableTerminalPath) == 0;
}

static BOOL ResolveShellPath(
    const ti_shell::LaunchOptions & options,
    wchar_t* outPath,
    size_t outPathCch,
    BOOL* outIsWindowsTerminal,
    std::wstring & errorMessage) {
    *outIsWindowsTerminal = FALSE;
    errorMessage.clear();

    if (options.terminalSpecified) {
        if (!FileExists(options.terminalPath.c_str())) {
            errorMessage = L"The --wt executable does not exist: ";
            errorMessage.append(options.terminalPath);
            return FALSE;
        }
        if (wcscpy_s(outPath, outPathCch, options.terminalPath.c_str()) != 0) {
            errorMessage = L"The --wt executable path is too long.";
            return FALSE;
        }

        *outIsWindowsTerminal = TRUE;
        return TRUE;
    }

    if (ResolvePortableTerminalPath(outPath, outPathCch)) {
        *outIsWindowsTerminal = TRUE;
        return TRUE;
    }

    if (!options.profile.empty() || !options.extraArguments.empty()) {
        errorMessage =
            L"Windows Terminal arguments require --wt because the default portable "
            L"WindowsTerminal.exe was not found.";
        return FALSE;
    }

    if (ResolvePowerShellPath(outPath, outPathCch) ||
            ResolveCmdPath(outPath, outPathCch)) {
        return TRUE;
    }

    errorMessage = L"Failed to resolve a shell executable.";
    return FALSE;
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int) {
    std::vector<std::wstring> arguments;
    if (!GetCommandLineArguments(arguments)) {
        ShowError(L"Failed to parse the command line.");
        return ERROR_INVALID_PARAMETER;
    }

    ti_shell::LaunchOptions launchOptions;
    std::wstring argumentError;
    const ti_shell::ParseResult parseResult =
        ti_shell::ParseLaunchOptions(arguments, launchOptions, argumentError);
    if (parseResult == ti_shell::ParseResult::Help) {
        ShowUsage();
        return ERROR_SUCCESS;
    }
    if (parseResult == ti_shell::ParseResult::Invalid) {
        ShowInvalidArguments(argumentError);
        return ERROR_INVALID_PARAMETER;
    }

    wchar_t shellPath[MAX_PATH];
    BOOL isWindowsTerminal = FALSE;
    std::wstring resolutionError;
    if (!ResolveShellPath(
            launchOptions,
            shellPath,
            ARRAYSIZE(shellPath),
            &isWindowsTerminal,
            resolutionError)) {
        ShowError(resolutionError.c_str());
        return ERROR_FILE_NOT_FOUND;
    }

    std::wstring shellCommandLine;
    if (isWindowsTerminal) {
        shellCommandLine =
            ti_shell::BuildTerminalCommandLine(shellPath, launchOptions);
        if (!ti_shell::CommandLineFitsCreateProcessWithToken(shellCommandLine)) {
            ShowInvalidArguments(
                L"The assembled Windows Terminal command line exceeds 1024 characters.");
            return ERROR_INVALID_PARAMETER;
        }
    }

    // Fast admin check
    if (!IsRunningAsAdmin()) {
        ShowError(L"This application requires Administrator privileges.\n\n"
            L"Please run as Administrator.",
            L"TrustedInstallerShell - Access Denied");
        return ERROR_ACCESS_DENIED;
    }

    // Non-critical, skip MessageBox on failure
    EnableDebugPrivilege();

    // Ensure service is running
    DWORD tiPid = 0;
    if (!EnsureTrustedInstallerRunning(&tiPid)) {
        ShowError(L"Failed to start or query TrustedInstaller service.\n\n"
            L"The service may be disabled or unavailable.");
        return 1;
    }

    // Fallback: find by name if PID query failed
    if (tiPid == 0) {
        tiPid = FindProcessIdByName(L"TrustedInstaller.exe");
        if (!tiPid) {
            ShowError(L"TrustedInstaller.exe process not found after service started.\n\n"
                L"The service may be configured to start on-demand only.");
            return 2;
        }
    }

    // Open process and duplicate token
    HandleGuard hProc(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, tiPid));
    if (!hProc.get()) {
        ShowError(L"Failed to open TrustedInstaller process.\nInsufficient privileges.");
        return 3;
    }

    HandleGuard hTok;
    if (!OpenProcessToken(hProc.get(), TOKEN_DUPLICATE | TOKEN_QUERY, hTok.ptr())) {
        ShowError(L"Failed to open process token.");
        return 4;
    }

    HandleGuard hDup;
    if (!DuplicateTokenEx(hTok.get(), MAXIMUM_ALLOWED, nullptr,
        SecurityImpersonation, TokenPrimary, hDup.ptr())) {
        ShowError(L"Failed to duplicate token.");
        return 5;
    }

    // Set session ID (best effort)
    SetTokenSessionId(hDup.get());

    // Launch preferred shell with TrustedInstaller token
    STARTUPINFOW si{ sizeof(si), 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, STARTF_USESHOWWINDOW, SW_SHOW };
    PROCESS_INFORMATION pi{};

    LPWSTR childCommandLine = shellCommandLine.empty()
        ? nullptr
        : shellCommandLine.data();
    if (!CreateProcessWithTokenW(hDup.get(), 0, shellPath, childCommandLine,
        CREATE_NEW_CONSOLE, nullptr, nullptr, &si, &pi)) {
        wchar_t msg[128];
        wsprintfW(msg, L"CreateProcessWithTokenW failed.\nError code: %lu", GetLastError());
        ShowError(msg);
        return 6;
    }

    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return 0;
}
