#include "gt4r/menu/wide_page.h"

#include <algorithm>
#include <cmath>

namespace gt4r::menu {

namespace {

using script::Value;

void number(LiveWidget& w, const char* name, float v) { w.set_property(name, Value::number(v)); }

// Gran Turismo mode's map: a window of 640 x 440 on a map of 1440 x 1080.
void mark_map(LiveWidget& page) {
    if (page.name != "TopRoot") return;
    const std::shared_ptr<LiveWidget> window = page.child("ScrollWindow"), clip = window ? window->child("clip") : nullptr,
                                      space = clip ? clip->child("space") : nullptr;
    if (!space) return;
    const std::optional<Rect> frame = window->data.rect("geometry"), view = clip->data.rect("geometry"), whole = space->data.rect("geometry");
    if (!frame || !view || !whole || frame->x != 0 || frame->w != 640 || view->w != 640 || whole->w <= 640) return;
    number(page, "wide_page", (whole->w - 640) / 2);
    number(*window, "wide_x", -1), number(*window, "wide_w", 2);
    number(*clip, "wide_w", 2);
}

// The strip along the top of Gran Turismo mode's pages (`Common`, which the scripts put on each in turn): on the map from side to
// side, the money, the car and the date at its right end. (The scripts place the car's name by the money's place.)
void mark_header(LiveWidget& header) {
    if (header.data.has("wide_w")) return;
    number(header, "wide_x", -1), number(header, "wide_w", 2);
    for (const char* name : {"Money", "Car", "DateUS", "DateJP", "Memorycard"})
        if (const std::shared_ptr<LiveWidget> w = header.child(name)) number(*w, "wide_x", 2);
}
std::shared_ptr<LiveWidget> header_of(const LiveWidget& page) {
    const std::shared_ptr<LiveWidget> common = page.child("Common");
    return common ? common->child("Header") : nullptr;
}

void fit(LiveWidget& w, float side) {
    const float x = w.data.number("wide_x"), width = w.data.number("wide_w");
    if (x != 0 || width != 0) {
        // (What it already took is kept with it: a copy of a widget laid out wide is one too.)
        if (const float more = side - w.data.number("wide_done"); std::fabs(more) > 0.001f) {
            if (const std::optional<Rect> g = w.data.rect("geometry")) {
                if (x != 0) number(w, "x", g->x + x * more);
                if (width != 0) {
                    const float now = g->w + width * more;
                    number(w, "w", now);
                    // (A face takes its share of its parent's new size, packing.cpp: here each says itself how it follows.)
                    for (const std::shared_ptr<LiveWidget>& c : w.children)
                        if (c->data.has("pack_pw")) number(*c, "pack_pw", now);
                }
            }
            number(w, "wide_done", side);
        }
    }
    for (const std::shared_ptr<LiveWidget>& c : w.children) fit(*c, side);
    // A list box's rows, and what they are copied from.
    if (w.list_template) {
        fit(*w.list_template, side);
        if (const std::optional<Rect> g = w.list_template->data.rect("geometry"); g && g->w != w.item_w) {
            for (LiveWidget::ListItem& item : w.list_items) item.w += g->w - w.item_w;
            w.item_w = g->w;
        }
    }
    for (LiveWidget::ListItem& item : w.list_items) {
        if (item.widget) fit(*item.widget, side);
        if (item.drawn) fit(*item.drawn, side);
    }
}

} // namespace

void fit_wide(LiveWidget& page, float side) {
    if (!page.data.has("wide_page") && side > 0) mark_map(page);
    if (!page.data.has("wide_page")) {
        // (The strip as the map had it, on another page now.)
        if (const std::shared_ptr<LiveWidget> header = header_of(page); header && header->data.number("wide_done") != 0) fit(*header, 0);
        return;
    }
    if (page.name == "TopRoot")
        if (const std::shared_ptr<LiveWidget> header = header_of(page)) mark_header(*header);
    side = std::clamp(side, 0.0f, std::max(page.data.number("wide_page"), 0.0f));
    if (side != wide_side(page)) number(page, "wide_side", side);
    fit(page, side);
}

} // namespace gt4r::menu
