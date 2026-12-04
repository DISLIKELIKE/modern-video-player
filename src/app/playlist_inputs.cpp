#include "app/playlist_inputs.h"

#include <algorithm>
#include <cctype>
#include <cwctype>
#include <system_error>
#include <utility>

namespace vp::app {

namespace {

bool isAsciiDigit(wchar_t ch) {
    return ch >= L'0' && ch <= L'9';
}

wchar_t lowerWide(wchar_t ch) {
    return static_cast<wchar_t>(std::towlower(static_cast<wint_t>(ch)));
}

bool equalsIgnoreCaseWide(const std::wstring& lhs, const std::wstring& rhs) {
    return lhs.size() == rhs.size() &&
           std::equal(lhs.begin(), lhs.end(), rhs.begin(), [](wchar_t a, wchar_t b) {
               return lowerWide(a) == lowerWide(b);
           });
}

bool isFolderMediaExtension(const std::wstring& extension) {
    static const wchar_t* const kExtensions[] = {
        L".mp4", L".mkv", L".avi", L".mov", L".webm", L".flv", L".ts", L".m2ts", L".wmv", L".m4v"};
    return std::any_of(std::begin(kExtensions), std::end(kExtensions), [&](const wchar_t* candidate) {
        return equalsIgnoreCaseWide(extension, candidate);
    });
}

// Digit runs compare by numeric value, other characters case-insensitively; full compare breaks ties.
int naturalCompare(const std::wstring& a, const std::wstring& b) {
    size_t i = 0;
    size_t j = 0;
    while (i < a.size() && j < b.size()) {
        if (isAsciiDigit(a[i]) && isAsciiDigit(b[j])) {
            size_t end_a = i;
            while (end_a < a.size() && isAsciiDigit(a[end_a])) {
                ++end_a;
            }
            size_t end_b = j;
            while (end_b < b.size() && isAsciiDigit(b[end_b])) {
                ++end_b;
            }
            size_t start_a = i;
            while (start_a + 1 < end_a && a[start_a] == L'0') {
                ++start_a;
            }
            size_t start_b = j;
            while (start_b + 1 < end_b && b[start_b] == L'0') {
                ++start_b;
            }
            const size_t length_a = end_a - start_a;
            const size_t length_b = end_b - start_b;
            if (length_a != length_b) {
                return length_a < length_b ? -1 : 1;
            }
            const int digits = a.compare(start_a, length_a, b, start_b, length_b);
            if (digits != 0) {
                return digits < 0 ? -1 : 1;
            }
            i = end_a;
            j = end_b;
            continue;
        }
        const wchar_t lower_a = lowerWide(a[i]);
        const wchar_t lower_b = lowerWide(b[j]);
        if (lower_a != lower_b) {
            return lower_a < lower_b ? -1 : 1;
        }
        ++i;
        ++j;
    }
    if (i < a.size()) {
        return 1;
    }
    if (j < b.size()) {
        return -1;
    }
    const int tie = a.compare(b);
    return tie < 0 ? -1 : (tie > 0 ? 1 : 0);
}

playlist::PlaylistItem itemFromPath(const std::filesystem::path& path) {
    playlist::PlaylistItem item{};
    item.uri = path.u8string();
    item.title = path.filename().u8string();
    return item;
}

}  // namespace

std::filesystem::path pathFromUtf8(const std::string& utf8_path) {
    return std::filesystem::u8path(utf8_path);
}

playlist::PlaylistManager buildPlaylistFromInputs(const std::vector<std::string>& media_inputs) {
    playlist::PlaylistManager manager;
    if (media_inputs.size() == 1) {
        const auto& single_arg = media_inputs.front();
        std::string extension = pathFromUtf8(single_arg).extension().u8string();
        std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char character) {
            return static_cast<char>(std::tolower(character));
        });
        if (extension == ".m3u8" && manager.loadM3U8(single_arg)) {
            return manager;
        }
    }
    for (const auto& media_input : media_inputs) {
        playlist::PlaylistItem item{};
        item.uri = media_input;
        const auto title = pathFromUtf8(item.uri).filename().u8string();
        item.title = title.empty() ? item.uri : title;
        manager.addItem(std::move(item));
    }
    return manager;
}

std::optional<FolderPlaylist> buildFolderPlaylist(const std::string& utf8_media_path, std::string* failure_reason) {
    const auto fail = [&](const std::string& reason) -> std::optional<FolderPlaylist> {
        if (failure_reason) {
            *failure_reason = reason;
        }
        return std::nullopt;
    };
    if (utf8_media_path.empty() || utf8_media_path.find("://") != std::string::npos) {
        return fail("not-local-file");
    }
    std::error_code ec;
    const std::filesystem::path input = pathFromUtf8(utf8_media_path);
    if (!std::filesystem::is_regular_file(input, ec) || ec) {
        return fail("not-regular-file ec=" + std::to_string(ec.value()));
    }
    if (!isFolderMediaExtension(input.extension().wstring())) {
        return fail("extension-not-in-folder-list");
    }
    const std::filesystem::path absolute_input = std::filesystem::absolute(input, ec);
    if (ec) {
        return fail("absolute-failed ec=" + std::to_string(ec.value()));
    }

    std::vector<std::filesystem::path> entries;
    std::filesystem::directory_iterator it(absolute_input.parent_path(), ec);
    for (const std::filesystem::directory_iterator end; !ec && it != end; it.increment(ec)) {
        std::error_code type_ec;
        if (!it->is_regular_file(type_ec) || type_ec) {
            continue;
        }
        if (isFolderMediaExtension(it->path().extension().wstring())) {
            entries.push_back(it->path());
        }
    }
    if (ec) {
        return fail("directory-iteration-failed ec=" + std::to_string(ec.value()));
    }
    std::sort(entries.begin(), entries.end(), [](const std::filesystem::path& lhs, const std::filesystem::path& rhs) {
        return naturalCompare(lhs.filename().wstring(), rhs.filename().wstring()) < 0;
    });

    FolderPlaylist result;
    const std::wstring input_name = absolute_input.filename().wstring();
    bool input_found = false;
    for (const std::filesystem::path& entry : entries) {
        if (!input_found && equalsIgnoreCaseWide(entry.filename().wstring(), input_name)) {
            result.start_index = result.manager.size();
            input_found = true;
        }
        result.manager.addItem(itemFromPath(entry));
    }
    if (!input_found) {
        return fail("input-not-in-folder-list entries=" + std::to_string(entries.size()));
    }
    return result;
}

}
