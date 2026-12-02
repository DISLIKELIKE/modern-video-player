#include "diagnostics/backend_session.h"

#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <system_error>
#include <vector>

#include "diagnostics/diagnostic_support.h"
#include "video_player.h"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace vp::diagnostics {

namespace {

const char* boolText(bool value) {
    return value ? "true" : "false";
}

std::string trimWhitespace(std::string value) {
    auto is_space = [](unsigned char ch) {
        return std::isspace(ch) != 0;
    };

    while (!value.empty() && is_space(static_cast<unsigned char>(value.front()))) {
        value.erase(value.begin());
    }
    while (!value.empty() && is_space(static_cast<unsigned char>(value.back()))) {
        value.pop_back();
    }
    return value;
}

std::string stripWrappingQuotes(std::string value) {
    value = trimWhitespace(std::move(value));
    if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
        value = value.substr(1, value.size() - 2);
    }
    return value;
}

bool parseBoolText(const std::string& text) {
    const std::string lowered = toLower(trimWhitespace(text));
    return lowered == "1" || lowered == "true" || lowered == "yes" || lowered == "on";
}

std::string quoteCommandArg(const std::string& arg) {
    std::string quoted;
    quoted.reserve(arg.size() + 2);
    quoted.push_back('"');
    for (char ch : arg) {
        if (ch == '"') {
            quoted += "\"\"";
        } else {
            quoted.push_back(ch);
        }
    }
    quoted.push_back('"');
    return quoted;
}

BackendSessionResult parseBackendSessionOutput(const std::filesystem::path& output_path,
                                               const std::string& mode) {
    BackendSessionResult result;

    std::ifstream input(output_path);
    if (!input.is_open()) {
        return result;
    }

    const std::string prefix = "windows-backend-session-check." + mode + ".";
    std::string line;
    while (std::getline(input, line)) {
        line = trimWhitespace(line);
        if (line.rfind(prefix, 0) != 0) {
            continue;
        }

        const size_t split_pos = line.find('=');
        if (split_pos == std::string::npos || split_pos <= prefix.size()) {
            continue;
        }
        result.parsed = true;
        const std::string key = line.substr(prefix.size(), split_pos - prefix.size());
        const std::string value = line.substr(split_pos + 1);

        if (key == "open_ok") {
            result.open_ok = parseBoolText(value);
        } else if (key == "entered_playback_loop") {
            result.entered_playback_loop = parseBoolText(value);
        } else if (key == "renderer_backend") {
            result.renderer_backend = trimWhitespace(value);
        } else if (key == "decoder_backend") {
            result.decoder_backend = trimWhitespace(value);
        } else if (key == "mode_ok") {
            result.mode_ok = parseBoolText(value);
        }
    }

    return result;
}

bool isRegularFile(const std::string& media_file) {
    std::error_code ec;
    const std::filesystem::path media_path(media_file);
    return std::filesystem::exists(media_path, ec) && !ec &&
           std::filesystem::is_regular_file(media_path, ec) && !ec;
}

void printSessionFields(const std::string& prefix, const BackendSessionResult& session) {
    std::cout << prefix << ".open_ok=" << boolText(session.open_ok) << std::endl;
    std::cout << prefix << ".entered_playback_loop=" << boolText(session.entered_playback_loop) << std::endl;
    std::cout << prefix << ".renderer_backend=" << session.renderer_backend << std::endl;
    std::cout << prefix << ".decoder_backend=" << session.decoder_backend << std::endl;
    std::cout << prefix << ".mode_ok=" << boolText(session.mode_ok) << std::endl;
}

}  // namespace

BackendSessionResult runBackendSessionSubprocess(const std::string& program_path,
                                                 const std::string& media_file,
                                                 const std::string& mode) {
    BackendSessionResult result;
    const std::string clean_program_path = stripWrappingQuotes(program_path);
    const std::string clean_media_file = stripWrappingQuotes(media_file);
    if (clean_program_path.empty() || clean_media_file.empty()) {
        return result;
    }
    const auto now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::steady_clock::now().time_since_epoch())
                            .count();

    std::error_code ec;
    const std::filesystem::path output_path = std::filesystem::temp_directory_path(ec) /
        ("mvp_windows_backend_" + mode + "_" + std::to_string(now_ms) + ".log");
    if (ec) {
        return result;
    }

#if defined(_WIN32)
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.lpSecurityDescriptor = nullptr;
    sa.bInheritHandle = TRUE;

    HANDLE output_handle = CreateFileA(output_path.string().c_str(),
                                       GENERIC_WRITE,
                                       FILE_SHARE_READ | FILE_SHARE_WRITE,
                                       &sa,
                                       CREATE_ALWAYS,
                                       FILE_ATTRIBUTE_NORMAL,
                                       nullptr);
    if (output_handle == INVALID_HANDLE_VALUE) {
        return result;
    }

    STARTUPINFOA si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    si.hStdOutput = output_handle;
    si.hStdError = output_handle;

    PROCESS_INFORMATION pi{};
    std::string child_command = quoteCommandArg(clean_program_path) +
                                " --windows-backend-session-check " +
                                quoteCommandArg(clean_media_file) +
                                " " + mode;
    std::vector<char> mutable_command(child_command.begin(), child_command.end());
    mutable_command.push_back('\0');

    const BOOL created = CreateProcessA(nullptr,
                                        mutable_command.data(),
                                        nullptr,
                                        nullptr,
                                        TRUE,
                                        CREATE_NO_WINDOW,
                                        nullptr,
                                        nullptr,
                                        &si,
                                        &pi);
    CloseHandle(output_handle);
    if (!created) {
        return result;
    }

    const DWORD wait_result = WaitForSingleObject(pi.hProcess, 120000);
    if (wait_result == WAIT_TIMEOUT) {
        TerminateProcess(pi.hProcess, 124);
        result.exit_code = 124;
    } else {
        DWORD child_exit_code = 3;
        if (GetExitCodeProcess(pi.hProcess, &child_exit_code)) {
            result.exit_code = static_cast<int>(child_exit_code);
        }
    }

    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
#else
    const std::string command =
        quoteCommandArg(clean_program_path) + " --windows-backend-session-check " +
        quoteCommandArg(clean_media_file) + " " + mode +
        " > " + quoteCommandArg(output_path.string()) + " 2>&1";
    result.exit_code = std::system(command.c_str());
#endif
    BackendSessionResult parsed = parseBackendSessionOutput(output_path, mode);
    if (parsed.parsed) {
        parsed.exit_code = result.exit_code;
        result = parsed;
    } else {
        result.mode_ok = (result.exit_code == 0);
    }

    std::filesystem::remove(output_path, ec);
    return result;
}

[[noreturn]] void runWindowsBackendSessionCheckAndExit(const std::string& media_file, const std::string& mode) {
    auto flush_and_exit = [](int code) -> void {
        std::cout.flush();
        std::cerr.flush();
        std::fflush(nullptr);
#if defined(_WIN32)
        TerminateProcess(GetCurrentProcess(), static_cast<UINT>(code));
#else
        std::_Exit(code);
#endif
        std::abort();
    };

    const bool hard_mode = mode == "hard";
    const bool soft_mode = mode == "soft";
    if (!hard_mode && !soft_mode) {
        std::cout << "windows-backend-session-check.mode=" << mode << std::endl;
        std::cout << "windows-backend-session-check.result=FAIL" << std::endl;
        flush_and_exit(2);
    }

    if (!isRegularFile(media_file)) {
        std::cout << "windows-backend-session-check.path=" << media_file << std::endl;
        std::cout << "windows-backend-session-check.mode=" << mode << std::endl;
        std::cout << "windows-backend-session-check.result=FAIL" << std::endl;
        flush_and_exit(2);
    }

    const bool prefer_hardware_decode = hard_mode;
    const std::string expected_decoder = prefer_hardware_decode ? "D3D11VA" : "Software";
    ScopedEnvOverride force_d3d11_driver_hint("MVP_D3D11_DRIVER_HINT", "direct3d11");

    BackendSessionResult session{};
    VideoPlayer player;
    player.setPreferHardwareDecode(prefer_hardware_decode);
    session.open_ok = player.open(media_file);
    session.renderer_backend = player.videoRendererBackendName();
    session.decoder_backend = player.videoDecoderBackendName();

    if (session.open_ok) {
        player.play();
        session.entered_playback_loop = pumpPlayerForDuration(player, std::chrono::milliseconds(600));
    }

    session.mode_ok = session.open_ok && session.entered_playback_loop &&
                      session.decoder_backend == expected_decoder;

    std::cout << "windows-backend-session-check.path=" << media_file << std::endl;
    std::cout << "windows-backend-session-check.mode=" << mode << std::endl;
    printSessionFields("windows-backend-session-check." + mode, session);
    std::cout << "windows-backend-session-check.result=" << (session.mode_ok ? "PASS" : "FAIL") << std::endl;

    flush_and_exit(session.mode_ok ? 0 : 2);
}

bool runWindowsBackendPlaybackCheck(const std::string& program_path, const std::string& media_file) {
    if (!isRegularFile(media_file)) {
        std::cout << "windows-backend-check.path=" << media_file << std::endl;
        std::cout << "windows-backend-check.result=FAIL" << std::endl;
        return false;
    }

    const BackendSessionResult hard_session = runBackendSessionSubprocess(program_path, media_file, "hard");
    const BackendSessionResult soft_session = runBackendSessionSubprocess(program_path, media_file, "soft");
    const bool result = hard_session.mode_ok && soft_session.mode_ok &&
                        hard_session.exit_code == 0 && soft_session.exit_code == 0;

    std::cout << "windows-backend-check.path=" << media_file << std::endl;
    printSessionFields("windows-backend-check.hard", hard_session);
    std::cout << "windows-backend-check.hard.exit_code=" << hard_session.exit_code << std::endl;
    printSessionFields("windows-backend-check.soft", soft_session);
    std::cout << "windows-backend-check.soft.exit_code=" << soft_session.exit_code << std::endl;
    std::cout << "windows-backend-check.result=" << (result ? "PASS" : "FAIL") << std::endl;
    return result;
}

}  // namespace vp::diagnostics
