#include "dupli/gui/app_icon.hpp"

#include <wx/bitmap.h>

namespace dupli {
namespace gui {

namespace {

// 32x32 raster of data/dupli.svg: two overlapping pages on a rounded, gradient
// blue-to-teal square. XPM is compiled into the binary on purpose - a taskbar
// icon must be available even if the installed data directory is missing, and
// XPM needs no wxImage handler registration.
const char* const kAppIconXpm[] = {
    "32 32 11 1",
    ". c None",
    "a c #FFFFFF",
    "b c #D5E4F8",
    "c c #8FB4E4",
    "d c #2F5FAE",
    "e c #4884DA",
    "f c #437ED4",
    "g c #3E78CE",
    "h c #3879C4",
    "i c #3190B2",
    "j c #2AA79F",
    ".......eeeeeeeeeeeeeeeeee.......",
    "....eeeeeeeeeeeeeeeeeeeeeeee....",
    "...eeeeeeeeeeeeeeeeeeeeeeeeee...",
    "..eeeeeeeeeeeeeeeeeeeeeeeeeeee..",
    ".ffffffffffffffffffffffffffffff.",
    ".ffffffffffffffffffffffffffffff.",
    ".fffffffffffffffaaaaaafffffffff.",
    "ffffffffffffffaaaaaaaaaaffffffff",
    "ffffffffffffffaaaaaaaaaaffffffff",
    "fffffffffffccaaaaaaaaaaaafffffff",
    "gggggggggccbbaaaaaaaaaaaaggggggg",
    "gggggggggcbbbaaaaaaaaaaaaggggggg",
    "ggggggggcbbbbaaadddddaaaaggggggg",
    "ggggggggcbbbbaaaaaaaaaaaaggggggg",
    "ggggggggcbbbbaaaaaaaaaaaaggggggg",
    "ggggggggcbbbbaaadddddaaaaggggggg",
    "hhhhhhhhcbbbbaaaaaaaaaaaahhhhhhh",
    "hhhhhhhhcbbbbaaaaaaaaaaaahhhhhhh",
    "hhhhhhhhcbbbbaaadddddaaaahhhhhhh",
    "hhhhhhhhcbbbbaaaaaaaaaaaahhhhhhh",
    "hhhhhhhhcbbbbbaaaaaaaaaahhhhhhhh",
    "hhhhhhhhcbbbbbaaaaaaaaaahhhhhhhh",
    "iiiiiiiicbbbbbbbaaaaaaiiiiiiiiii",
    "iiiiiiiiicbbbbbbbbbciiiiiiiiiiii",
    "iiiiiiiiiccbbbbbbbcciiiiiiiiiiii",
    ".iiiiiiiiiiccccccciiiiiiiiiiiii.",
    ".iiiiiiiiiiiiiiiiiiiiiiiiiiiiii.",
    ".iiiiiiiiiiiiiiiiiiiiiiiiiiiiii.",
    "..jjjjjjjjjjjjjjjjjjjjjjjjjjjj..",
    "...jjjjjjjjjjjjjjjjjjjjjjjjjj...",
    "....jjjjjjjjjjjjjjjjjjjjjjjj....",
    ".......jjjjjjjjjjjjjjjjjj.......",
};

} // namespace

wxIcon app_icon() {
    wxBitmap bitmap(kAppIconXpm);
    wxIcon icon;
    icon.CopyFromBitmap(bitmap);
    return icon;
}

} // namespace gui
} // namespace dupli
