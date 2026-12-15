#pragma once

#include <wx/icon.h>

namespace dupli {
namespace gui {

/// The window/taskbar icon.
///
/// It is the same artwork as data/dupli.svg (installed for the Linux desktop
/// entry), rasterised to a 32x32 XPM so it needs no image handler or extra
/// dependency and works while the frame is being constructed.
wxIcon app_icon();

} // namespace gui
} // namespace dupli
