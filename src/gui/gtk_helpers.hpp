#pragma once

#include <utility>
#include <vector>

#include <gtkmm.h>

// Small compatibility and layout helpers shared by all gtkmm pages.
// Keeping the gtkmm 3 / gtkmm 4 differences here lets the feature code stay
// readable and makes new pages reuse the same behaviour.

namespace dupli::gui {

#if DUPLI_GTKMM_MAJOR >= 4
inline constexpr auto kAlignCenter = Gtk::Align::CENTER;
inline constexpr auto kAlignStart = Gtk::Align::START;
inline constexpr auto kAlignEnd = Gtk::Align::END;
inline constexpr auto kAlignFill = Gtk::Align::FILL;
inline constexpr auto kEllipsizeMiddle = Pango::EllipsizeMode::MIDDLE;
inline constexpr auto kFileChooserOpen = Gtk::FileChooser::Action::OPEN;
inline constexpr auto kFileChooserSave = Gtk::FileChooser::Action::SAVE;
inline constexpr auto kFileChooserSelectFolder = Gtk::FileChooser::Action::SELECT_FOLDER;
inline constexpr auto kJustifyCenter = Gtk::Justification::CENTER;
inline constexpr auto kOrientationHorizontal = Gtk::Orientation::HORIZONTAL;
inline constexpr auto kOrientationVertical = Gtk::Orientation::VERTICAL;
inline constexpr auto kPolicyAutomatic = Gtk::PolicyType::AUTOMATIC;
inline constexpr auto kSelectionNone = Gtk::SelectionMode::NONE;
inline constexpr auto kStackTransitionCrossfade = Gtk::StackTransitionType::CROSSFADE;
inline constexpr auto kStackTransitionNone = Gtk::StackTransitionType::NONE;
#else
inline constexpr auto kAlignCenter = Gtk::ALIGN_CENTER;
inline constexpr auto kAlignStart = Gtk::ALIGN_START;
inline constexpr auto kAlignEnd = Gtk::ALIGN_END;
inline constexpr auto kAlignFill = Gtk::ALIGN_FILL;
inline constexpr auto kEllipsizeMiddle = Pango::ELLIPSIZE_MIDDLE;
inline constexpr auto kFileChooserOpen = Gtk::FILE_CHOOSER_ACTION_OPEN;
inline constexpr auto kFileChooserSave = Gtk::FILE_CHOOSER_ACTION_SAVE;
inline constexpr auto kFileChooserSelectFolder = Gtk::FILE_CHOOSER_ACTION_SELECT_FOLDER;
inline constexpr auto kJustifyCenter = Gtk::JUSTIFY_CENTER;
inline constexpr auto kOrientationHorizontal = Gtk::ORIENTATION_HORIZONTAL;
inline constexpr auto kOrientationVertical = Gtk::ORIENTATION_VERTICAL;
inline constexpr auto kPolicyAutomatic = Gtk::POLICY_AUTOMATIC;
inline constexpr auto kSelectionNone = Gtk::SELECTION_NONE;
inline constexpr auto kStackTransitionCrossfade = Gtk::STACK_TRANSITION_TYPE_CROSSFADE;
inline constexpr auto kStackTransitionNone = Gtk::STACK_TRANSITION_TYPE_NONE;
#endif

// Creates a widget whose lifetime is controlled by its parent container.
// gtkmm 4 removed Gtk::manage() in favour of Gtk::make_managed(). Both
// versions release the widget when the container removes or destroys it.
#if DUPLI_GTKMM_MAJOR >= 4
template <typename Widget, typename... Args>
Widget& makeManaged(Args&&... args) {
    return *Gtk::make_managed<Widget>(std::forward<Args>(args)...);
}
#else
template <typename Widget, typename... Args>
Widget& makeManaged(Args&&... args) {
    return *Gtk::manage(new Widget(std::forward<Args>(args)...));
}
#endif

void addCssClass(Gtk::Widget& widget, const Glib::ustring& cssClass);
void removeCssClass(Gtk::Widget& widget, const Glib::ustring& cssClass);

// Adds a child to a vertical or horizontal box. The expand flag is supported
// on both gtkmm versions.
void appendToBox(Gtk::Box& box, Gtk::Widget& child, bool expand = false);

void applyPageMargins(Gtk::Widget& widget);
void applyCenteredPageLayout(Gtk::Widget& widget);

// Hides a widget before the window's first show_all_children() on gtkmm 3.
// Later calls to set_visible(true) still show it.
void setInitiallyHidden(Gtk::Widget& widget);

void setListBoxRowChild(Gtk::ListBoxRow& row, Gtk::Widget& child);

// Makes widgets created after the window is already visible appear on gtkmm 3.
// gtkmm 4 widgets are visible by default, so this is a no-op there.
void showWidgetTree(Gtk::Widget& widget);

void showDialog(Gtk::Window& window);
void hideWindow(Gtk::Window& window);

} // namespace dupli::gui
