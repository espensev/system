#pragma once

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

#include <optional>
#include <string>
#include <vector>

namespace privileged_shell
{
    constexpr size_t kCreateProcessWithTokenCommandLineLimit = 1024;

    enum class TargetKind
    {
        DefaultCommand,
        CommandPrompt,
        PowerShell,
        PowerShellCore,
        Terminal,
        Explicit
    };

    enum class ParseResult
    {
        Success,
        Help,
        Invalid
    };

    struct LaunchOptions
    {
        bool wait = false;
        std::optional<std::wstring> workingDirectory;
        TargetKind targetKind = TargetKind::DefaultCommand;
        std::wstring target;
        std::vector<std::wstring> targetArguments;
    };

    struct LaunchPlan
    {
        std::wstring executablePath;
        std::wstring commandLine;
        std::optional<std::wstring> workingDirectory;
        bool wait = false;
    };

    enum ExitCode
    {
        Success = 0,
        InvalidArguments = 2,
        NotElevated = 3,
        TokenAcquisitionFailed = 4,
        TargetResolutionFailed = 5,
        ProcessLaunchFailed = 6
    };

    ParseResult ParseCommandLine(
        const std::vector<std::wstring>& arguments,
        LaunchOptions& options,
        std::wstring& error);

    bool BuildLaunchPlan(
        const LaunchOptions& options,
        LaunchPlan& plan,
        std::wstring& error);

    // The TI hop carries a caller-resolved plan without reinterpreting its
    // command line or searching the privileged environment's PATH.
    bool BuildTrustedInstallerRelayPlan(
        const LaunchPlan& targetPlan,
        LaunchPlan& relayPlan,
        std::wstring& error);

    bool ParseResolvedLaunchPlan(
        const std::vector<std::wstring>& arguments,
        LaunchPlan& plan,
        std::wstring& error);

    std::wstring QuoteCommandLineArgument(const std::wstring& argument);

    bool CommandLineFitsCreateProcessWithToken(const std::wstring& commandLine);

    bool IsElevated();

    bool EnablePrivilege(const wchar_t* privilegeName);

    bool TokenHasUserSid(HANDLE token, PSID expectedSid);

    bool TokenContainsSid(HANDLE token, PSID expectedSid);

    bool DuplicatePrimaryToken(
        HANDLE sourceToken,
        HANDLE& duplicatedToken,
        std::wstring& error);

    int LaunchWithToken(
        HANDLE primaryToken,
        const LaunchPlan& plan,
        std::wstring& error);

    void AttachToParentConsole();

    void ShowMessage(
        const std::wstring& message,
        const std::wstring& title,
        bool error);

    std::vector<std::wstring> GetCommandLineArguments(std::wstring& error);

    std::wstring UsageText(const wchar_t* programName, const wchar_t* identity);
}
