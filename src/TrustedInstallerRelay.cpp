#include "privileged_shell/LauncherCommon.h"

#include <Shellapi.h>
#include <filesystem>

namespace privileged_shell
{
    namespace
    {
        bool IsAbsoluteExistingPath(const std::wstring& path, const bool directory)
        {
            if(path.empty() || path.find(L'\0') != std::wstring::npos ||
               !std::filesystem::path(path).is_absolute())
            {
                return false;
            }
            const DWORD attributes = GetFileAttributesW(path.c_str());
            return attributes != INVALID_FILE_ATTRIBUTES &&
                ((attributes & FILE_ATTRIBUTE_DIRECTORY) != 0) == directory;
        }

        bool ValidateResolvedPlan(const LaunchPlan& plan, std::wstring& error)
        {
            if(!IsAbsoluteExistingPath(plan.executablePath, false) ||
               (plan.workingDirectory &&
                !IsAbsoluteExistingPath(*plan.workingDirectory, true)))
            {
                error = L"The resolved launch requires existing absolute executable and directory paths.";
                return false;
            }
            if(plan.commandLine.empty() ||
               plan.commandLine.find(L'\0') != std::wstring::npos ||
               !CommandLineFitsCreateProcessWithToken(plan.commandLine))
            {
                error = L"The resolved command line is empty or exceeds the 1024-character limit.";
                return false;
            }

            int count = 0;
            LPWSTR* parsed = CommandLineToArgvW(plan.commandLine.c_str(), &count);
            const bool matches = parsed && count > 0 &&
                _wcsicmp(parsed[0], plan.executablePath.c_str()) == 0;
            if(parsed)
            {
                LocalFree(parsed);
            }
            if(!matches)
            {
                error = L"The resolved command line does not name its executable.";
                return false;
            }
            return true;
        }
    }

    bool BuildTrustedInstallerRelayPlan(
        const LaunchPlan& targetPlan,
        LaunchPlan& relayPlan,
        std::wstring& error)
    {
        relayPlan = LaunchPlan{};
        error.clear();
        if(!ValidateResolvedPlan(targetPlan, error))
        {
            return false;
        }

        std::vector<wchar_t> modulePath(32768);
        const DWORD length = GetModuleFileNameW(
            nullptr, modulePath.data(), static_cast<DWORD>(modulePath.size()));
        if(length == 0 || length >= modulePath.size())
        {
            error = L"The TrustedInstaller launcher directory could not be resolved.";
            return false;
        }
        relayPlan.executablePath =
            (std::filesystem::path(std::wstring(modulePath.data(), length)).parent_path() /
             L"TrustedInstallerShell.exe").wstring();
        if(!IsAbsoluteExistingPath(relayPlan.executablePath, false))
        {
            error = L"TrustedInstallerShell.exe was not found beside SystemShell.exe.";
            return false;
        }

        relayPlan.commandLine = QuoteCommandLineArgument(relayPlan.executablePath);
        for(const std::wstring& argument : std::vector<std::wstring>{
                L"--resolved-launch", targetPlan.executablePath, targetPlan.commandLine,
                targetPlan.workingDirectory.value_or(L""), targetPlan.wait ? L"1" : L"0"})
        {
            relayPlan.commandLine.push_back(L' ');
            relayPlan.commandLine.append(QuoteCommandLineArgument(argument));
        }
        if(!CommandLineFitsCreateProcessWithToken(relayPlan.commandLine))
        {
            error = L"The TrustedInstaller relay command line exceeds the 1024-character limit.";
            return false;
        }
        relayPlan.workingDirectory = targetPlan.workingDirectory;
        // Always collect TI startup errors; the final child retains caller wait policy.
        relayPlan.wait = true;
        return true;
    }

    bool ParseResolvedLaunchPlan(
        const std::vector<std::wstring>& arguments,
        LaunchPlan& plan,
        std::wstring& error)
    {
        plan = LaunchPlan{};
        error.clear();
        if(arguments.size() != 5 || arguments[0] != L"--resolved-launch" ||
           (arguments[4] != L"0" && arguments[4] != L"1"))
        {
            error = L"Invalid resolved launch request.";
            return false;
        }
        LaunchPlan resolved;
        resolved.executablePath = arguments[1];
        resolved.commandLine = arguments[2];
        if(!arguments[3].empty())
        {
            resolved.workingDirectory = arguments[3];
        }
        resolved.wait = arguments[4] == L"1";
        if(!ValidateResolvedPlan(resolved, error))
        {
            return false;
        }
        plan = std::move(resolved);
        return true;
    }
}
