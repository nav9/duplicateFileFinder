#include "core/filesystem/file_preview.hpp"

#include <chrono>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <system_error>

#include "core/media/media_preview.hpp"

#if defined(__unix__) || defined(__APPLE__)
#include <fcntl.h>
#include <sys/stat.h>
#endif

namespace dupli {
namespace {

std::string formatDateTime(std::time_t timeValue) {
    if (timeValue <= 0) {
        return "Unknown";
    }
    std::tm local{};
#if defined(_WIN32)
    if (localtime_s(&local, &timeValue) != 0) {
        return "Unknown";
    }
#else
    if (localtime_r(&timeValue, &local) == nullptr) {
        return "Unknown";
    }
#endif
    std::ostringstream stream;
    stream << std::put_time(&local, "%Y-%m-%d %H:%M:%S");
    return stream.str();
}

#if defined(__unix__) || defined(__APPLE__)
std::string formatPermissions(mode_t mode) {
    std::string text;
    text += (mode & S_IRUSR) != 0 ? 'r' : '-';
    text += (mode & S_IWUSR) != 0 ? 'w' : '-';
    text += (mode & S_IXUSR) != 0 ? 'x' : '-';
    text += (mode & S_IRGRP) != 0 ? 'r' : '-';
    text += (mode & S_IWGRP) != 0 ? 'w' : '-';
    text += (mode & S_IXGRP) != 0 ? 'x' : '-';
    text += (mode & S_IROTH) != 0 ? 'r' : '-';
    text += (mode & S_IWOTH) != 0 ? 'w' : '-';
    text += (mode & S_IXOTH) != 0 ? 'x' : '-';
    return text;
}
#endif

bool isLikelyText(const std::string& content) {
    for (const char rawCharacter : content) {
        const unsigned char character = static_cast<unsigned char>(rawCharacter);
        if (character == 0U) {
            return false;
        }
        if (character < 0x09U || (character > 0x0DU && character < 0x20U)) {
            return false;
        }
    }
    return true;
}

} // namespace

FilePreview loadFilePreview(const std::filesystem::path& file, int maxDimension,
                            std::size_t maxTextBytes) {
    FilePreview preview;

    std::error_code statusError;
    if (file.empty() || !std::filesystem::is_regular_file(file, statusError) ||
        statusError) {
        preview.error = "The file does not exist or is not a regular file.";
        return preview;
    }

    // Text files have no control data in their first bytes. They are shown as
    // text without opening a media decoder.
    std::ifstream input(file, std::ios::binary);
    if (!input) {
        preview.error = "Cannot read the file.";
        return preview;
    }
    std::string content(maxTextBytes, '\0');
    if (maxTextBytes > 0U) {
        input.read(content.data(), static_cast<std::streamsize>(maxTextBytes));
        content.resize(static_cast<std::size_t>(input.gcount()));
    } else {
        content.clear();
    }
    if (content.size() == maxTextBytes && maxTextBytes > 0U) {
        char extra = '\0';
        if (input.get(extra)) {
            preview.truncated = true;
        }
    }
    if (isLikelyText(content)) {
        preview.kind = FilePreviewKind::Text;
        preview.ok = true;
        preview.text = content;
        return preview;
    }

    // Other files are decoded as images or videos with OpenCV.
    const MediaPreview media = loadMediaPreview(file, maxDimension);
    if (media.ok) {
        preview.kind = media.isVideo ? FilePreviewKind::Video : FilePreviewKind::Image;
        preview.ok = true;
        preview.width = media.width;
        preview.height = media.height;
        preview.sourceWidth = media.sourceWidth;
        preview.sourceHeight = media.sourceHeight;
        preview.rgb = media.rgb;
        return preview;
    }
    preview.error = "No preview is available for this file type.";
    return preview;
}

FileDetails readFileDetails(const std::filesystem::path& path) {
    FileDetails details;
    details.path = path;
    details.created = "Unknown";
    details.modified = "Unknown";
    details.permissions = "Unknown";

    std::error_code statusError;
    const std::filesystem::file_status status = std::filesystem::status(path, statusError);
    if (statusError || !std::filesystem::exists(status)) {
        return details;
    }
    details.isDirectory = std::filesystem::is_directory(status);
    if (!details.isDirectory) {
        std::error_code sizeError;
        const std::uintmax_t size = std::filesystem::file_size(path, sizeError);
        if (!sizeError) {
            details.size = static_cast<std::uint64_t>(size);
        }
    }

#if defined(__unix__) || defined(__APPLE__)
    struct stat info {};
    if (::stat(path.c_str(), &info) != 0) {
        return details;
    }
    details.size = info.st_size >= 0 ? static_cast<std::uint64_t>(info.st_size) : 0U;
    details.modified = formatDateTime(info.st_mtime);
    details.permissions = formatPermissions(info.st_mode);
#if defined(__APPLE__)
    details.created = formatDateTime(info.st_birthtimespec.tv_sec);
#elif defined(__linux__)
    bool hasBirthTime = false;
    struct statx extended {};
    if (::statx(AT_FDCWD, path.c_str(), 0, STATX_BTIME, &extended) == 0 &&
        (extended.stx_mask & STATX_BTIME) != 0U && extended.stx_btime.tv_sec > 0) {
        details.created = formatDateTime(static_cast<std::time_t>(extended.stx_btime.tv_sec));
        hasBirthTime = !details.created.empty() && details.created != "Unknown";
    }
    if (!hasBirthTime) {
        // Not every file system records the creation time. The last status
        // change time is the nearest value the system provides.
        details.created = formatDateTime(info.st_ctime);
    }
#endif
#else
    std::error_code timeError;
    const auto writeTime = std::filesystem::last_write_time(path, timeError);
    if (!timeError) {
        const auto systemTime = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
            writeTime - std::filesystem::file_time_type::clock::now() +
            std::chrono::system_clock::now());
        details.modified = formatDateTime(std::chrono::system_clock::to_time_t(systemTime));
    }
#endif
    return details;
}

} // namespace dupli
