#include "dupli/gui/logger.hpp"
#include "dupli/gui/mainframe.hpp"

#include <wx/wx.h>

// Application entry point.
//
// Image decoding, resizing and video frame decoding are handled by OpenCV, so
// wxWidgets image handlers are intentionally not registered.
class DupliApp : public wxApp {
public:
    bool OnInit() override {
        // The application name becomes the window class on GTK, which is how a
        // taskbar panel matches a running window to its installed launcher and
        // therefore to the installed icon.
        SetAppName("dupli_gui");
        SetAppDisplayName("Duplicate Manager");
        // Instantiate the logger early so the default-enabled diagnostic log is
        // created and written to disk as soon as the program starts.
        dupli::gui::Logger::getInstance().log(dupli::gui::LogLevel::Info,
                                              "Duplicate Manager started");
        auto* frame = new dupli::gui::DupliMainFrame("Duplicate Manager");
        frame->Show(true);
        return true;
    }
};

wxIMPLEMENT_APP(DupliApp);
