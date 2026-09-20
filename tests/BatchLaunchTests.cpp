#include "privileged_shell/LauncherCommon.h"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>

namespace fs = std::filesystem;

namespace
{
    int failures = 0;

    void Check(const bool condition, const std::wstring& description)
    {
        if(!condition)
        {
            ++failures;
            std::wcerr << L"FAIL: " << description << L'\n';
        }
    }

    std::wstring EnvironmentValue(const wchar_t* name)
    {
        const DWORD required = GetEnvironmentVariableW(name, nullptr, 0);
        if(required == 0)
        {
            return {};
        }
        std::vector<wchar_t> buffer(required);
        const DWORD written = GetEnvironmentVariableW(name, buffer.data(), required);
        return std::wstring(buffer.data(), written);
    }

    std::string Encode(const std::vector<std::wstring>& arguments)
    {
        std::string result;
        for(const std::wstring& argument : arguments)
        {
            result.append(
                reinterpret_cast<const char*>(argument.c_str()),
                (argument.size() + 1) * sizeof(wchar_t));
        }
        return result;
    }

    int CaptureArguments()
    {
        const std::string encoded = Encode({
            EnvironmentValue(L"BATCH_CAPTURE_1"),
            EnvironmentValue(L"BATCH_CAPTURE_2"),
            EnvironmentValue(L"BATCH_CAPTURE_3")});
        std::ofstream output(
            fs::path(EnvironmentValue(L"BATCH_CAPTURE_FILE")),
            std::ios::binary);
        output.write(encoded.data(), static_cast<std::streamsize>(encoded.size()));
        return output ? 0 : 1;
    }

    bool RunOrdinaryProcess(const privileged_shell::LaunchPlan& plan)
    {
        std::vector<wchar_t> commandLine(
            plan.commandLine.begin(), plan.commandLine.end());
        commandLine.push_back(L'\0');
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION process{};
        if(!CreateProcessW(
               plan.executablePath.c_str(), commandLine.data(),
               nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
               plan.workingDirectory->c_str(), &startup, &process))
        {
            return false;
        }
        CloseHandle(process.hThread);
        const DWORD wait = WaitForSingleObject(process.hProcess, 5000);
        DWORD exitCode = 1;
        if(wait == WAIT_OBJECT_0)
        {
            GetExitCodeProcess(process.hProcess, &exitCode);
        }
        else
        {
            TerminateProcess(process.hProcess, 1);
        }
        CloseHandle(process.hProcess);
        return wait == WAIT_OBJECT_0 && exitCode == 0;
    }
}

int wmain(const int argc, wchar_t* argv[])
{
    using namespace privileged_shell;
    if(argc == 2 && std::wstring(argv[1]) == L"--capture")
    {
        return CaptureArguments();
    }
    if(argc != 2)
    {
        std::wcerr << L"Expected the batch fixture path.\n";
        return 1;
    }

    std::vector<wchar_t> executable(32768);
    if(GetModuleFileNameW(nullptr, executable.data(),
                         static_cast<DWORD>(executable.size())) == 0)
    {
        return 1;
    }
    const fs::path directory = fs::temp_directory_path() /
        (L"PrivilegedShellBatchTests-" + std::to_wstring(GetCurrentProcessId()) +
         L"-" + std::to_wstring(GetTickCount64()));
    if(!fs::create_directory(directory))
    {
        return 1;
    }
    const fs::path capture = directory / L"capture.bin";
    const fs::path injected = directory / L"batch-injected.txt";
    SetEnvironmentVariableW(L"BATCH_TEST_EXE", executable.data());
    SetEnvironmentVariableW(L"BATCH_CAPTURE_FILE", capture.c_str());
    SetEnvironmentVariableW(L"BATCH_EXPANSION_TEST", L"expanded-value");

    const std::vector<std::wstring> accepted = {
        L"plain", L"", L"two words", L"\tspaced\t", L"space slash\\",
        L"trailing\\", L"two trailing\\\\", L"left&ver", L"left&&ver",
        L"left|ver", L"left||ver", L"left&echo>batch-injected.txt",
        L"left>batch-injected.txt", L"left<missing-file", L"(left)",
        L"left^right", L"left^^right", L"left^&right", L"!BATCH_EXPANSION_TEST!",
        L"left!right", L"left^!right", L"München-日本語", L"a=b,c;d"};
    const std::vector<std::wstring> scriptNames = {
        L"capture.cmd", L"capture &^! (日本語).bat"};
    std::wstring error;
    for(const std::wstring& scriptName : scriptNames)
    {
        const fs::path script = directory / scriptName;
        fs::copy_file(fs::path(argv[1]), script);
        for(const std::wstring& argument : accepted)
        {
            fs::remove(capture);
            fs::remove(injected);
            LaunchOptions options;
            options.targetKind = TargetKind::Explicit;
            options.target = script.wstring();
            options.workingDirectory = directory.wstring();
            options.targetArguments = {L"before", argument, L"after"};
            LaunchPlan plan;
            const bool built = BuildLaunchPlan(options, plan, error);
            Check(built, L"batch plan accepts literal argument: " + argument);
            if(!built)
            {
                continue;
            }
            Check(RunOrdinaryProcess(plan), L"ordinary batch process exits successfully: " + argument);
            std::ifstream input(capture, std::ios::binary);
            const std::string actual(
                (std::istreambuf_iterator<char>(input)),
                std::istreambuf_iterator<char>());
            Check(actual == Encode(options.targetArguments),
                  L"batch observes exact arguments: " + argument);
            Check(!fs::exists(injected), L"argument must not create a redirection side effect: " + argument);
        }

        for(const std::wstring& argument : {
                L"quote\"value", L"%BATCH_EXPANSION_TEST%", L"percent%",
                L"line\rreturn", L"line\nfeed"})
        {
            LaunchOptions options;
            options.targetKind = TargetKind::Explicit;
            options.target = script.wstring();
            options.targetArguments = {argument};
            LaunchPlan plan;
            Check(!BuildLaunchPlan(options, plan, error) && !error.empty(),
                  L"unsupported batch argument fails before launch: " + argument);
        }
        fs::remove(script);
    }

    const fs::path percentScript = directory / L"capture%BATCH_EXPANSION_TEST%.cmd";
    fs::copy_file(fs::path(argv[1]), percentScript);
    LaunchOptions options;
    options.targetKind = TargetKind::Explicit;
    options.target = percentScript.wstring();
    LaunchPlan plan;
    Check(!BuildLaunchPlan(options, plan, error) && !error.empty(),
          L"existing percent-containing batch path fails before launch");

    fs::remove(percentScript);
    fs::remove(capture);
    fs::remove(injected);
    fs::remove(directory);
    if(failures != 0)
    {
        std::wcerr << failures << L" test(s) failed\n";
        return 1;
    }
    std::wcout << L"PrivilegedShellBatchLaunchTests: PASS (46 ordinary-token launches)\n";
    return 0;
}
