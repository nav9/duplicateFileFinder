#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace dupli::gui {

struct DroppedPaths final {
    std::vector<std::filesystem::path> paths;
    std::size_t rejectedUris{0};
};

// Converts a text/uri-list payload from a drag-and-drop operation into local
// paths. Non-file URIs, remote-host URIs and malformed URIs are counted in
// rejectedUris and do not stop the other URIs from being processed.
[[nodiscard]] DroppedPaths pathsFromUriList(const std::vector<std::string>& uris);

} // namespace dupli::gui
