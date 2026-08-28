#include "privileged_shell/LauncherCommon.h"

#include <Shellapi.h>

#include <iostream>
#include <vector>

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

    std::vector<std::wstring> ParseWindowsCommandLine(
        const std::wstring& commandLine)
    {
        int count = 0;
        LPWSTR* raw = CommandLineToArgvW(commandLine.c_str(), &count);
        if(!raw)
        {
            return {};
        }

        std::vector<std::wstring> result;
        for(int index = 0; index < count; ++index)
        {
            result.emplace_back(raw[index]);
        }
        LocalFree(raw);
        return result;
    }
}

int wmain()
{
    using namespace privileged_shell;

    LaunchOptions options;
    std::wstring error;

    Check(
        ParseCommandLine({}, options, error) == ParseResult::Success &&
            options.targetKind == TargetKind::DefaultCommand &&
            options.targetArguments.empty(),
        L"no arguments must select the portable cmd default");

    Check(
        ParseCommandLine(
            {L"--wait", L"--cwd", L".", L"--terminal",
             L"new-tab", L"-p", L"PowerShell 7"},
            options,
            error) == ParseResult::Success &&
            options.wait &&
            options.workingDirectory == L"." &&
            options.targetKind == TargetKind::Terminal &&
            options.targetArguments ==
                std::vector<std::wstring>(
                    {L"new-tab", L"-p", L"PowerShell 7"}),
        L"terminal shortcut must preserve a substantial argument tail");

    Check(
        ParseCommandLine(
            {L"--", L"--unusual-target.exe", L"--child-option"},
            options,
            error) == ParseResult::Success &&
            options.target == L"--unusual-target.exe" &&
            options.targetArguments ==
                std::vector<std::wstring>({L"--child-option"}),
        L"separator must allow option-looking targets");

    Check(
        ParseCommandLine(
            {L"tool.exe", L"--wait", L"--cwd", L"child-value"},
            options,
            error) == ParseResult::Success &&
            !options.wait &&
            options.targetArguments ==
                std::vector<std::wstring>(
                    {L"--wait", L"--cwd", L"child-value"}),
        L"everything after an explicit target must be forwarded");

    std::vector<std::wstring> manyArguments = {L"wt.exe"};
    std::vector<std::wstring> expectedTail;
    for(int index = 0; index < 64; ++index)
    {
        expectedTail.push_back(L"argument-" + std::to_wstring(index));
        manyArguments.push_back(expectedTail.back());
    }
    Check(
        ParseCommandLine(manyArguments, options, error) ==
                ParseResult::Success &&
            options.targetArguments == expectedTail,
        L"a large child argument list must be preserved without a parser cap");

    Check(
        ParseCommandLine({L"--unknown"}, options, error) ==
            ParseResult::Invalid,
        L"unknown launcher options must fail closed");
    Check(
        ParseCommandLine({L"--cwd"}, options, error) ==
            ParseResult::Invalid,
        L"missing --cwd value must fail");
    Check(
        ParseCommandLine({L"--help", L"tool.exe"}, options, error) ==
            ParseResult::Invalid,
        L"help mixed with launch arguments must fail");

    const std::vector<std::wstring> expected = {
        L"C:\\Program Files\\Tool\\tool.exe",
        L"",
        L"plain",
        L"space value",
        L"slash\\",
        L"quote\"value"
    };
    std::wstring commandLine;
    for(const std::wstring& argument : expected)
    {
        if(!commandLine.empty())
        {
            commandLine.push_back(L' ');
        }
        commandLine.append(QuoteCommandLineArgument(argument));
    }
    Check(
        ParseWindowsCommandLine(commandLine) == expected,
        L"quoted executable arguments must round-trip through CommandLineToArgvW");

    Check(
        CommandLineFitsCreateProcessWithToken(std::wstring(1024, L'x')),
        L"1024-character command lines must be accepted");
    Check(
        !CommandLineFitsCreateProcessWithToken(std::wstring(1025, L'x')),
        L"1025-character command lines must be rejected");

    LaunchOptions cmdOptions;
    cmdOptions.targetKind = TargetKind::CommandPrompt;
    cmdOptions.targetArguments = {L"/c", L"echo", L"hello world"};
    LaunchPlan cmdPlan;
    Check(
        BuildLaunchPlan(cmdOptions, cmdPlan, error) &&
            !cmdPlan.executablePath.empty() &&
            cmdPlan.commandLine.find(L"hello world") != std::wstring::npos,
        L"cmd shortcut must resolve and build a forwarded command line");

    if(failures != 0)
    {
        std::wcerr << failures << L" test(s) failed\n";
        return 1;
    }

    std::wcout << L"PrivilegedShellCommandLineTests: PASS\n";
    return 0;
}
