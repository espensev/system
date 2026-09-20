#include "privileged_shell/LauncherCommon.h"

#include <TlHelp32.h>
#include <WtsApi32.h>

#include <string>
#include <vector>

#pragma comment(lib, "Wtsapi32.lib")

namespace
{
    class UniqueHandle
    {
    public:
        explicit UniqueHandle(HANDLE handle = nullptr) : handle_(handle) {}
        ~UniqueHandle()
        {
            if(handle_ && handle_ != INVALID_HANDLE_VALUE)
            {
                CloseHandle(handle_);
            }
        }
        UniqueHandle(const UniqueHandle&) = delete;
        UniqueHandle& operator=(const UniqueHandle&) = delete;
        HANDLE get() const { return handle_; }
        HANDLE* put() { return &handle_; }
        HANDLE release()
        {
            const HANDLE result = handle_;
            handle_ = nullptr;
            return result;
        }

    private:
        HANDLE handle_;
    };

    DWORD ResolveInteractiveSessionId()
    {
        const DWORD activeConsoleSession = WTSGetActiveConsoleSessionId();
        if(activeConsoleSession != 0xFFFFFFFF)
        {
            return activeConsoleSession;
        }

        DWORD currentSession = 0xFFFFFFFF;
        if(ProcessIdToSessionId(GetCurrentProcessId(), &currentSession))
        {
            return currentSession;
        }
        return 0xFFFFFFFF;
    }

    DWORD FindSystemDonorProcess(const DWORD sessionId)
    {
        UniqueHandle snapshot(
            CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
        if(snapshot.get() == INVALID_HANDLE_VALUE)
        {
            return 0;
        }

        PROCESSENTRY32W entry{};
        entry.dwSize = sizeof(entry);
        if(!Process32FirstW(snapshot.get(), &entry))
        {
            return 0;
        }

        do
        {
            if(_wcsicmp(entry.szExeFile, L"winlogon.exe") != 0)
            {
                continue;
            }

            DWORD processSession = 0xFFFFFFFF;
            if(ProcessIdToSessionId(entry.th32ProcessID, &processSession) &&
               processSession == sessionId)
            {
                return entry.th32ProcessID;
            }
        } while(Process32NextW(snapshot.get(), &entry));

        return 0;
    }

    bool AcquireSystemToken(HANDLE& token, std::wstring& error)
    {
        token = nullptr;
        privileged_shell::EnablePrivilege(SE_DEBUG_NAME);

        const DWORD sessionId = ResolveInteractiveSessionId();
        if(sessionId == 0xFFFFFFFF)
        {
            error = L"An interactive session could not be resolved.";
            return false;
        }

        const DWORD processId = FindSystemDonorProcess(sessionId);
        if(processId == 0)
        {
            error =
                L"No winlogon.exe token donor was found in the interactive session.";
            return false;
        }

        UniqueHandle process(OpenProcess(
            PROCESS_QUERY_LIMITED_INFORMATION,
            FALSE,
            processId));
        if(!process.get())
        {
            error = L"Opening the LocalSystem token donor failed with error ";
            error.append(std::to_wstring(GetLastError()));
            error.push_back(L'.');
            return false;
        }

        UniqueHandle sourceToken;
        if(!OpenProcessToken(
               process.get(),
               TOKEN_QUERY | TOKEN_DUPLICATE,
               sourceToken.put()))
        {
            error = L"Opening the LocalSystem process token failed with error ";
            error.append(std::to_wstring(GetLastError()));
            error.push_back(L'.');
            return false;
        }

        BYTE systemSidBuffer[SECURITY_MAX_SID_SIZE]{};
        DWORD systemSidSize = sizeof(systemSidBuffer);
        if(!CreateWellKnownSid(
               WinLocalSystemSid,
               nullptr,
               systemSidBuffer,
               &systemSidSize) ||
           !privileged_shell::TokenHasUserSid(
               sourceToken.get(),
               systemSidBuffer))
        {
            error =
                L"The selected donor token is not NT AUTHORITY\\SYSTEM.";
            return false;
        }

        return privileged_shell::DuplicatePrimaryToken(
            sourceToken.get(),
            token,
            error);
    }
}

int wmain()
{
    using namespace privileged_shell;

    AttachToParentConsole();
    std::wstring error;
    std::vector<std::wstring> arguments =
        GetCommandLineArguments(error);
    if(!error.empty())
    {
        ShowMessage(error, L"SystemShell", true);
        return InvalidArguments;
    }

    const bool trustedInstaller = !arguments.empty() &&
        arguments.front() == L"--trusted-installer";
    if(trustedInstaller)
    {
        arguments.erase(arguments.begin());
    }

    LaunchOptions options;
    const ParseResult parseResult =
        ParseCommandLine(arguments, options, error);
    if(parseResult == ParseResult::Help)
    {
        ShowMessage(
            UsageText(
                trustedInstaller ? L"ti" : L"SystemShell.exe",
                trustedInstaller ? L"the Windows Modules Installer service identity"
                                 : L"NT AUTHORITY\\SYSTEM"),
            L"SystemShell",
            false);
        return Success;
    }
    if(parseResult == ParseResult::Invalid)
    {
        ShowMessage(error, L"SystemShell - Invalid Arguments", true);
        return InvalidArguments;
    }

    LaunchPlan plan;
    if(!BuildLaunchPlan(options, plan, error))
    {
        ShowMessage(error, L"SystemShell - Target Resolution", true);
        return TargetResolutionFailed;
    }

    if(trustedInstaller)
    {
        LaunchPlan relayPlan;
        if(!BuildTrustedInstallerRelayPlan(plan, relayPlan, error))
        {
            ShowMessage(error, L"SystemShell - TrustedInstaller Resolution", true);
            return TargetResolutionFailed;
        }
        plan = std::move(relayPlan);
    }

    if(!IsElevated())
    {
        ShowMessage(
            L"SystemShell requires an elevated administrator context.",
            L"SystemShell",
            true);
        return NotElevated;
    }

    HANDLE tokenRaw = nullptr;
    if(!AcquireSystemToken(tokenRaw, error))
    {
        ShowMessage(error, L"SystemShell - Token Acquisition", true);
        return TokenAcquisitionFailed;
    }
    UniqueHandle token(tokenRaw);

    const int exitCode = LaunchWithToken(token.get(), plan, error);
    if(exitCode == ProcessLaunchFailed)
    {
        ShowMessage(error, L"SystemShell - Process Launch", true);
    }
    return exitCode;
}
