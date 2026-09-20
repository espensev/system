#include "privileged_shell/LauncherCommon.h"

#include <winsvc.h>

#include <string>
#include <vector>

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

    private:
        HANDLE handle_;
    };

    class UniqueServiceHandle
    {
    public:
        explicit UniqueServiceHandle(SC_HANDLE handle = nullptr)
            : handle_(handle) {}
        ~UniqueServiceHandle()
        {
            if(handle_)
            {
                CloseServiceHandle(handle_);
            }
        }
        UniqueServiceHandle(const UniqueServiceHandle&) = delete;
        UniqueServiceHandle& operator=(const UniqueServiceHandle&) = delete;
        SC_HANDLE get() const { return handle_; }
        explicit operator bool() const { return handle_ != nullptr; }

    private:
        SC_HANDLE handle_;
    };

    bool QueryServiceProcess(
        SC_HANDLE service,
        SERVICE_STATUS_PROCESS& status,
        std::wstring& error)
    {
        DWORD bytesNeeded = 0;
        if(QueryServiceStatusEx(
               service,
               SC_STATUS_PROCESS_INFO,
               reinterpret_cast<BYTE*>(&status),
               sizeof(status),
               &bytesNeeded))
        {
            return true;
        }

        error = L"QueryServiceStatusEx failed with error ";
        error.append(std::to_wstring(GetLastError()));
        error.push_back(L'.');
        return false;
    }

    bool EnsureTrustedInstallerRunning(
        DWORD& processId,
        std::wstring& error)
    {
        processId = 0;
        UniqueServiceHandle manager(
            OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT));
        if(!manager)
        {
            error = L"Opening the Service Control Manager failed with error ";
            error.append(std::to_wstring(GetLastError()));
            error.push_back(L'.');
            return false;
        }

        UniqueServiceHandle service(OpenServiceW(
            manager.get(),
            L"TrustedInstaller",
            SERVICE_QUERY_STATUS | SERVICE_START));
        if(!service)
        {
            error =
                L"Opening the Windows Modules Installer service failed with error ";
            error.append(std::to_wstring(GetLastError()));
            error.push_back(L'.');
            return false;
        }

        SERVICE_STATUS_PROCESS status{};
        if(!QueryServiceProcess(service.get(), status, error))
        {
            return false;
        }

        if(status.dwCurrentState == SERVICE_STOPPED)
        {
            if(!StartServiceW(service.get(), 0, nullptr) &&
               GetLastError() != ERROR_SERVICE_ALREADY_RUNNING)
            {
                error =
                    L"Starting the Windows Modules Installer service failed with error ";
                error.append(std::to_wstring(GetLastError()));
                error.push_back(L'.');
                return false;
            }
        }

        constexpr DWORD timeoutMilliseconds = 15000;
        const ULONGLONG deadline =
            GetTickCount64() + timeoutMilliseconds;
        while(GetTickCount64() < deadline)
        {
            if(!QueryServiceProcess(service.get(), status, error))
            {
                return false;
            }
            if(status.dwCurrentState == SERVICE_RUNNING &&
               status.dwProcessId != 0)
            {
                processId = status.dwProcessId;
                return true;
            }
            if(status.dwCurrentState == SERVICE_STOPPED)
            {
                error =
                    L"The Windows Modules Installer service stopped before its "
                    L"token became available.";
                return false;
            }

            DWORD delay = status.dwWaitHint / 10;
            if(delay < 100)
            {
                delay = 100;
            }
            if(delay > 1000)
            {
                delay = 1000;
            }
            Sleep(delay);
        }

        error =
            L"Timed out waiting for the Windows Modules Installer service.";
        return false;
    }

    bool AcquireTrustedInstallerToken(HANDLE& token, std::wstring& error)
    {
        token = nullptr;
        privileged_shell::EnablePrivilege(SE_DEBUG_NAME);

        DWORD processId = 0;
        if(!EnsureTrustedInstallerRunning(processId, error))
        {
            return false;
        }

        UniqueHandle process(OpenProcess(
            PROCESS_QUERY_LIMITED_INFORMATION,
            FALSE,
            processId));
        if(!process.get())
        {
            error =
                L"Opening the TrustedInstaller process failed with error ";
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
            error =
                L"Opening the TrustedInstaller process token failed with error ";
            error.append(std::to_wstring(GetLastError()));
            error.push_back(L'.');
            return false;
        }

        constexpr wchar_t trustedInstallerAccount[] =
            L"NT SERVICE\\TrustedInstaller";
        DWORD sidSize = 0;
        DWORD domainSize = 0;
        SID_NAME_USE sidType = SidTypeUnknown;
        LookupAccountNameW(
            nullptr,
            trustedInstallerAccount,
            nullptr,
            &sidSize,
            nullptr,
            &domainSize,
            &sidType);
        if(GetLastError() != ERROR_INSUFFICIENT_BUFFER || sidSize == 0)
        {
            error =
                L"Resolving the TrustedInstaller service SID failed with error ";
            error.append(std::to_wstring(GetLastError()));
            error.push_back(L'.');
            return false;
        }

        std::vector<BYTE> sidBuffer(sidSize);
        std::vector<wchar_t> domainBuffer(
            domainSize == 0 ? 1 : static_cast<size_t>(domainSize));
        if(!LookupAccountNameW(
               nullptr,
               trustedInstallerAccount,
               sidBuffer.data(),
               &sidSize,
               domainBuffer.data(),
               &domainSize,
               &sidType))
        {
            error =
                L"Resolving the TrustedInstaller service SID failed with error ";
            error.append(std::to_wstring(GetLastError()));
            error.push_back(L'.');
            return false;
        }

        if(!privileged_shell::TokenContainsSid(
               sourceToken.get(),
               sidBuffer.data()))
        {
            error =
                L"The selected service token does not contain the "
                L"TrustedInstaller service SID.";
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
    const std::vector<std::wstring> arguments =
        GetCommandLineArguments(error);
    if(!error.empty())
    {
        ShowMessage(error, L"TrustedInstallerShell", true);
        return InvalidArguments;
    }

    const bool resolvedLaunch = !arguments.empty() &&
        arguments.front() == L"--resolved-launch";
    LaunchOptions options;
    const ParseResult parseResult =
        resolvedLaunch ? ParseResult::Success : ParseCommandLine(arguments, options, error);
    if(parseResult == ParseResult::Help)
    {
        ShowMessage(
            UsageText(
                L"TrustedInstallerShell.exe",
                L"the Windows Modules Installer service identity"),
            L"TrustedInstallerShell",
            false);
        return Success;
    }
    if(parseResult == ParseResult::Invalid)
    {
        ShowMessage(
            error,
            L"TrustedInstallerShell - Invalid Arguments",
            true);
        return InvalidArguments;
    }

    LaunchPlan plan;
    if(!(resolvedLaunch ? ParseResolvedLaunchPlan(arguments, plan, error)
                        : BuildLaunchPlan(options, plan, error)))
    {
        ShowMessage(
            error,
            L"TrustedInstallerShell - Target Resolution",
            true);
        return TargetResolutionFailed;
    }

    if(!IsElevated())
    {
        ShowMessage(
            L"TrustedInstallerShell requires an elevated administrator context.",
            L"TrustedInstallerShell",
            true);
        return NotElevated;
    }

    HANDLE tokenRaw = nullptr;
    if(!AcquireTrustedInstallerToken(tokenRaw, error))
    {
        ShowMessage(
            error,
            L"TrustedInstallerShell - Token Acquisition",
            true);
        return TokenAcquisitionFailed;
    }
    UniqueHandle token(tokenRaw);

    const int exitCode = LaunchWithToken(token.get(), plan, error);
    if(exitCode == ProcessLaunchFailed)
    {
        ShowMessage(
            error,
            L"TrustedInstallerShell - Process Launch",
            true);
    }
    return exitCode;
}
