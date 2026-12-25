#include "gui/gtk_helpers.hpp"

namespace dupli::gui {

void addCssClass(Gtk::Widget& widget, const Glib::ustring& cssClass) {
#if DUPLI_GTKMM_MAJOR >= 4
    widget.add_css_class(cssClass);
#else
    widget.get_style_context()->add_class(cssClass);
#endif
}

void removeCssClass(Gtk::Widget& widget, const Glib::ustring& cssClass) {
#if DUPLI_GTKMM_MAJOR >= 4
    widget.remove_css_class(cssClass);
#else
    widget.get_style_context()->remove_class(cssClass);
#endif
}

void appendToBox(Gtk::Box& box, Gtk::Widget& child, bool expand) {
#if DUPLI_GTKMM_MAJOR >= 4
    box.append(child);
    if (expand) {
        child.set_hexpand(true);
        child.set_vexpand(true);
    }
#else
    box.pack_start(child, expand, true, 0U);
#endif
}

void applyPageMargins(Gtk::Widget& widget) {
    widget.set_margin_start(16);
    widget.set_margin_end(16);
    widget.set_margin_top(12);
    widget.set_margin_bottom(12);
}

void applyCenteredPageLayout(Gtk::Widget& widget) {
    widget.set_hexpand(true);
    widget.set_vexpand(true);
    widget.set_halign(kAlignCenter);
    widget.set_valign(kAlignCenter);
    applyPageMargins(widget);
}

void setInitiallyHidden(Gtk::Widget& widget) {
#if DUPLI_GTKMM_MAJOR < 4
    widget.set_no_show_all(true);
#endif
    widget.set_visible(false);
}

void setListBoxRowChild(Gtk::ListBoxRow& row, Gtk::Widget& child) {
#if DUPLI_GTKMM_MAJOR >= 4
    row.set_child(child);
#else
    row.add(child);
#endif
}

void showWidgetTree(Gtk::Widget& widget) {
#if DUPLI_GTKMM_MAJOR < 4
    widget.show_all();
#else
    static_cast<void>(widget);
#endif
}

void showDialog(Gtk::Window& window) {
#if DUPLI_GTKMM_MAJOR >= 4
    window.present();
#else
    window.show_all_children();
    window.show();
#endif
}

void hideWindow(Gtk::Window& window) {
#if DUPLI_GTKMM_MAJOR >= 4
    window.set_visible(false);
#else
    window.hide();
#endif
}

} // namespace dupli::gui
