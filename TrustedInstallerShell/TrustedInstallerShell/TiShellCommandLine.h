#pragma once

#include <cstddef>
#include <cwctype>
#include <string>
#include <vector>

namespace ti_shell
{
    constexpr size_t kMaxCommandLineLength = 1024;

    struct LaunchOptions
    {
        bool terminalSpecified = false;
        std::wstring terminalPath;
        std::wstring profile;
        std::vector<std::wstring> extraArguments;
    };

    enum class ParseResult
    {
        Success,
        Help,
        Invalid
    };

    inline bool IsHelpRequest(const std::wstring & argument)
    {
        return argument == L"--help" ||
               argument == L"-h" ||
               argument == L"-?" ||
               argument == L"/?";
    }

    inline bool IsDirectorySeparator(const wchar_t character)
    {
        return character == L'\\' || character == L'/';
    }

    inline bool IsFullyQualifiedPath(const std::wstring & path)
    {
        if(path.length() >= 3 &&
                iswalpha(path[0]) &&
                path[1] == L':' &&
                IsDirectorySeparator(path[2]))
        {
            return true;
        }

        return path.length() >= 3 &&
               IsDirectorySeparator(path[0]) &&
               IsDirectorySeparator(path[1]) &&
               !IsDirectorySeparator(path[2]);
    }

    inline ParseResult ParseLaunchOptions(
        const std::vector<std::wstring> & arguments,
        LaunchOptions & options,
        std::wstring & errorMessage)
    {
        options = LaunchOptions {};
        errorMessage.clear();

        bool profileSpecified = false;
        for(size_t index = 0; index < arguments.size(); ++index)
        {
            const std::wstring & argument = arguments[index];
            if(IsHelpRequest(argument))
            {
                if(arguments.size() != 1)
                {
                    errorMessage = L"Help must be requested without other arguments.";
                    return ParseResult::Invalid;
                }
                return ParseResult::Help;
            }

            if(argument == L"--")
            {
                options.extraArguments.assign(
                    arguments.begin() + static_cast<std::ptrdiff_t>(index + 1),
                    arguments.end());
                return ParseResult::Success;
            }

            if(argument == L"--wt")
            {
                if(options.terminalSpecified)
                {
                    errorMessage = L"--wt may only be specified once.";
                    return ParseResult::Invalid;
                }
                if(index + 1 >= arguments.size() || arguments[index + 1].empty())
                {
                    errorMessage = L"--wt requires an absolute executable path.";
                    return ParseResult::Invalid;
                }

                options.terminalPath = arguments[++index];
                if(!IsFullyQualifiedPath(options.terminalPath))
                {
                    errorMessage = L"--wt requires an absolute drive or UNC path.";
                    return ParseResult::Invalid;
                }
                options.terminalSpecified = true;
                continue;
            }

            if(argument == L"--profile")
            {
                if(profileSpecified)
                {
                    errorMessage = L"--profile may only be specified once.";
                    return ParseResult::Invalid;
                }
                if(index + 1 >= arguments.size() || arguments[index + 1].empty())
                {
                    errorMessage = L"--profile requires a Windows Terminal profile name or GUID.";
                    return ParseResult::Invalid;
                }

                options.profile = arguments[++index];
                profileSpecified = true;
                continue;
            }

            errorMessage = L"Unknown argument: ";
            errorMessage.append(argument);
            return ParseResult::Invalid;
        }

        return ParseResult::Success;
    }

    inline bool ArgumentNeedsQuoting(const std::wstring & argument)
    {
        if(argument.empty())
        {
            return true;
        }

        for(const wchar_t character : argument)
        {
            if(iswspace(character) || character == L'"')
            {
                return true;
            }
        }

        return false;
    }

    inline std::wstring QuoteCommandLineArgument(const std::wstring & argument)
    {
        if(!ArgumentNeedsQuoting(argument))
        {
            return argument;
        }

        std::wstring result(1, L'"');
        size_t backslashCount = 0;
        for(const wchar_t character : argument)
        {
            if(character == L'\\')
            {
                ++backslashCount;
                continue;
            }

            if(character == L'"')
            {
                result.append((backslashCount * 2) + 1, L'\\');
                result.push_back(character);
                backslashCount = 0;
                continue;
            }

            result.append(backslashCount, L'\\');
            backslashCount = 0;
            result.push_back(character);
        }

        result.append(backslashCount * 2, L'\\');
        result.push_back(L'"');
        return result;
    }

    inline void AppendCommandLineArgument(
        std::wstring & commandLine,
        const std::wstring & argument)
    {
        if(!commandLine.empty())
        {
            commandLine.push_back(L' ');
        }
        commandLine.append(QuoteCommandLineArgument(argument));
    }

    inline std::wstring BuildTerminalCommandLine(
        const std::wstring & terminalPath,
        const LaunchOptions & options)
    {
        std::wstring commandLine;
        AppendCommandLineArgument(commandLine, terminalPath);
        if(!options.profile.empty())
        {
            AppendCommandLineArgument(commandLine, L"-p");
            AppendCommandLineArgument(commandLine, options.profile);
        }
        for(const std::wstring & argument : options.extraArguments)
        {
            AppendCommandLineArgument(commandLine, argument);
        }
        return commandLine;
    }

    inline bool CommandLineFitsCreateProcessWithToken(const std::wstring & commandLine)
    {
        return commandLine.length() <= kMaxCommandLineLength;
    }
}
