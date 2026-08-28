#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <Shellapi.h>

#include <iostream>
#include <string>
#include <vector>

#include "TiShellCommandLine.h"

namespace
{
    int failures = 0;

    void Check(const bool condition, const wchar_t* description)
    {
        if(condition)
        {
            return;
        }

        ++failures;
        std::wcerr << L"FAIL: " << description << L'\n';
    }

    std::vector<std::wstring> ParseWindowsCommandLine(const std::wstring & commandLine)
    {
        int argumentCount = 0;
        LPWSTR* argumentList = CommandLineToArgvW(commandLine.c_str(), &argumentCount);
        if(!argumentList)
        {
            return {};
        }

        std::vector<std::wstring> arguments;
        arguments.reserve(static_cast<size_t>(argumentCount));
        for(int index = 0; index < argumentCount; ++index)
        {
            arguments.emplace_back(argumentList[index]);
        }
        LocalFree(argumentList);
        return arguments;
    }

    void CheckRoundTrip(
        const std::wstring & terminalPath,
        const ti_shell::LaunchOptions & options,
        const std::vector<std::wstring> & expected)
    {
        const std::wstring commandLine =
            ti_shell::BuildTerminalCommandLine(terminalPath, options);
        Check(ParseWindowsCommandLine(commandLine) == expected,
              L"command line must round-trip through CommandLineToArgvW");
    }
}

int wmain()
{
    using ti_shell::LaunchOptions;
    using ti_shell::ParseLaunchOptions;
    using ti_shell::ParseResult;

    LaunchOptions options;
    std::wstring error;
    Check(ParseLaunchOptions(
              {L"--wt", L"D:\\Portable Tools\\WindowsTerminal.exe",
               L"--profile", L"PS7TT", L"--", L"new-tab", L"", L"a\\", L"b\"c"},
              options,
              error) == ParseResult::Success,
          L"valid WT/profile/pass-through options must parse");
    Check(options.terminalSpecified, L"--wt must mark the terminal as specified");
    Check(options.profile == L"PS7TT", L"profile must be preserved");
    Check(options.extraArguments ==
              std::vector<std::wstring>({L"new-tab", L"", L"a\\", L"b\"c"}),
          L"arguments after -- must be preserved exactly");

    CheckRoundTrip(
        options.terminalPath,
        options,
        {options.terminalPath, L"-p", L"PS7TT", L"new-tab", L"", L"a\\", L"b\"c"});

    LaunchOptions unicodeOptions;
    Check(ParseLaunchOptions(
              {L"--wt", L"\\\\server\\share\\WindowsTerminal.exe",
               L"--profile", L"PowerShell 七"},
              unicodeOptions,
              error) == ParseResult::Success,
          L"UNC paths and Unicode profiles must parse");
    CheckRoundTrip(
        unicodeOptions.terminalPath,
        unicodeOptions,
        {unicodeOptions.terminalPath, L"-p", L"PowerShell 七"});

    Check(ParseLaunchOptions({L"--help"}, options, error) == ParseResult::Help,
          L"standalone help must be accepted");
    Check(ParseLaunchOptions({L"--wt"}, options, error) == ParseResult::Invalid,
          L"missing --wt value must fail");
    Check(ParseLaunchOptions({L"--wt", L"relative.exe"}, options, error) == ParseResult::Invalid,
          L"relative --wt path must fail");
    Check(ParseLaunchOptions(
              {L"--wt", L"C:\\a.exe", L"--wt", L"C:\\b.exe"},
              options,
              error) == ParseResult::Invalid,
          L"duplicate --wt must fail");
    Check(ParseLaunchOptions(
              {L"--profile", L"one", L"--profile", L"two"},
              options,
              error) == ParseResult::Invalid,
          L"duplicate --profile must fail");
    Check(ParseLaunchOptions({L"unexpected"}, options, error) == ParseResult::Invalid,
          L"unexpected positional argument must fail");
    Check(ParseLaunchOptions({L"--help", L"--profile", L"PS7TT"}, options, error) ==
              ParseResult::Invalid,
          L"help mixed with other arguments must fail");

    Check(ti_shell::CommandLineFitsCreateProcessWithToken(std::wstring(1024, L'x')),
          L"1024-character command lines must fit");
    Check(!ti_shell::CommandLineFitsCreateProcessWithToken(std::wstring(1025, L'x')),
          L"1025-character command lines must fail");

    if(failures != 0)
    {
        std::wcerr << failures << L" test(s) failed\n";
        return 1;
    }

    std::wcout << L"TiShellCommandLineTests: PASS\n";
    return 0;
}
