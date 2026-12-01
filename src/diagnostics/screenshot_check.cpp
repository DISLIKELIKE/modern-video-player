#include "diagnostics/screenshot_check.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <sstream>
#include <system_error>
#include <thread>

#include "video_player.h"
#include "logger.h"

namespace vp::diagnostics {

bool runScreenshotCheck(const std::string& media_file) {
    std::error_code ec;
    const std::filesystem::path media_path(media_file);
    if (!std::filesystem::exists(media_path, ec) || ec ||
        !std::filesystem::is_regular_file(media_path, ec) || ec) {
        std::cout << "screenshot-check.path=" << media_file << std::endl;
        std::cout << "screenshot-check.result=FAIL" << std::endl;
        return false;
    }

    auto pump_for = [](VideoPlayer& player, std::chrono::milliseconds duration) {
        bool entered_playback_loop = false;
        const auto deadline = std::chrono::steady_clock::now() + duration;
        while (std::chrono::steady_clock::now() < deadline &&
               (player.isPlaying() || player.isPaused())) {
            entered_playback_loop = true;
            player.pumpEvents();
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return entered_playback_loop;
    };

    VideoPlayer player;
    const bool open_ok = player.open(media_file);

    bool entered_playback_loop = false;
    bool paused_before_request = false;
    bool request_ok = false;
    bool captured = false;
    bool file_exists = false;
    bool image_valid = false;
    std::string screenshot_path;

    if (open_ok) {
        player.play();
        entered_playback_loop = pump_for(player, std::chrono::milliseconds(800));
        if (entered_playback_loop) {
            player.pause();
            paused_before_request = player.isPaused();
        }
        request_ok = player.requestScreenshot();
        if (request_ok) {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
            while (std::chrono::steady_clock::now() < deadline &&
                   (player.isPlaying() || player.isPaused())) {
                player.pumpEvents();
                if (player.consumeLastScreenshotPath(screenshot_path)) {
                    captured = true;
                    break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
        }
        player.stop();
        player.close();
    }

    if (!screenshot_path.empty()) {
        const std::filesystem::path path(screenshot_path);
        file_exists = std::filesystem::exists(path, ec) && !ec && std::filesystem::is_regular_file(path, ec) && !ec;
        if (file_exists) {
            std::ifstream input(path, std::ios::binary);
            std::string magic;
            std::string dimensions;
            std::string maximum;
            if (std::getline(input, magic) && std::getline(input, dimensions) && std::getline(input, maximum)) {
                std::istringstream size_input(dimensions);
                int width = 0;
                int height = 0;
                if (magic == "P6" && maximum == "255" && (size_input >> width >> height) &&
                    (size_input >> std::ws).eof() && width > 0 && height > 0) {
                    const auto payload_start = input.tellg();
                    const auto total_bytes = std::filesystem::file_size(path, ec);
                    const auto max_bytes = std::numeric_limits<std::uintmax_t>::max();
                    if (!ec && payload_start != std::streampos(-1) &&
                        static_cast<std::uintmax_t>(width) <= max_bytes / 3U / static_cast<std::uintmax_t>(height)) {
                        const auto expected_bytes = static_cast<std::uintmax_t>(width) * static_cast<std::uintmax_t>(height) * 3U;
                        const auto header_bytes = static_cast<std::uintmax_t>(static_cast<std::streamoff>(payload_start));
                        image_valid = total_bytes >= header_bytes && total_bytes - header_bytes == expected_bytes;
                    }
                }
            }
            if (!image_valid) {
                LOG_WARNING("[截图诊断][图片校验] 结果=失败；路径=" << screenshot_path
                            << "；原因=P6头、尺寸或像素载荷无效，或文件读取失败");
            } else {
                LOG_INFO("[截图诊断][图片校验] 结果=成功；路径=" << screenshot_path);
            }
        }
    }

    const bool result = open_ok &&
                         entered_playback_loop &&
                         paused_before_request &&
                         request_ok &&
                         captured &&
                         file_exists && image_valid;

    std::cout << "screenshot-check.path=" << media_file << std::endl;
    std::cout << "screenshot-check.open_ok=" << (open_ok ? "true" : "false") << std::endl;
    std::cout << "screenshot-check.entered_playback_loop=" << (entered_playback_loop ? "true" : "false") << std::endl;
    std::cout << "screenshot-check.paused_before_request=" << (paused_before_request ? "true" : "false") << std::endl;
    std::cout << "screenshot-check.request_ok=" << (request_ok ? "true" : "false") << std::endl;
    std::cout << "screenshot-check.captured=" << (captured ? "true" : "false") << std::endl;
    std::cout << "screenshot-check.file_exists=" << (file_exists ? "true" : "false") << std::endl;
    std::cout << "screenshot-check.output=" << screenshot_path << std::endl;
    std::cout << "screenshot-check.result=" << (result ? "PASS" : "FAIL") << std::endl;
    return result;
}

}