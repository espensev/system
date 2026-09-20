#include "privileged_shell/LauncherCommon.h"

#include <Shellapi.h>
#include <UserEnv.h>

#include <algorithm>
#include <cwctype>
#include <filesystem>
#include <iostream>
#include <memory>

namespace fs = std::filesystem;

namespace privileged_shell
{
    namespace
    {
        class UniqueHandle
        {
        public:
            UniqueHandle() = default;
            explicit UniqueHandle(HANDLE handle) : handle_(handle) {}
            ~UniqueHandle()
            {
                reset();
            }

            UniqueHandle(const UniqueHandle&) = delete;
            UniqueHandle& operator=(const UniqueHandle&) = delete;

            UniqueHandle(UniqueHandle&& other) noexcept : handle_(other.release()) {}
            UniqueHandle& operator=(UniqueHandle&& other) noexcept
            {
                if(this != &other)
                {
                    reset(other.release());
                }
                return *this;
            }

            HANDLE get() const
            {
                return handle_;
            }

            HANDLE release()
            {
                const HANDLE result = handle_;
                handle_ = nullptr;
                return result;
            }

            void reset(HANDLE handle = nullptr)
            {
                if(handle_ && handle_ != INVALID_HANDLE_VALUE)
                {
                    CloseHandle(handle_);
                }
                handle_ = handle;
            }

        private:
            HANDLE handle_ = nullptr;
        };

        bool FileExists(const std::wstring& path)
        {
            const DWORD attributes = GetFileAttributesW(path.c_str());
            return attributes != INVALID_FILE_ATTRIBUTES &&
                   (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
        }

        bool DirectoryExists(const std::wstring& path)
        {
            const DWORD attributes = GetFileAttributesW(path.c_str());
            return attributes != INVALID_FILE_ATTRIBUTES &&
                   (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        }

        std::wstring LowercaseExtension(const std::wstring& path)
        {
            std::wstring extension = fs::path(path).extension().wstring();
            std::transform(
                extension.begin(),
                extension.end(),
                extension.begin(),
                [](const wchar_t value) { return static_cast<wchar_t>(towlower(value)); });
            return extension;
        }

        bool ResolveFullOrRelativePath(
            const std::wstring& requested,
            std::wstring& resolved)
        {
            const DWORD required = GetFullPathNameW(
                requested.c_str(),
                0,
                nullptr,
                nullptr);
            if(required == 0)
            {
                return false;
            }

            std::vector<wchar_t> buffer(static_cast<size_t>(required) + 1);
            const DWORD written = GetFullPathNameW(
                requested.c_str(),
                static_cast<DWORD>(buffer.size()),
                buffer.data(),
                nullptr);
            if(written == 0 || written >= buffer.size())
            {
                return false;
            }

            resolved.assign(buffer.data(), written);
            return FileExists(resolved);
        }

        bool SearchForCommand(
            const std::wstring& command,
            std::wstring& resolved)
        {
            const std::vector<std::wstring> candidates =
                fs::path(command).has_extension()
                    ? std::vector<std::wstring>{command}
                    : std::vector<std::wstring>{
                          command + L".exe",
                          command + L".com",
                          command + L".cmd",
                          command + L".bat",
                          command};

            for(const std::wstring& candidate : candidates)
            {
                const DWORD required = SearchPathW(
                    nullptr,
                    candidate.c_str(),
                    nullptr,
                    0,
                    nullptr,
                    nullptr);
                if(required == 0)
                {
                    continue;
                }

                std::vector<wchar_t> buffer(static_cast<size_t>(required) + 1);
                const DWORD written = SearchPathW(
                    nullptr,
                    candidate.c_str(),
                    nullptr,
                    static_cast<DWORD>(buffer.size()),
                    buffer.data(),
                    nullptr);
                if(written == 0 || written >= buffer.size())
                {
                    continue;
                }

                resolved.assign(buffer.data(), written);
                if(FileExists(resolved))
                {
                    return true;
                }
            }
            return false;
        }

        bool ResolveSystemExecutable(
            const std::wstring& relativePath,
            std::wstring& resolved)
        {
            std::vector<wchar_t> systemDirectory(32768);
            const UINT length = GetSystemDirectoryW(
                systemDirectory.data(),
                static_cast<UINT>(systemDirectory.size()));
            if(length == 0 || length >= systemDirectory.size())
            {
                return false;
            }

            resolved.assign(systemDirectory.data(), length);
            resolved.push_back(L'\\');
            resolved.append(relativePath);
            return FileExists(resolved);
        }

        bool ResolvePowerShellCore(std::wstring& resolved)
        {
            if(SearchForCommand(L"pwsh.exe", resolved))
            {
                return true;
            }

            const wchar_t* environmentNames[] = {
                L"ProgramW6432",
                L"ProgramFiles",
                L"ProgramFiles(x86)"
            };
            for(const wchar_t* environmentName : environmentNames)
            {
                const DWORD required =
                    GetEnvironmentVariableW(environmentName, nullptr, 0);
                if(required == 0)
                {
                    continue;
                }

                std::vector<wchar_t> value(required);
                if(GetEnvironmentVariableW(
                       environmentName,
                       value.data(),
                       static_cast<DWORD>(value.size())) == 0)
                {
                    continue;
                }

                const fs::path candidate =
                    fs::path(value.data()) / L"PowerShell" / L"7" / L"pwsh.exe";
                if(FileExists(candidate.wstring()))
                {
                    resolved = candidate.wstring();
                    return true;
                }
            }
            return false;
        }

        bool ResolveTerminal(std::wstring& resolved)
        {
            return SearchForCommand(L"wt.exe", resolved) ||
                   SearchForCommand(L"WindowsTerminal.exe", resolved);
        }

        bool ResolveRequestedTarget(
            const LaunchOptions& options,
            std::wstring& resolved,
            std::wstring& error)
        {
            switch(options.targetKind)
            {
            case TargetKind::DefaultCommand:
            case TargetKind::CommandPrompt:
                if(ResolveSystemExecutable(L"cmd.exe", resolved))
                {
                    return true;
                }
                error = L"Windows command processor could not be resolved.";
                return false;

            case TargetKind::PowerShell:
                if(ResolveSystemExecutable(
                       L"WindowsPowerShell\\v1.0\\powershell.exe",
                       resolved))
                {
                    return true;
                }
                error = L"Windows PowerShell could not be resolved.";
                return false;

            case TargetKind::PowerShellCore:
                if(ResolvePowerShellCore(resolved))
                {
                    return true;
                }
                error =
                    L"PowerShell 7 could not be resolved from PATH or a machine-wide "
                    L"Program Files installation.";
                return false;

            case TargetKind::Terminal:
                if(ResolveTerminal(resolved))
                {
                    return true;
                }
                error =
                    L"Windows Terminal could not be resolved from PATH. Pass its "
                    L"executable path explicitly.";
                return false;

            case TargetKind::Explicit:
                break;
            }

            const bool pathLike =
                options.target.find_first_of(L"\\/:") != std::wstring::npos;
            if((pathLike && ResolveFullOrRelativePath(options.target, resolved)) ||
               (!pathLike && SearchForCommand(options.target, resolved)))
            {
                return true;
            }

            error = L"Target could not be resolved: ";
            error.append(options.target);
            return false;
        }

        void AppendArgument(std::wstring& commandLine, const std::wstring& argument)
        {
            if(!commandLine.empty())
            {
                commandLine.push_back(L' ');
            }
            commandLine.append(QuoteCommandLineArgument(argument));
        }

        bool BuildCmdScriptCommandLine(
            const std::wstring& scriptPath,
            const std::vector<std::wstring>& arguments,
            LaunchPlan& plan,
            std::wstring& error)
        {
            // CMD expands percent expressions even inside quotes. Embedded quotes
            // and newlines can end the literal argument or start another command.
            const auto unsupported = [](const std::wstring& value)
            {
                return value.find_first_of(L"\"%\r\n") != std::wstring::npos;
            };
            if(unsupported(scriptPath) ||
               std::any_of(arguments.begin(), arguments.end(), unsupported))
            {
                error =
                    L"Batch paths and arguments cannot contain double quotes, "
                    L"percent signs, carriage returns, or line feeds.";
                return false;
            }

            if(!ResolveSystemExecutable(L"cmd.exe", plan.executablePath))
            {
                error = L"Windows command processor could not be resolved.";
                return false;
            }

            plan.commandLine = QuoteCommandLineArgument(plan.executablePath);
            plan.commandLine.append(L" /d /v:off /s /c \"\"");
            plan.commandLine.append(scriptPath);
            plan.commandLine.push_back(L'"');
            for(const std::wstring& argument : arguments)
            {
                // CMD uses quotes for every literal, without CRT backslash escaping.
                plan.commandLine.append(L" \"");
                plan.commandLine.append(argument);
                plan.commandLine.push_back(L'"');
            }
            plan.commandLine.push_back(L'"');
            return true;
        }

        bool BuildPowerShellScriptCommandLine(
            const std::wstring& scriptPath,
            const std::vector<std::wstring>& arguments,
            LaunchPlan& plan,
            std::wstring& error)
        {
            if(!ResolvePowerShellCore(plan.executablePath) &&
               !ResolveSystemExecutable(
                   L"WindowsPowerShell\\v1.0\\powershell.exe",
                   plan.executablePath))
            {
                error = L"No PowerShell host could be resolved for the .ps1 target.";
                return false;
            }

            plan.commandLine = QuoteCommandLineArgument(plan.executablePath);
            AppendArgument(plan.commandLine, L"-NoLogo");
            AppendArgument(plan.commandLine, L"-NoProfile");
            AppendArgument(plan.commandLine, L"-File");
            AppendArgument(plan.commandLine, scriptPath);
            for(const std::wstring& argument : arguments)
            {
                AppendArgument(plan.commandLine, argument);
            }
            return true;
        }
    }

    ParseResult ParseCommandLine(
        const std::vector<std::wstring>& arguments,
        LaunchOptions& options,
        std::wstring& error)
    {
        options = LaunchOptions{};
        error.clear();

        bool waitSpecified = false;
        bool cwdSpecified = false;

        for(size_t index = 0; index < arguments.size(); ++index)
        {
            const std::wstring& argument = arguments[index];
            if(argument == L"--help" || argument == L"-h" ||
               argument == L"-?" || argument == L"/?")
            {
                if(arguments.size() != 1)
                {
                    error = L"Help cannot be combined with launch arguments.";
                    return ParseResult::Invalid;
                }
                return ParseResult::Help;
            }

            if(argument == L"--wait")
            {
                if(waitSpecified)
                {
                    error = L"--wait may be specified only once.";
                    return ParseResult::Invalid;
                }
                options.wait = true;
                waitSpecified = true;
                continue;
            }

            if(argument == L"--cwd")
            {
                if(cwdSpecified || index + 1 >= arguments.size() ||
                   arguments[index + 1].empty())
                {
                    error = cwdSpecified
                                ? L"--cwd may be specified only once."
                                : L"--cwd requires a directory.";
                    return ParseResult::Invalid;
                }
                options.workingDirectory = arguments[++index];
                cwdSpecified = true;
                continue;
            }

            if(argument == L"--cmd" || argument == L"--powershell" ||
               argument == L"--pwsh" || argument == L"--terminal")
            {
                if(argument == L"--cmd")
                {
                    options.targetKind = TargetKind::CommandPrompt;
                }
                else if(argument == L"--powershell")
                {
                    options.targetKind = TargetKind::PowerShell;
                }
                else if(argument == L"--pwsh")
                {
                    options.targetKind = TargetKind::PowerShellCore;
                }
                else
                {
                    options.targetKind = TargetKind::Terminal;
                }

                options.targetArguments.assign(
                    arguments.begin() + static_cast<std::ptrdiff_t>(index + 1),
                    arguments.end());
                return ParseResult::Success;
            }

            if(argument == L"--")
            {
                if(index + 1 >= arguments.size() || arguments[index + 1].empty())
                {
                    error = L"-- must be followed by a target.";
                    return ParseResult::Invalid;
                }
                ++index;
                options.targetKind = TargetKind::Explicit;
                options.target = arguments[index];
                options.targetArguments.assign(
                    arguments.begin() + static_cast<std::ptrdiff_t>(index + 1),
                    arguments.end());
                return ParseResult::Success;
            }

            if(argument.rfind(L"--", 0) == 0)
            {
                error = L"Unknown launcher option: ";
                error.append(argument);
                return ParseResult::Invalid;
            }

            options.targetKind = TargetKind::Explicit;
            options.target = argument;
            options.targetArguments.assign(
                arguments.begin() + static_cast<std::ptrdiff_t>(index + 1),
                arguments.end());
            return ParseResult::Success;
        }

        return ParseResult::Success;
    }

    bool BuildLaunchPlan(
        const LaunchOptions& options,
        LaunchPlan& plan,
        std::wstring& error)
    {
        plan = LaunchPlan{};
        error.clear();
        plan.wait = options.wait;

        if(options.workingDirectory)
        {
            std::wstring resolvedDirectory;
            const DWORD required = GetFullPathNameW(
                options.workingDirectory->c_str(),
                0,
                nullptr,
                nullptr);
            if(required == 0)
            {
                error = L"Working directory could not be normalized.";
                return false;
            }

            std::vector<wchar_t> buffer(static_cast<size_t>(required) + 1);
            const DWORD written = GetFullPathNameW(
                options.workingDirectory->c_str(),
                static_cast<DWORD>(buffer.size()),
                buffer.data(),
                nullptr);
            if(written == 0 || written >= buffer.size())
            {
                error = L"Working directory could not be normalized.";
                return false;
            }
            resolvedDirectory.assign(buffer.data(), written);
            if(!DirectoryExists(resolvedDirectory))
            {
                error = L"Working directory does not exist: ";
                error.append(resolvedDirectory);
                return false;
            }
            plan.workingDirectory = resolvedDirectory;
        }

        std::wstring resolvedTarget;
        if(!ResolveRequestedTarget(options, resolvedTarget, error))
        {
            return false;
        }

        const std::wstring extension = LowercaseExtension(resolvedTarget);
        if(extension == L".cmd" || extension == L".bat")
        {
            if(!BuildCmdScriptCommandLine(
                   resolvedTarget,
                   options.targetArguments,
                   plan,
                   error))
            {
                return false;
            }
        }
        else if(extension == L".ps1")
        {
            if(!BuildPowerShellScriptCommandLine(
                   resolvedTarget,
                   options.targetArguments,
                   plan,
                   error))
            {
                return false;
            }
        }
        else
        {
            plan.executablePath = resolvedTarget;
            plan.commandLine = QuoteCommandLineArgument(resolvedTarget);
            for(const std::wstring& argument : options.targetArguments)
            {
                AppendArgument(plan.commandLine, argument);
            }
        }

        if(!CommandLineFitsCreateProcessWithToken(plan.commandLine))
        {
            error =
                L"The assembled command line exceeds the 1024-character limit "
                L"of CreateProcessWithTokenW.";
            return false;
        }

        return true;
    }

    std::wstring QuoteCommandLineArgument(const std::wstring& argument)
    {
        const bool needsQuotes =
            argument.empty() ||
            argument.find_first_of(L" \t\n\v\"") != std::wstring::npos;
        if(!needsQuotes)
        {
            return argument;
        }

        std::wstring result(1, L'"');
        size_t backslashes = 0;
        for(const wchar_t character : argument)
        {
            if(character == L'\\')
            {
                ++backslashes;
                continue;
            }

            if(character == L'"')
            {
                result.append(backslashes * 2 + 1, L'\\');
                result.push_back(L'"');
                backslashes = 0;
                continue;
            }

            result.append(backslashes, L'\\');
            backslashes = 0;
            result.push_back(character);
        }

        result.append(backslashes * 2, L'\\');
        result.push_back(L'"');
        return result;
    }

    bool CommandLineFitsCreateProcessWithToken(const std::wstring& commandLine)
    {
        return commandLine.size() <= kCreateProcessWithTokenCommandLineLimit;
    }

    bool IsElevated()
    {
        BOOL elevated = FALSE;
        SID_IDENTIFIER_AUTHORITY authority = SECURITY_NT_AUTHORITY;
        PSID administrators = nullptr;
        if(!AllocateAndInitializeSid(
               &authority,
               2,
               SECURITY_BUILTIN_DOMAIN_RID,
               DOMAIN_ALIAS_RID_ADMINS,
               0,
               0,
               0,
               0,
               0,
               0,
               &administrators))
        {
            return false;
        }

        const BOOL checked =
            CheckTokenMembership(nullptr, administrators, &elevated);
        FreeSid(administrators);
        return checked && elevated;
    }

    bool EnablePrivilege(const wchar_t* privilegeName)
    {
        HANDLE tokenRaw = nullptr;
        if(!OpenProcessToken(
               GetCurrentProcess(),
               TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY,
               &tokenRaw))
        {
            return false;
        }
        UniqueHandle token(tokenRaw);

        TOKEN_PRIVILEGES privileges{};
        privileges.PrivilegeCount = 1;
        privileges.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        if(!LookupPrivilegeValueW(
               nullptr,
               privilegeName,
               &privileges.Privileges[0].Luid))
        {
            return false;
        }

        SetLastError(ERROR_SUCCESS);
        return AdjustTokenPrivileges(
                   token.get(),
                   FALSE,
                   &privileges,
                   sizeof(privileges),
                   nullptr,
                   nullptr) &&
               GetLastError() == ERROR_SUCCESS;
    }

    bool TokenHasUserSid(HANDLE token, PSID expectedSid)
    {
        DWORD required = 0;
        GetTokenInformation(token, TokenUser, nullptr, 0, &required);
        if(required == 0)
        {
            return false;
        }

        std::vector<BYTE> buffer(required);
        if(!GetTokenInformation(
               token,
               TokenUser,
               buffer.data(),
               required,
               &required))
        {
            return false;
        }

        const auto* tokenUser =
            reinterpret_cast<const TOKEN_USER*>(buffer.data());
        return EqualSid(tokenUser->User.Sid, expectedSid) != FALSE;
    }

    bool TokenContainsSid(HANDLE token, PSID expectedSid)
    {
        if(TokenHasUserSid(token, expectedSid))
        {
            return true;
        }

        DWORD required = 0;
        GetTokenInformation(token, TokenGroups, nullptr, 0, &required);
        if(required == 0)
        {
            return false;
        }

        std::vector<BYTE> buffer(required);
        if(!GetTokenInformation(
               token,
               TokenGroups,
               buffer.data(),
               required,
               &required))
        {
            return false;
        }

        const auto* groups =
            reinterpret_cast<const TOKEN_GROUPS*>(buffer.data());
        for(DWORD index = 0; index < groups->GroupCount; ++index)
        {
            if(EqualSid(groups->Groups[index].Sid, expectedSid))
            {
                return true;
            }
        }
        return false;
    }

    bool DuplicatePrimaryToken(
        HANDLE sourceToken,
        HANDLE& duplicatedToken,
        std::wstring& error)
    {
        duplicatedToken = nullptr;
        constexpr DWORD requestedAccess =
            TOKEN_ASSIGN_PRIMARY |
            TOKEN_DUPLICATE |
            TOKEN_QUERY |
            TOKEN_ADJUST_DEFAULT |
            TOKEN_ADJUST_SESSIONID;

        if(!DuplicateTokenEx(
               sourceToken,
               requestedAccess,
               nullptr,
               SecurityImpersonation,
               TokenPrimary,
               &duplicatedToken))
        {
            error = L"DuplicateTokenEx failed with error ";
            error.append(std::to_wstring(GetLastError()));
            error.push_back(L'.');
            return false;
        }

        DWORD desiredSessionId = WTSGetActiveConsoleSessionId();
        if(desiredSessionId == 0xFFFFFFFF)
        {
            if(!ProcessIdToSessionId(GetCurrentProcessId(), &desiredSessionId))
            {
                error = L"Resolving the interactive session id failed.";
                CloseHandle(duplicatedToken);
                duplicatedToken = nullptr;
                return false;
            }
        }

        DWORD tokenSessionId = 0xFFFFFFFF;
        DWORD returnedLength = 0;
        if(!GetTokenInformation(
               duplicatedToken,
               TokenSessionId,
               &tokenSessionId,
               sizeof(tokenSessionId),
               &returnedLength))
        {
            error = L"Reading the launch token session failed with error ";
            error.append(std::to_wstring(GetLastError()));
            error.push_back(L'.');
            CloseHandle(duplicatedToken);
            duplicatedToken = nullptr;
            return false;
        }

        if(tokenSessionId != desiredSessionId &&
           !SetTokenInformation(
               duplicatedToken,
               TokenSessionId,
               &desiredSessionId,
               sizeof(desiredSessionId)))
        {
            error = L"Assigning the interactive session to the launch token failed "
                    L"with error ";
            error.append(std::to_wstring(GetLastError()));
            error.push_back(L'.');
            CloseHandle(duplicatedToken);
            duplicatedToken = nullptr;
            return false;
        }
        return true;
    }

    int LaunchWithToken(
        HANDLE primaryToken,
        const LaunchPlan& plan,
        std::wstring& error)
    {
        void* environment = nullptr;
        const BOOL environmentCreated =
            CreateEnvironmentBlock(&environment, primaryToken, FALSE);

        STARTUPINFOW startupInfo{};
        startupInfo.cb = sizeof(startupInfo);
        startupInfo.dwFlags = STARTF_USESHOWWINDOW;
        startupInfo.wShowWindow = SW_SHOW;

        PROCESS_INFORMATION processInformation{};
        std::vector<wchar_t> mutableCommandLine(
            plan.commandLine.begin(),
            plan.commandLine.end());
        mutableCommandLine.push_back(L'\0');

        DWORD creationFlags = CREATE_NEW_CONSOLE;
        if(environmentCreated)
        {
            creationFlags |= CREATE_UNICODE_ENVIRONMENT;
        }

        const BOOL created = CreateProcessWithTokenW(
            primaryToken,
            0,
            plan.executablePath.c_str(),
            mutableCommandLine.data(),
            creationFlags,
            environmentCreated ? environment : nullptr,
            plan.workingDirectory
                ? plan.workingDirectory->c_str()
                : nullptr,
            &startupInfo,
            &processInformation);
        const DWORD launchError = created ? ERROR_SUCCESS : GetLastError();

        if(environmentCreated)
        {
            DestroyEnvironmentBlock(environment);
        }

        if(!created)
        {
            error = L"CreateProcessWithTokenW failed with error ";
            error.append(std::to_wstring(launchError));
            error.push_back(L'.');
            return ProcessLaunchFailed;
        }

        UniqueHandle process(processInformation.hProcess);
        UniqueHandle thread(processInformation.hThread);
        if(!plan.wait)
        {
            return Success;
        }

        if(WaitForSingleObject(process.get(), INFINITE) != WAIT_OBJECT_0)
        {
            error = L"Waiting for the launched process failed.";
            return ProcessLaunchFailed;
        }

        DWORD exitCode = 0;
        if(!GetExitCodeProcess(process.get(), &exitCode))
        {
            error = L"Reading the launched process exit code failed.";
            return ProcessLaunchFailed;
        }
        return static_cast<int>(exitCode);
    }

    void AttachToParentConsole()
    {
        if(GetConsoleWindow() || !AttachConsole(ATTACH_PARENT_PROCESS))
        {
            return;
        }

        FILE* ignored = nullptr;
        freopen_s(&ignored, "CONOUT$", "w", stdout);
        freopen_s(&ignored, "CONOUT$", "w", stderr);
    }

    void ShowMessage(
        const std::wstring& message,
        const std::wstring& title,
        const bool error)
    {
        if(GetConsoleWindow())
        {
            std::wostream& stream = error ? std::wcerr : std::wcout;
            stream << message << L'\n';
            return;
        }

        MessageBoxW(
            nullptr,
            message.c_str(),
            title.c_str(),
            error ? MB_ICONERROR : MB_ICONINFORMATION);
    }

    std::vector<std::wstring> GetCommandLineArguments(std::wstring& error)
    {
        int count = 0;
        LPWSTR* rawArguments = CommandLineToArgvW(GetCommandLineW(), &count);
        if(!rawArguments)
        {
            error = L"CommandLineToArgvW failed.";
            return {};
        }

        std::vector<std::wstring> arguments;
        if(count > 1)
        {
            arguments.reserve(static_cast<size_t>(count - 1));
        }
        for(int index = 1; index < count; ++index)
        {
            arguments.emplace_back(rawArguments[index]);
        }
        LocalFree(rawArguments);
        return arguments;
    }

    std::wstring UsageText(
        const wchar_t* programName,
        const wchar_t* identity)
    {
        std::wstring text =
            L"Launch a program as ";
        text.append(identity);
        text.append(
            L".\n\n"
            L"Usage:\n  ");
        text.append(programName);
        text.append(
            L" [launcher-options] [--] [target [target-arguments...]]\n\n"
            L"Launcher options:\n"
            L"  --cmd             Launch the Windows command processor\n"
            L"  --powershell      Launch Windows PowerShell\n"
            L"  --pwsh            Launch PowerShell 7\n"
            L"  --terminal        Launch Windows Terminal resolved from PATH\n"
            L"  --cwd <directory> Set the child working directory\n"
            L"  --wait            Wait and return the child exit code\n"
            L"  --help            Show this help\n"
            L"  --                Treat the next token as an explicit target\n\n"
            L"With no target, cmd.exe is launched. Explicit .cmd, .bat, and .ps1 "
            L"targets are hosted automatically. Launcher options must come before "
            L"the target; everything after the target is forwarded as arguments.\n"
            L"Batch paths and arguments cannot contain double quotes, percent signs, "
            L"carriage returns, or line feeds; shell operators are treated literally.");
        return text;
    }
}
