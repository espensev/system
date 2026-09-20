#include "privileged_shell/LauncherCommon.h"

#include <Shellapi.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>

namespace fs = std::filesystem;
using namespace privileged_shell;

namespace
{
    int failures = 0;

    void Check(const bool condition, const wchar_t* description)
    {
        if(!condition)
        {
            ++failures;
            std::wcerr << L"FAIL: " << description << L'\n';
        }
    }

    std::vector<std::wstring> Arguments(const std::wstring& commandLine)
    {
        int count = 0;
        LPWSTR* parsed = CommandLineToArgvW(commandLine.c_str(), &count);
        std::vector<std::wstring> result;
        if(parsed)
        {
            for(int index = 1; index < count; ++index)
            {
                result.emplace_back(parsed[index]);
            }
            LocalFree(parsed);
        }
        return result;
    }

    int RunAsCaller(const LaunchPlan& plan)
    {
        std::wstring commandLine = plan.commandLine;
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION process{};
        if(!CreateProcessW(plan.executablePath.c_str(), commandLine.data(), nullptr,
                nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                plan.workingDirectory ? plan.workingDirectory->c_str() : nullptr,
                &startup, &process))
        {
            return -1;
        }
        CloseHandle(process.hThread);
        if(WaitForSingleObject(process.hProcess, 10000) != WAIT_OBJECT_0)
        {
            // Only this test's ordinary-token child is owned here.
            TerminateProcess(process.hProcess, 99);
            CloseHandle(process.hProcess);
            return -1;
        }
        DWORD code = 0;
        GetExitCodeProcess(process.hProcess, &code);
        CloseHandle(process.hProcess);
        return static_cast<int>(code);
    }

    std::wstring Observation(const std::wstring& directory,
        const std::vector<std::wstring>& arguments)
    {
        std::wstring result = directory;
        result.push_back(L'\0');
        for(const auto& argument : arguments)
        {
            result.append(argument);
            result.push_back(L'\0');
        }
        return result;
    }
}

int wmain(int argc, wchar_t** argv)
{
    if(argc > 1 && std::wstring(argv[1]) == L"--resolved-launch")
    {
        const std::vector<std::wstring> arguments(argv + 1, argv + argc);
        LaunchPlan plan;
        std::wstring error;
        return ParseResolvedLaunchPlan(arguments, plan, error) ? RunAsCaller(plan) : 98;
    }
    if(argc > 2 && std::wstring(argv[1]) == L"--observe")
    {
        std::vector<wchar_t> directory(32768);
        const DWORD count = GetCurrentDirectoryW(
            static_cast<DWORD>(directory.size()), directory.data());
        if(count == 0 || count >= directory.size()) return 97;
        const auto observed = Observation(directory.data(),
            std::vector<std::wstring>(argv + 3, argv + argc));
        std::ofstream output(fs::path(argv[2]), std::ios::binary);
        output.write(reinterpret_cast<const char*>(observed.data()),
            static_cast<std::streamsize>(observed.size() * sizeof(wchar_t)));
        return output.good() ? 37 : 96;
    }

    wchar_t temporary[MAX_PATH]{};
    wchar_t unique[MAX_PATH]{};
    if(!GetTempPathW(MAX_PATH, temporary) ||
       !GetTempFileNameW(temporary, L"psr", 0, unique) ||
       !DeleteFileW(unique) || !CreateDirectoryW(unique, nullptr)) return 95;
    const fs::path fixtureRoot(unique);
    const fs::path directory = fixtureRoot / L"caller path with spaces";
    fs::create_directory(directory);
    std::vector<wchar_t> selfBuffer(32768);
    const DWORD selfLength = GetModuleFileNameW(
        nullptr, selfBuffer.data(), static_cast<DWORD>(selfBuffer.size()));
    if(selfLength == 0 || selfLength >= selfBuffer.size()) return 94;
    const std::wstring self(selfBuffer.data(), selfLength);
    for(const auto* name : {L"caller-only-tool.exe", L"wt.exe", L"pwsh.exe"})
    {
        fs::copy_file(self, directory / name);
    }
    const fs::path script = directory / L"caller-script.ps1";
    std::ofstream(script).put('\n');
    const fs::path batch = directory / L"caller-script.cmd";
    std::ofstream(batch).put('\n');

    const DWORD pathSize = GetEnvironmentVariableW(L"PATH", nullptr, 0);
    std::vector<wchar_t> oldPath(pathSize ? pathSize : 1);
    if(pathSize) GetEnvironmentVariableW(L"PATH", oldPath.data(), pathSize);
    SetEnvironmentVariableW(L"PATH", directory.c_str());

    LaunchOptions options;
    options.targetKind = TargetKind::Explicit;
    options.target = L"caller-only-tool.exe";
    options.workingDirectory = directory.wstring() + L"\\";
    options.wait = true;
    const fs::path outputPath = fixtureRoot / L"observed.bin";
    const std::vector<std::wstring> expectedArguments = {
        L"", L"space value", L"quote\"value", L"trailing \\", L"left&ver",
        L"Grüße 水", L"--wait"};
    options.targetArguments = {L"--observe", outputPath.wstring()};
    options.targetArguments.insert(options.targetArguments.end(),
        expectedArguments.begin(), expectedArguments.end());
    LaunchPlan target;
    LaunchPlan relay;
    std::wstring error;
    Check(BuildLaunchPlan(options, target, error), L"caller-only executable must resolve");
    Check(target.executablePath == (directory / options.target).wstring(),
        L"target must resolve to the caller-only directory");
    Check(BuildTrustedInstallerRelayPlan(target, relay, error), L"resolved plan must relay");
    Check(relay.wait, L"outer hop must wait for TI startup errors");
    const auto wire = Arguments(relay.commandLine);

    std::vector<LaunchPlan> callerPlans;
    for(const auto kind : {TargetKind::Terminal, TargetKind::PowerShellCore, TargetKind::Explicit})
    {
        LaunchOptions host;
        host.targetKind = kind;
        host.target = script.wstring();
        LaunchPlan plan;
        Check(BuildLaunchPlan(host, plan, error), L"caller-only host must resolve");
        Check(fs::path(plan.executablePath).parent_path() == directory,
            L"Terminal and PowerShell host must come from caller PATH");
        callerPlans.push_back(plan);
    }
    LaunchOptions batchOptions;
    batchOptions.targetKind = TargetKind::Explicit;
    batchOptions.target = batch.wstring();
    batchOptions.targetArguments = {L"left&ver", L"space \\"};
    LaunchPlan batchPlan;
    Check(BuildLaunchPlan(batchOptions, batchPlan, error), L"batch request must resolve");
    callerPlans.push_back(batchPlan);

    SetEnvironmentVariableW(L"PATH", L"");
    LaunchPlan unresolved;
    Check(!BuildLaunchPlan(options, unresolved, error),
        L"control: unresolved target must fail after losing caller PATH");
    LaunchPlan decoded;
    Check(ParseResolvedLaunchPlan(wire, decoded, error),
        L"resolved relay must decode without caller PATH");
    Check(decoded.executablePath == target.executablePath &&
        decoded.commandLine == target.commandLine &&
        decoded.workingDirectory == target.workingDirectory && decoded.wait == target.wait,
        L"opaque plan must preserve executable, command text, directory, and wait");

    // Substitute this unprivileged test receiver for TI; use the exact wire arguments.
    LaunchPlan testRelay = relay;
    testRelay.executablePath = self;
    testRelay.commandLine = QuoteCommandLineArgument(self);
    for(const auto& argument : wire)
    {
        testRelay.commandLine += L" " + QuoteCommandLineArgument(argument);
    }
    Check(RunAsCaller(testRelay) == 37, L"two ordinary-token hops must preserve child exit code");
    std::ifstream observationFile(outputPath, std::ios::binary);
    const std::string bytes((std::istreambuf_iterator<char>(observationFile)), {});
    observationFile.close();
    const auto expected = Observation(directory.wstring(), expectedArguments);
    Check(bytes == std::string(reinterpret_cast<const char*>(expected.data()),
        expected.size() * sizeof(wchar_t)), L"child must observe exact arguments and working directory");

    for(const auto& plan : callerPlans)
    {
        LaunchPlan wrapped;
        Check(BuildTrustedInstallerRelayPlan(plan, wrapped, error) &&
            ParseResolvedLaunchPlan(Arguments(wrapped.commandLine), decoded, error) &&
            decoded.executablePath == plan.executablePath &&
            decoded.commandLine == plan.commandLine && !decoded.wait && !decoded.workingDirectory,
            L"caller-selected host and unset wait/directory must survive PATH loss");
    }

    const auto Reject = [&](std::vector<std::wstring> invalid) {
        LaunchPlan rejected;
        Check(!ParseResolvedLaunchPlan(invalid, rejected, error) && !error.empty(),
            L"malformed resolved request must be rejected");
    };
    Reject({});
    if(wire.size() == 5)
    {
        auto invalid = wire; invalid[0] = L"--unknown"; Reject(invalid);
        invalid = wire; invalid[1] = L"relative.exe"; Reject(invalid);
        invalid = wire; invalid[2] = L""; Reject(invalid);
        invalid = wire; invalid[2] = std::wstring(1025, L'x'); Reject(invalid);
        invalid = wire; invalid[2] = L"different.exe"; Reject(invalid);
        invalid = wire; invalid[3] = (fixtureRoot / L"missing").wstring(); Reject(invalid);
        invalid = wire; invalid[4] = L"yes"; Reject(invalid);
        invalid = wire; invalid.push_back(L"extra"); Reject(invalid);
    }
    LaunchPlan tooLong = target;
    tooLong.commandLine.append(1024 - tooLong.commandLine.size(), L'x');
    Check(!BuildTrustedInstallerRelayPlan(tooLong, relay, error) &&
        error.find(L"relay command line") != std::wstring::npos,
        L"outer serialized limit must be checked even when final command fits");

    SetEnvironmentVariableW(L"PATH", pathSize ? oldPath.data() : nullptr);
    fs::remove_all(fixtureRoot);
    if(failures) return 1;
    std::wcout << L"PrivilegedShellRelayTests: PASS\n";
    return 0;
}
