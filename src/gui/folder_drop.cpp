#include "gui/folder_drop.hpp"

#include <memory>

#include <glib.h>

namespace dupli::gui {
namespace {

struct GFreeDeleter final {
    void operator()(gchar* value) const noexcept { g_free(value); }
};

struct GErrorDeleter final {
    void operator()(GError* value) const noexcept {
        if (value != nullptr) {
            g_error_free(value);
        }
    }
};

using GCharPtr = std::unique_ptr<gchar, GFreeDeleter>;
using GErrorPtr = std::unique_ptr<GError, GErrorDeleter>;

} // namespace

DroppedPaths pathsFromUriList(const std::vector<std::string>& uris) {
    DroppedPaths result;
    result.paths.reserve(uris.size());

    for (const std::string& uri : uris) {
        if (uri.empty()) {
            ++result.rejectedUris;
            continue;
        }

        // Use the GLib C API directly: glibmm 2.4's filename_from_uri wrapper
        // has a use-after-free in its hostname overload under ASan.
        gchar* rawHostname = nullptr;
        GError* rawError = nullptr;
        GCharPtr filename(g_filename_from_uri(uri.c_str(), &rawHostname, &rawError));
        GCharPtr hostname(rawHostname);
        GErrorPtr error(rawError);

        if (error || !filename) {
            ++result.rejectedUris;
            continue;
        }

        if (hostname && hostname.get()[0] != '\0' &&
            g_strcmp0(hostname.get(), "localhost") != 0) {
            ++result.rejectedUris;
            continue;
        }

        result.paths.emplace_back(filename.get());
    }

    return result;
}

} // namespace dupli::gui
