// functions/UI_definitions.lua
#include "game/ui_definitions.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

#include "core/lua_sort.h"
#include "engine/controller.h"
#include "engine/event.h"
#include "engine/particles.h"
#include "engine/sprite.h"
#include "engine/text.h"
#include "engine/ui.h"
#include "game/button_callbacks.h"
#include "game/card.h"
#include "game/functions.h"
#include "game/card_ui.h"
#include "game/g.h"

namespace vl {

namespace {
inline Value fld(const Value &t, const char *k) { return t.get(Value(intern(k))); }
// {n = uit, config = {...}, nodes = {...}}
Value node(int uit, TableRef config, TableRef nodes = nullptr) {
    TableRef t = vl::T({{"n", (double)uit}, {"config", Value(config)}});
    if (nodes) t->set("nodes", Value(nodes));
    return Value(t);
}
Value col(const char *name) { return G.colour(name); }
Value ui_col(const char *name) { return fld(G.colour("UI"), name); }
Value obj(Object *o) { return Value(o); }
Sprite *icon_sprite(float w, float h, float x, float y) {
    SpritePos p;
    p.x = x;
    p.y = y;
    Sprite *s = new Sprite(0, 0, w, h, &G.ASSET_ATLAS["icons"], p);
    s->states.drag.can = false;
    return s;
}

// Vitalatro, large menus: the settings as rows (label left, control right) with larger text, instead
// of each label above its control (the panel is as tall as the screen, so its text stayed small)
constexpr double kRowLabelW = 5.6, kRowCtrlW = 4.4, kRowLabelScale = 0.5;
// a label too long for one line (more than `split` bytes) goes on two, split at the space nearest
// its middle
TableRef label_lines(const Value &label, double scale, double maxw = kRowLabelW, const char *align = "cl", size_t split = 24,
                     const Value &colour = Value()) {
    std::string t = label.to_string();
    TableRef rows = new_table();
    auto line = [&](const std::string &x) {
        rows->push(node(UIT_R, vl::T({{"align", align}, {"maxw", maxw}}),
                        A({node(UIT_T, vl::T({{"text", Value(x)}, {"scale", scale}, {"colour", colour.truthy() ? colour : ui_col("TEXT_LIGHT")}, {"shadow", true}}))})));
    };
    size_t cut = std::string::npos;
    if (t.size() > split)
        for (size_t i = 0; i < t.size(); i++)
            if (t[i] == ' ' && (cut == std::string::npos || std::abs((int)i - (int)t.size() / 2) < std::abs((int)cut - (int)t.size() / 2))) cut = i;
    if (cut == std::string::npos) line(t);
    else line(t.substr(0, cut)), line(t.substr(cut + 1));
    return rows;
}

// ------------------------------------------------------------------ Vitalatro: the layout variants
// G.ui_variant(screen): 0 classic, 1 "A" (the Vita menus), 2 "B" one column / XL, 3 "C" tabs / pages,
// 4 "D" list + detail. The helpers below build the variants' paged areas and detail panes.
int uv(const char *screen) { return G.ui_variant(screen); }
// the collection page of a kind of card (Planet and Spectral share the Tarot page's layout; Seal and
// Edition the Enhanced one's)
const char *coll_screen(const std::string &kind) {
    if (kind == "Joker") return "collection_jokers";
    if (kind == "Voucher") return "collection_vouchers";
    if (kind == "Booster") return "collection_boosters";
    if (kind == "Seal" || kind == "Edition" || kind == "Enhanced") return "collection_enhancements";
    return "collection_tarots";
}
bool lang_es() { return G.LANG && G.LANG->key.compare(0, 2, "es") == 0; }
// (texts with no localization: Spanish for the es_* languages, English otherwise)
Value tr(const char *es, const char *en) { return Value(lang_es() ? es : en); }
Value xy0() { return Value(vl::T({{"x", 0}, {"y", 0}})); }
Value tnode(const Value &s, double scale, const Value &colour = Value(), bool shadow = true) {
    return node(UIT_T, vl::T({{"text", s}, {"scale", scale}, {"colour", colour.truthy() ? colour : ui_col("TEXT_LIGHT")}, {"shadow", shadow}}));
}
UIBox *overlay_box() { return dynamic_cast<UIBox *>(G.OVERLAY_MENU.get()); }

// greedy word wrap at `width` characters (UTF-8 aware enough: counts code points)
std::vector<std::string> wrap_text(const std::string &s, size_t width) {
    auto cps = [](const std::string &x) {
        size_t n = 0;
        for (unsigned char c : x) n += (c & 0xC0) != 0x80;
        return n;
    };
    std::vector<std::string> lines;
    std::string cur, word;
    auto flush_word = [&] {
        if (word.empty()) return;
        if (!cur.empty() && cps(cur) + 1 + cps(word) > width) lines.push_back(cur), cur.clear();
        cur += (cur.empty() ? "" : " ") + word;
        word.clear();
    };
    for (char c : s) {
        if (c == ' ' || c == '\n') {
            flush_word();
            if (c == '\n' && !cur.empty()) lines.push_back(cur), cur.clear();
        } else {
            word += c;
        }
    }
    flush_word();
    if (!cur.empty()) lines.push_back(cur);
    return lines;
}
// a paragraph: the text wrapped at `width` characters, one row per line
Value paragraph(const std::string &s, size_t width, double scale, const Value &colour = Value(), const char *align = "cm") {
    TableRef rows = new_table();
    for (auto &l : wrap_text(s, width)) rows->push(node(UIT_R, vl::T({{"align", align}, {"padding", 0.02}}), A({tnode(Value(l), scale, colour)})));
    return node(UIT_R, vl::T({{"align", align}}), A({node(UIT_C, vl::T({{"align", align}}), rows)}));
}

// every size in a definition times k (text scale, min/max sizes, padding, the button pips)
void scale_tree(const Value &n_, double k) {
    Table *n = n_.table();
    if (!n) return;
    if (Table *cfg = n->get(K("config")).table()) {
        for (const char *key : {"scale", "minw", "minh", "maxw", "maxh", "padding", "w", "h"}) {
            Value v = cfg->get(Value(intern(key)));
            if (v.is_num()) cfg->set(Value(intern(key)), v.num() * k);
        }
    }
    if (Table *nodes = n->get(K("nodes")).table())
        for (int i = 1; i <= nodes->len(); i++) scale_tree(nodes->get(i), k);
}

// the size a definition lays out to (built and thrown away: only for plain text/box trees)
XY measure(const TableRef &def) {
    UIBox *b = new UIBox(def, vl::T({{"offset", xy0()}}));
    XY r{b->T->w, b->T->h};
    b->remove();
    return r;
}

// the UIBox inside the UIT_O `holder` replaced by one built from def (as change_tab does)
void replace_object(UIElement *holder, const TableRef &def) {
    if (!holder || !def) return;
    if (Node *old = holder->config->get(K("object")).as<Node>()) old->remove();
    UIBox *box = new UIBox(def, vl::T({{"offset", xy0()}, {"parent", Value((Object *)holder)}, {"type", "cm"}}));
    holder->config->set("object", Value((Object *)box));
    holder->box->recalculate();
}

void each_uie(Node *n, const std::function<void(UIElement *)> &f) {
    n->children.each([&](Str *, Node *c) {
        if (auto *u = dynamic_cast<UIElement *>(c)) {
            f(u);
            each_uie(u, f);
        }
    });
}

using PageFn = std::function<TableRef(int)>;
Value page_fn(PageFn f) {
    return Value((Object *)new Func([f](const Value &p) { return Value(f(p.is_num() ? (int)p.num() : 1)); }));
}
TableRef root_of(TableRef nodes, double padding = 0.05) {
    return TableRef(node(UIT_ROOT, vl::T({{"align", "cm"}, {"padding", padding}, {"colour", col("CLEAR")}}), nodes).table());
}

// a paged area: the holder (UIT_O `id`) shows page 1 of build; pager_cycle switches its pages
Value pager_holder(const char *id, const PageFn &build, double minw = 0, double minh = 0, int first = 1) {
    UIBox *b = new UIBox(build(first), vl::T({{"offset", xy0()}}));
    return node(UIT_R, vl::T({{"align", "cm"}, {"minw", minw}, {"minh", minh}, {"no_fill", true}}),
                A({node(UIT_O, vl::T({{"id", id}, {"object", obj(b)}}))}));
}
Value pager_cycle(const char *id, int pages, const PageFn &build, double w = 4, double scale = 1, TableRef labels = nullptr,
                  bool shoulders = false, int first = 1) {
    TableRef opts = labels;
    if (!opts) {
        opts = new_table();
        for (int i = 1; i <= pages; i++)
            opts->push(Value(localize("k_page").to_string() + " " + std::to_string(i) + "/" + std::to_string(pages)));
    }
    return Value(create_option_cycle(vl::T({{"options", Value(opts)},
                                            {"w", w},
                                            {"scale", scale},
                                            {"text_scale", 0.62 / scale},
                                            {"current_option", first},
                                            {"colour", col("RED")},
                                            {"no_pips", true},
                                            {"cycle_shoulders", shoulders},
                                            {"opt_callback", "vl_page"},
                                            {"vl_holder", id},
                                            {"vl_build", page_fn(build)},
                                            {"focus_args", Value(vl::T({{"nav", "wide"}}))}})));
}

// list + detail: a list item shows its detail (detail(arg)) in the holder UIT_O `holder` when it is
// focused (controller) or hovered (touch / mouse), or pressed when it has no action of its own
bool using_controller() { return G.CONTROLLER && G.CONTROLLER->HID.controller; }
void show_detail(UIElement *e) {
    UIBox *o = overlay_box();
    Value hid = e->config->get(K("vl_holder"));
    UIElement *h = o && hid.is_str() ? o->get_UIE_by_ID(hid.str()) : nullptr;
    Func *f = e->config->get(K("vl_detail")).as<Func>();
    if (!h || !f) return;
    each_uie(e->box->UIRoot.get(), [&](UIElement *u) {
        if (u != e && u->config->get(K("vl_holder")) == hid) u->config->set(K("chosen"), false);
    });
    e->config->set(K("chosen"), "vert");
    Controller::NoSnap keep_focus(*G.CONTROLLER);
    replace_object(h, TableRef(f->call(e->config->get(K("vl_arg"))).table()));
}
Value detail_fn(std::function<TableRef(const Value &)> f) {
    return Value((Object *)new Func([f](const Value &a) { return Value(f(a)); }));
}
// one item of the list: label nodes inside a button; action = its own button (nil: picks the detail)
Value detail_item(const char *holder, const Value &detail, const Value &arg, TableRef label_nodes, const Value &action, double minw, double minh,
                  const Value &colour, bool chosen, bool snap = false, const TableRef &extra = nullptr) {
    Value item = node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.03}}),
                A({node(UIT_C, vl::T({{"align", "cm"},
                                      {"minw", minw},
                                      {"maxw", minw},
                                      {"minh", minh},
                                      {"padding", 0.06},
                                      {"r", 0.1},
                                      {"hover", true},
                                      {"shadow", true},
                                      {"colour", colour},
                                      {"button", action.truthy() ? action : Value("vl_detail_pick")},
                                      {"func", "vl_detail_focus"},
                                      {"vl_holder", holder},
                                      {"vl_detail", detail},
                                      {"vl_arg", arg},
                                      {"chosen", chosen ? Value("vert") : Value()},
                                      {"focus_args", snap ? Value(vl::T({{"snap_to", true}})) : Value()}}),
                        label_nodes)}));
    if (extra) {
        Table *cfg = item.get(K("nodes")).get(1).get(K("config")).table();
        extra->each([&](const Value &k, const Value &v) { cfg->set(k, v); });
    }
    return item;
}
// the detail pane: a fixed-size dark box holding the UIT_O `holder` (first: its first contents)
Value detail_pane(const char *holder, const TableRef &first, double minw, double minh, const Value &func = Value()) {
    UIBox *b = new UIBox(first, vl::T({{"offset", xy0()}}));
    return node(UIT_C, vl::T({{"align", "cm"}, {"minw", minw}, {"minh", minh}, {"r", 0.1}, {"padding", 0.1}, {"colour", col("BLACK")}, {"emboss", 0.05}}),
                A({node(UIT_O, vl::T({{"id", holder}, {"object", obj(b)}, {"func", func}}))}));
}

// a collection card's description (its hover popup) for a detail pane: the side notes (a sticker's,
// a keyword's), which the popup opens at run time beside it, laid out with it instead (under it, or
// beside it when `beside`) so that the whole is measured and scaled together
TableRef card_popup_def(Card *card, bool beside) {
    card->ability_UIBox_table = card->generate_UIBox_ability_table();
    TableRef def = card_h_popup(card);
    if (!def) return nullptr;
    Table *colnode = def->get(K("nodes")).get(1).table();
    Table *cfg = colnode ? colnode->get(K("config")).table() : nullptr;
    if (!cfg) return def;
    Value infos = cfg->get(K("ref_table"));
    cfg->set("func", Value());
    cfg->set("ref_table", Value());
    if (Table *ib = infos.table()) {
        TableRef parts = A({colnode->get(K("nodes")).get(1)});
        for (int i = 1; i <= ib->len(); i++) parts->push(ib->get(i));
        if (beside) {
            TableRef cols = new_table();
            for (int i = 1; i <= parts->len(); i++) cols->push(node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.05}}), A({parts->get(i)})));
            colnode->set("n", (double)UIT_R);
            colnode->set("nodes", Value(cols));
        } else {
            TableRef rows = new_table();
            for (int i = 1; i <= parts->len(); i++) rows->push(node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.04}}), A({parts->get(i)})));
            colnode->set("nodes", Value(rows));
        }
    }
    return def;
}
// that description as large as fits a W x H pane (at most kmax times its size)
TableRef card_detail_def(Card *card, double kmax, double W, double H, bool beside) {
    TableRef def = card_popup_def(card, beside);
    if (!def) return root_of(A({}));
    XY sz = measure(def);
    const double k = std::min({kmax, W / std::max(0.1, (double)sz.x), H / std::max(0.1, (double)sz.y)});
    def = card_popup_def(card, beside);  // (measuring built a box from that one: afresh)
    scale_tree(Value(def), k);
    if (card->children.get("alert") && !fld(card->config->get(K("center")), "alerted").truthy()) {
        card->config->get(K("center")).table()->set("alerted", true);
        G.save_progress();
    }
    return def;
}

void ensure_variant_funcs() {
    static bool done = false;
    if (done) return;
    done = true;
    G.FUNCS_T["vl_page"] = [](const TableRef &a) {
        Value cc = a ? a->get(K("cycle_config")) : Value();
        UIBox *o = overlay_box();
        Value hid = fld(cc, "vl_holder");
        Func *f = fld(cc, "vl_build").as<Func>();
        if (!o || !f || !hid.is_str()) return;
        if (UIElement *h = o->get_UIE_by_ID(hid.str())) replace_object(h, TableRef(f->call(a->get(K("to_key"))).table()));
    };
    G.FUNCS["vl_detail_pick"] = [](UIElement *e) { show_detail(e); };
    G.FUNCS["vl_detail_focus"] = [](UIElement *e) {
        const bool on = using_controller() ? e->states.focus.is : e->states.hover.is;
        if (on && !e->config->get(K("chosen")).truthy()) show_detail(e);
    };
    // on a detail holder: shows the focused / hovered collection card's description
    G.FUNCS["vl_card_detail"] = [](UIElement *h) {
        Card *pick = nullptr;
        const bool ctrl = using_controller();
        for (auto &a : G.your_collection)
            for (auto &c : a->cards)
                if (ctrl ? c->states.focus.is : c->states.hover.is) pick = c.get();
        if (!pick || h->config->get(K("vl_card")).as<Card>() == pick) return;
        h->config->set("vl_card", Value((Object *)pick));
        Controller::NoSnap keep_focus(*G.CONTROLLER);
        replace_object(h, card_detail_def(pick, h->config->get(K("vl_k")).num(), h->config->get(K("vl_w")).num(), h->config->get(K("vl_h")).num(),
                                          h->config->get(K("vl_beside")).truthy()));
    };
}
}  // namespace

// create_popup_UIBox_tooltip(tooltip): {title, text = {lines or {ref_table, ref_value}}, filler = {func, args}}
TableRef create_popup_UIBox_tooltip(const Value &tooltip) {
    // (Vitalatro, the layout variants: the text larger; B 1.3x, C and D 1.2x)
    // (whose: the run's HUD, outside the menus; the menus' tooltips keep A's size)
    const int var = G.ui_variant(G.STAGE == RUN && !G.OVERLAY_MENU ? "hand" : "tooltip");
    const double tk = var == 2 ? 1.3 : var >= 3 ? 1.2 : 1;
    TableRef rows = new_table();
    const Value title = fld(tooltip, "title");
    if (title.truthy())
        rows->push(node(UIT_R, vl::T({{"align", "cm"}}),
                        A({node(UIT_C, vl::T({{"align", "cm"}}), A({node(UIT_T, vl::T({{"text", title}, {"colour", ui_col("TEXT_DARK")}, {"scale", 0.4 * tk}}))}))})));
    if (Table *text = fld(tooltip, "text").table())
        for (int i = 1; i <= text->len(); i++) {
            const Value line = text->get(i);
            TableRef cfg = line.is_table() ? vl::T({{"ref_table", fld(line, "ref_table")}, {"ref_value", fld(line, "ref_value")}})
                                           : vl::T({{"text", line}});
            cfg->set("colour", ui_col("TEXT_DARK"));
            cfg->set("scale", 0.4 * tk);
            rows->push(node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.03}}), A({node(UIT_T, cfg)})));
        }
    const Value filler = fld(tooltip, "filler");
    if (Func *f = fld(filler, "func").as<Func>()) rows->push(f->call(fld(filler, "args")));
    return TableRef(node(UIT_ROOT, vl::T({{"align", "cm"}, {"padding", 0.05}, {"r", 0.1}, {"colour", col("RED")}, {"emboss", 0.05}}),
                         A({node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.05}, {"r", 0.1}, {"colour", col("WHITE")}, {"emboss", 0.05}}), rows)}))
                        .table());
}


TableRef create_UIBox_notify_alert(const Value &achievement, const Value &type, bool from_left) {
    Value c = G.P_CENTERS->get(achievement);
    const char *an = type.equals("Joker") ? "Joker" : type.equals("Voucher") ? "Voucher" : type.equals("Back") ? "centers" : "icons";
    Atlas *atlas = &G.ASSET_ATLAS[an];
    SpritePos p;
    if (c.truthy()) {
        p.x = (float)fld(fld(c, "pos"), "x").num();
        p.y = (float)fld(fld(c, "pos"), "y").num();
    } else {
        p.x = 3;
        p.y = 0;
    }
    Sprite *t_s = new Sprite(0, 0, 1.5f * (atlas->px / atlas->py), 1.5f, atlas, p);
    t_s->states.drag.can = false;
    t_s->states.hover.can = false;
    t_s->states.collide.can = false;

    Value subtext = type.equals("achievement") ? localize("k_achievement")
                    : type.equals("Joker")     ? localize("k_joker")
                    : type.equals("Voucher")   ? localize("k_voucher")
                    : type.equals("Back")      ? localize("k_deck")
                                               : Value("ERROR");
    if (achievement.equals("b_challenge")) subtext = localize("k_challenges");
    Value name = type.equals("achievement") ? localize(achievement.str(), "achievement_names") : Value("ERROR");
    const char *al = from_left ? "cr" : "cl";
    // (Vitalatro, the layout variants: the texts larger; B 1.3x, C and D 1.2x)
    const int var = G.ui_variant("notify_alert");
    const double tk = var == 2 ? 1.3 : var >= 3 ? 1.2 : 1;
    auto text = [tk](const Value &s, double scale, const Value &colour) {
        return node(UIT_T, vl::T({{"text", s}, {"scale", scale * tk}, {"colour", colour}, {"shadow", true}}));
    };
    Value body = !type.equals("achievement")
                     ? node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.04}}),
                            A({node(UIT_R, vl::T({{"align", "cm"}, {"maxw", 3.4}}), A({text(subtext, 0.5, col("FILTER"))})),
                               node(UIT_R, vl::T({{"align", "cm"}, {"maxw", 3.4}}), A({text(localize("k_unlocked_ex"), 0.35, col("FILTER"))}))}))
                     : node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.04}}),
                            A({node(UIT_R, vl::T({{"align", "cm"}, {"maxw", 3.4}, {"padding", 0.1}}), A({text(name, 0.4, ui_col("TEXT_LIGHT"))})),
                               node(UIT_R, vl::T({{"align", "cm"}, {"maxw", 3.4}}), A({text(subtext, 0.3, col("FILTER"))})),
                               node(UIT_R, vl::T({{"align", "cm"}, {"maxw", 3.4}}), A({text(localize("k_unlocked_ex"), 0.35, col("FILTER"))}))}));
    return TableRef(
        node(UIT_ROOT, vl::T({{"align", al}, {"r", 0.1}, {"padding", 0.06}, {"colour", ui_col("TRANSPARENT_DARK")}}),
             A({node(UIT_R,
                     vl::T({{"align", al}, {"padding", 0.2}, {"minw", 20}, {"r", 0.1}, {"colour", col("BLACK")}, {"outline", 1.5}, {"outline_colour", col("GREY")}}),
                     A({node(UIT_R, vl::T({{"align", "cm"}, {"r", 0.1}}),
                             A({node(UIT_R, vl::T({{"align", "cm"}, {"r", 0.1}}), A({node(UIT_O, vl::T({{"object", obj(t_s)}}))})), body}))}))}))
            .table());
}

void attention_text(TableRef args) {
    if (!args) args = new_table();
    auto get = [&](const char *k) { return args->get(Value(intern(k))); };
    if (!get("text").truthy()) args->set("text", "test");
    if (!get("scale").truthy()) args->set("scale", 1);
    args->set("colour", copy_table(get("colour").truthy() ? get("colour") : col("WHITE")));
    args->set("hold", get("hold").num() + 0.1 * G.SPEEDFACTOR);
    if (!get("pos").truthy()) args->set("pos", Value(vl::T({{"x", 0}, {"y", 0}})));
    if (!get("align").truthy()) args->set("align", "cm");
    args->set("fade", 1);
    if (get("cover").truthy()) {
        args->set("cover_colour", copy_table(get("cover_colour").truthy() ? get("cover_colour") : col("RED")));
        args->set("cover_colour_l", copy_table(Value(lighten(get("cover_colour"), 0.2f))));
        args->set("cover_colour_d", copy_table(Value(darken(get("cover_colour"), 0.2f))));
    } else {
        args->set("cover_colour", copy_table(col("CLEAR")));
    }
    args->set("uibox_config", Value(vl::T({{"align", get("align")},
                                           {"offset", get("offset").truthy() ? get("offset") : Value(vl::T({{"x", 0}, {"y", 0}}))},
                                           {"major", get("cover").truthy() ? get("cover") : get("major")}})));

    EventConfig e = ev_after(0, [args] {
        auto get = [&](const char *k) { return args->get(Value(intern(k))); };
        Moveable *cover = dynamic_cast<Moveable *>(get("cover").obj());
        const double cw = (cover ? cover->T->w : 0.001) + get("cover_padding").num(), ch = (cover ? cover->T->h : 0.001) + get("cover_padding").num();
        DynaText *dt = new DynaText(vl::T({{"scale", get("scale")}, {"string", get("text")}, {"maxw", get("maxw")}, {"colours", Value(A({get("colour")}))},
                                           {"float", true}, {"shadow", true}, {"silent", !get("noisy").truthy()}, {"pop_in", 0}, {"pop_in_rate", 6},
                                           {"rotate", get("rotate")}}));
        Value pos = get("pos");
        Transform T{(float)fld(pos, "x").num(), (float)fld(pos, "y").num(), 0, 0, 0, 1};
        UIBox *AT = new UIBox(TableRef(node(UIT_ROOT,
                                            vl::T({{"align", get("cover_align").truthy() ? get("cover_align") : Value("cm")}, {"minw", cw}, {"minh", ch},
                                                   {"padding", 0.03}, {"r", 0.1}, {"emboss", get("emboss")}, {"colour", get("cover_colour")}}),
                                            A({node(UIT_O, vl::T({{"draw_layer", 1}, {"object", obj(dt)}}))}))
                                           .table()),
                              TableRef(get("uibox_config").table()), &T);
        AT->attention_text = true;
        args->set("AT", obj(AT));
        args->set("text", obj(dt));
        dt->pulse(0.5);
        if (cover) {
            new Particles((float)fld(pos, "x").num(), (float)fld(pos, "y").num(), 0, 0,
                          vl::T({{"timer_type", "TOTAL"}, {"timer", 0.01}, {"pulse_max", 15}, {"max", 0}, {"scale", 0.3}, {"vel_variation", 0.2},
                                 {"padding", 0.1}, {"fill", true}, {"lifespan", 0.5}, {"speed", 2.5}, {"attach", obj(AT->UIRoot.get())},
                                 {"colours", Value(A({get("cover_colour"), get("cover_colour_l"), get("cover_colour_d")}))}}));
        }
        if (get("backdrop_colour").truthy()) {
            args->set("backdrop_colour", copy_table(get("backdrop_colour")));
            double bs = get("backdrop_scale").truthy() ? get("backdrop_scale").num() : 1;
            new Particles((float)fld(pos, "x").num(), (float)fld(pos, "y").num(), 0, 0,
                          vl::T({{"timer_type", "TOTAL"}, {"timer", 5}, {"scale", 2.4 * bs}, {"lifespan", 5}, {"speed", 0}, {"attach", obj(AT)},
                                 {"colours", Value(A({get("backdrop_colour")}))}}));
        }
        return true;
    });
    e.blockable = false;
    e.blocking = false;
    G.E_MANAGER->add_event(e);

    EventConfig e2 = ev_after(args->get(K("hold")).num(), [args] {
        auto get = [&](const char *k) { return args->get(Value(intern(k))); };
        if (!get("start_time").truthy()) {
            args->set("start_time", G.TIMERS.TOTAL);
            if (auto *dt = dynamic_cast<DynaText *>(get("text").obj())) dt->pop_out(3);
            return false;
        }
        double fade = std::max(0.0, 1 - 3 * (G.TIMERS.TOTAL - get("start_time").num()));
        args->set("fade", fade);
        for (const char *k : {"cover_colour", "backdrop_colour"})
            if (Table *c = get(k).table()) c->set(4, std::min(c->get(4).num(), (k[0] == 'c' ? 2 : 1) * fade));
        for (const char *k : {"cover_colour_l", "cover_colour_d", "colour"})
            if (Table *c = get(k).table()) c->set(4, std::min(c->get(4).num(), fade));
        if (fade <= 0) {
            if (auto *at = dynamic_cast<UIBox *>(get("AT").obj())) at->remove();
            return true;
        }
        return false;
    });
    e2.blockable = false;
    e2.blocking = false;
    G.E_MANAGER->add_event(e2);
}

TableRef create_UIBox_card_alert(const TableRef &args_in) {
    TableRef args = args_in ? args_in : new_table();
    Value bg = args->get(K("no_bg")).truthy()      ? col("CLEAR")
               : args->get(K("bg_col")).truthy()   ? args->get(K("bg_col"))
               : args->get(K("red_bad")).truthy()  ? Value(darken(col("RED"), 0.1f))
                                                   : col("RED");
    Value text = args->get(K("text"));
    auto num = [&](const char *k, double d) { return args->get(Value(intern(k))).truthy() ? args->get(Value(intern(k))) : Value(d); };
    DynaText *dt = new DynaText(vl::T({{"string", text.truthy() ? text : Value("!")},
                                       {"colours", Value(A({col("WHITE")}))},
                                       {"shadow", true},
                                       {"rotate", true},
                                       {"H_offset", num("y_offset", 0)},
                                       {"bump_rate", text.truthy() ? 3 : 7},
                                       {"bump_amount", num("bump_amount", 3)},
                                       {"bump", true},
                                       {"maxw", args->get(K("maxw"))},
                                       {"text_rot", num("text_rot", 0.2)},
                                       {"spacing", 3 * num("scale", 1).num()},
                                       {"scale", num("scale", 0.48)}}));
    return TableRef(node(UIT_ROOT, vl::T({{"align", "cm"}, {"colour", col("CLEAR")}, {"refresh_movement", true}}),
                         A({node(UIT_R,
                                 vl::T({{"align", "cm"}, {"r", 0.15}, {"minw", 0.42}, {"minh", 0.42}, {"colour", bg}, {"draw_layer", 1},
                                        {"emboss", 0.05}, {"refresh_movement", true}}),
                                 A({node(UIT_O, vl::T({{"object", obj(dt)}}))}))}))
                        .table());
}

TableRef UIBox_button(const TableRef &args) {
    auto def = [&](const char *k, Value d) {
        if (!args->get(Value(intern(k))).truthy()) args->set(k, d);
    };
    def("button", "exit_overlay_menu");
    def("colour", col("RED"));
    def("label", Value(A({"LABEL"})));
    def("minw", 2.7);
    def("maxw", args->get(K("minw")).num() - 0.2);
    if (args->get(K("minw")).num() < args->get(K("maxw")).num()) args->set("maxw", args->get(K("minw")).num() - 0.2);
    def("minh", 0.9);
    def("scale", 0.5);
    def("text_colour", ui_col("TEXT_LIGHT"));
    int but_UIT = args->get(K("col")).boolean() ? UIT_C : UIT_R;  // args.col == true

    TableRef label_nodes = new_table();
    Value fa = args->get(K("focus_args"));
    Table *labels = args->get(K("label")).table();
    int n = labels ? labels->len() : 0;
    for (int k = 1; k <= n; k++) {
        Value button_pip;
        if (k == n && fa.truthy() && fld(fa, "set_button_pip").truthy()) button_pip = "set_button_pip";
        label_nodes->push(node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0}, {"minw", args->get(K("minw"))}, {"maxw", args->get(K("maxw"))}}),
                               A({node(UIT_T, vl::T({{"text", labels->get(k)},
                                                     {"scale", args->get(K("scale"))},
                                                     {"colour", args->get(K("text_colour"))},
                                                     {"shadow", args->get(K("shadow"))},
                                                     {"focus_args", button_pip.truthy() ? fa : Value()},
                                                     {"func", button_pip},
                                                     {"ref_table", args->get(K("ref_table"))}}))})));
    }
    Value count = args->get(K("count"));
    if (count.truthy()) {
        std::string s = fld(count, "tally").to_string() + " / " + fld(count, "of").to_string();
        label_nodes->push(node(UIT_R, vl::T({{"align", "cm"}, {"minh", 0.4}}),
                               A({node(UIT_T, vl::T({{"scale", 0.35},
                                                     {"text", Value(s)},
                                                     {"lang", Value((Object *)G.LANGUAGES["en-us"].get())},
                                                     {"colour", Value(A({1, 1, 1, 0.9}))}}))})));
    }
    Value button = args->get(K("button"));
    return TableRef(node(but_UIT, vl::T({{"align", "cm"}}),
                         A({node(UIT_C,
                                 vl::T({{"align", "cm"},
                                        {"padding", args->get(K("padding")).truthy() ? args->get(K("padding")) : Value(0)},
                                        {"r", 0.1},
                                        {"hover", true},
                                        {"colour", args->get(K("colour"))},
                                        {"one_press", args->get(K("one_press"))},
                                        {"button", button.equals("nil") ? Value() : button},
                                        {"choice", args->get(K("choice"))},
                                        {"chosen", args->get(K("chosen"))},
                                        {"focus_args", fa},
                                        {"minh", args->get(K("minh")).num() - 0.3 * (count.truthy() ? 1 : 0)},
                                        {"shadow", true},
                                        {"func", args->get(K("func"))},
                                        {"id", args->get(K("id"))},
                                        {"back_func", args->get(K("back_func"))},
                                        {"ref_table", args->get(K("ref_table"))},
                                        {"mid", args->get(K("mid"))}}),
                                 label_nodes)}))
                        .table());
}

TableRef create_UIBox_profile_button() {
    // (G.F_DISP_USERNAME is not used on the Vita)
    Value prof = G.PROFILES->get(G.SETTINGS->get(K("profile")));
    if (!fld(prof, "name").truthy()) prof.table()->set("name", Value("P" + G.SETTINGS->get(K("profile")).to_string()));
    return TableRef(
        node(UIT_ROOT, vl::T({{"align", "cm"}, {"colour", col("CLEAR")}}),
             A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.2}, {"r", 0.1}, {"emboss", 0.1}, {"colour", col("L_BLACK")}}),
                     A({node(UIT_R, vl::T({{"align", "cm"}}),
                             A({node(UIT_T, vl::T({{"text", localize("k_profile")}, {"scale", 0.4}, {"colour", ui_col("TEXT_LIGHT")}, {"shadow", true}}))})),
                        node(UIT_R, vl::T({{"align", "cm"}}),
                             A({node(UIT_C,
                                     vl::T({{"align", "cm"}, {"padding", 0.15}, {"minw", 2}, {"minh", 0.8}, {"maxw", 2}, {"r", 0.1}, {"hover", true},
                                            {"colour", Value(mix_colours(col("WHITE"), col("GREY"), 0.2f))}, {"button", "profile_select"}, {"shadow", true}}),
                                     A({node(UIT_T, vl::T({{"ref_table", Value(G.G_TABLE)},
                                                           {"ref_value", "profile_display"},
                                                           {"scale", 0.4},
                                                           {"colour", ui_col("TEXT_LIGHT")},
                                                           {"shadow", true}}))}))}))}))}))
            .table());
}

TableRef create_UIBox_main_menu_buttons() {
    const double text_scale = 0.45;
    Sprite *language = nullptr;
    if (!G.F_ENGLISH_ONLY) language = icon_sprite(0.6f, 0.6f, 2, 0);
    // (F_LINKTREE is off: external links are not available on the Vita)
    G.REFRESH_ALERTS = true;
    bool tut_done = G.SETTINGS->get(K("tutorial_complete")).truthy();
    auto btn = [](std::initializer_list<std::pair<const char *, Value>> kv) { return Value(UIBox_button(vl::T(kv))); };
    Value quit_spacer, quit_button;
    if (G.F_QUIT_BUTTON) {
        quit_spacer = node(UIT_C, vl::T({{"align", "cm"}, {"minw", 0.2}}), A({}));
        quit_button = btn({{"button", "quit"}, {"colour", col("RED")}, {"minw", 2.65}, {"minh", 1.35},
                           {"label", Value(A({localize("b_quit_cap")}))}, {"scale", text_scale * 1.2}, {"col", true}});
    }
    Value lang_row;
    if (!G.F_ENGLISH_ONLY)
        lang_row = node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.2}, {"r", 0.1}, {"emboss", 0.1}, {"colour", col("L_BLACK")}}),
                        A({node(UIT_R,
                                vl::T({{"align", "cm"}, {"padding", 0.15}, {"minw", 1}, {"r", 0.1}, {"hover", true},
                                       {"colour", Value(mix_colours(col("WHITE"), col("GREY"), 0.2f))}, {"button", "language_selection"}, {"shadow", true}}),
                                A({node(UIT_O, vl::T({{"object", obj(language)}})),
                                   node(UIT_T, vl::T({{"text", Value(G.LANG->label)}, {"scale", 0.4}, {"colour", ui_col("TEXT_LIGHT")}, {"shadow", true}}))}))}));
    return TableRef(
        node(UIT_ROOT, vl::T({{"align", "cm"}, {"colour", col("CLEAR")}}),
             A({node(UIT_C, vl::T({{"align", "bm"}}),
                     A({Value(),  // G.FTP_LOCKED and G.F_JAN_CTA: wishlist row (demo only)
                        node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.2}, {"r", 0.1}, {"emboss", 0.1}, {"colour", col("L_BLACK")}, {"mid", true}}),
                             A({btn({{"id", "main_menu_play"}, {"button", tut_done ? "setup_run" : "start_run"}, {"colour", col("BLUE")}, {"minw", 3.65},
                                     {"minh", 1.55}, {"label", Value(A({localize("b_play_cap")}))}, {"scale", text_scale * 2}, {"col", true}}),
                                node(UIT_C, vl::T({{"align", "cm"}}),
                                     A({btn({{"button", "options"}, {"colour", col("ORANGE")}, {"minw", 2.65}, {"minh", 1.35},
                                             {"label", Value(A({localize("b_options_cap")}))}, {"scale", text_scale * 1.2}, {"col", true}}),
                                        quit_spacer, quit_button})),
                                btn({{"id", "collection_button"}, {"button", "your_collection"}, {"colour", col("PALE_GREEN")}, {"minw", 3.65},
                                     {"minh", 1.55}, {"label", Value(A({localize("b_collection_cap")}))}, {"scale", text_scale * 1.5}, {"col", true}})}))})),
                node(UIT_C, vl::T({{"align", "br"}, {"minw", 3.2}, {"padding", 0.1}}), A({Value(), lang_row}))}))
            .table());
}


// ------------------------------------------------------------------ generic option screens
TableRef create_UIBox_generic_options(const TableRef &args) {
    Value back_func = args->get(K("back_func")).truthy() ? args->get(K("back_func")) : Value("exit_overlay_menu");
    Value contents = args->get(K("contents")).truthy()
                         ? args->get(K("contents"))
                         : node(UIT_T, vl::T({{"text", "EMPTY"}, {"colour", ui_col("RED")}, {"scale", 0.4}}));
    if (args->get(K("infotip")).truthy()) {
        Value infotip = args->get(K("infotip"));
        EventConfig e = ev_immediate([infotip] {
            if (UIBox *o = dynamic_cast<UIBox *>(G.OVERLAY_MENU.get()))
                if (UIElement *info = o->get_UIE_by_ID("overlay_menu_infotip")) {
                    if (Node *old = info->config->get(K("object")).as<Node>()) old->remove();
                    info->config->set("object", Value((Object *)new UIBox(overlay_infotip(infotip),
                                                                            vl::T({{"offset", Value(vl::T({{"x", 0}, {"y", 0}}))},
                                                                                   {"align", "bm"},
                                                                                   {"parent", Value((Object *)info)}}))));
                }
            return true;
        });
        e.blocking = false;
        e.blockable = false;
        e.has_timer = true;
        e.timer = EventTimer::REAL;
        G.E_MANAGER->add_event(std::move(e));
    }
    Value grey = col("GREY");
    Value bg = args->get(K("bg_colour")).truthy() ? args->get(K("bg_colour")) : Value(A({grey[1], grey[2], grey[3], 0.7}));
    Value back;
    if (!args->get(K("no_back")).truthy()) {
        Value back_id = args->get(K("back_id"));
        Value pip_args;
        if (!args->get(K("no_pip")).truthy())
            pip_args = Value(vl::T({{"button", args->get(K("back_button")).truthy() ? args->get(K("back_button")) : Value("b")}}));
        back = node(UIT_R,
                    vl::T({{"id", back_id.truthy() ? back_id : Value("overlay_menu_back_button")},
                           {"align", "cm"},
                           {"minw", 2.5},
                           {"minh", 0.8},
                           {"button_delay", args->get(K("back_delay"))},
                           {"padding", 0.1},
                           {"r", 0.1},
                           {"hover", true},
                           {"colour", args->get(K("back_colour")).truthy() ? args->get(K("back_colour")) : col("ORANGE")},
                           {"button", back_func},
                           {"shadow", true},
                           {"focus_args", Value(vl::T({{"nav", "wide"}, {"button", "b"}, {"snap_to", args->get(K("snap_back"))}}))}}),
                    A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0}, {"no_fill", true}}),
                            A({node(UIT_T, vl::T({{"id", back_id},
                                                  {"text", args->get(K("back_label")).truthy() ? args->get(K("back_label")) : localize("b_back")},
                                                  {"scale", 0.5},
                                                  {"colour", ui_col("TEXT_LIGHT")},
                                                  {"shadow", true},
                                                  {"func", args->get(K("no_pip")).truthy() ? Value() : Value("set_button_pip")},
                                                  {"focus_args", pip_args}}))}))}));
    }
    Value padding = args->get(K("padding")).truthy() ? args->get(K("padding")) : Value(0.2);
    Value minw = args->get(K("minw")).truthy() ? args->get(K("minw")) : Value(7);
    Value inner = node(UIT_C,
                       vl::T({{"align", "cm"}, {"minh", 1}, {"r", 0.2}, {"padding", 0.15}, {"minw", 1},
                              {"colour", args->get(K("colour")).truthy() ? args->get(K("colour")) : col("L_BLACK")}}),
                       A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", padding}, {"minw", minw}}), TableRef(contents.table())), back}));
    Value frame = node(UIT_R,
                       vl::T({{"align", "cm"}, {"minh", 1}, {"r", 0.3}, {"padding", 0.07}, {"minw", 1},
                              {"colour", args->get(K("outline_colour")).truthy() ? args->get(K("outline_colour")) : col("JOKER_GREY")},
                              {"emboss", 0.1}}),
                       A({inner}));
    Value infotip = node(UIT_R, vl::T({{"align", "cm"}}),
                         A({node(UIT_O, vl::T({{"id", "overlay_menu_infotip"}, {"object", obj(new Moveable(0, 0, 0, 0))}}))}));
    return TableRef(node(UIT_ROOT,
                         vl::T({{"align", "cm"}, {"minw", G.ROOM->T->w * 5}, {"minh", G.ROOM->T->h * 5}, {"padding", 0.1}, {"r", 0.1}, {"colour", bg}}),
                         A({frame, infotip}))
                        .table());
}

namespace {
// the run's seed, k times the original's size
Value seed_row(double k) {
    bool seeded_run = fld(Value(G.GAME), "seeded").truthy();
    return node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}}),
                A({node(UIT_C, vl::T({{"align", "cm"}}), A({tnode(Value(localize("b_seed").to_string() + ": "), 0.4 * k, col("WHITE"), false)})),
                   node(UIT_C, vl::T({{"align", "cm"}, {"r", 0.1}, {"colour", seeded_run ? col("RED") : col("BLACK")}, {"minw", 1.8 * k}, {"minh", 0.5 * k},
                                      {"padding", 0.1}, {"emboss", 0.05}}),
                        A({tnode(Value(fld(fld(Value(G.GAME), "pseudorandom"), "seed").to_string()), 0.43 * k)})),
                   node(UIT_C, vl::T({{"align", "cm"}, {"minw", 0.1}}), A({})),
                   Value(UIBox_button(vl::T({{"col", true}, {"button", "copy_seed"}, {"label", Value(A({localize("b_copy")}))}, {"colour", col("BLUE")},
                                             {"scale", 0.3 * k}, {"minw", 1.3 * k}, {"minh", 0.5 * k}})))}));
}

struct OptItem {
    Value label;
    const char *button, *id;
    const char *es, *en;  // (D: the detail's explanation)
};

std::vector<OptItem> option_items() {
    std::vector<OptItem> v;
    v.push_back({localize("b_settings"), "settings", nullptr, "Velocidad del juego, controles, gráficos, menús y volumen.",
                 "Game speed, controls, graphics, menus and volume."});
    if (G.STAGE == RUN) {
        v.push_back({localize("b_start_new_run"), "setup_run", "restart_button", "Abandona esta partida y empieza una nueva.",
                     "Abandon this run and start a new one."});
        v.push_back({localize("b_main_menu"), "go_to_menu", nullptr, "Vuelve al menú principal.", "Back to the main menu."});
    }
    v.push_back({localize("b_stats"), "high_scores", nullptr, "Tus récords, tu progreso y las cartas que más usas.",
                 "Your best scores, your progress and your most used cards."});
    if (G.STAGE == RUN)
        v.push_back({localize("b_collection"), "your_collection", "your_collection", "Todas las cartas que has descubierto y qué hacen.",
                     "Every card you have discovered and what it does."});
    v.push_back({localize("b_customize_deck"), "customize_deck", nullptr, "Elige el arte de las figuras (J, Q, K) de cada palo.",
                 "Choose the face card art (J, Q, K) of each suit."});
    if (G.STAGE == MAIN_MENU)
        v.push_back({localize("b_credits"), "show_credits", nullptr, "Las personas que hicieron Balatro y este port para PS Vita.",
                     "The people who made Balatro and this PS Vita port."});
    return v;
}

// a label as one or two lines (split at the space nearest its middle when longer than `split`)
TableRef two_lines(const Value &label, size_t split) {
    std::string t = label.to_string();
    size_t cut = std::string::npos;
    if (t.size() > split)
        for (size_t i = 0; i < t.size(); i++)
            if (t[i] == ' ' && (cut == std::string::npos || std::abs((int)i - (int)t.size() / 2) < std::abs((int)cut - (int)t.size() / 2))) cut = i;
    return cut == std::string::npos ? A({Value(t)}) : A({Value(t.substr(0, cut)), Value(t.substr(cut + 1))});
}

TableRef options_variant() {
    ensure_variant_funcs();
    const int v = uv("options");
    const bool seeded = fld(Value(G.GAME), "seeded").truthy();
    std::vector<OptItem> items = option_items();
    TableRef contents = new_table();
    if (v == 2) {
        // B: one column, larger buttons and text
        if (seeded) contents->push(seed_row(1.3));
        for (size_t i = 0; i < items.size(); i++) {
            TableRef a = vl::T({{"label", Value(A({items[i].label}))}, {"button", items[i].button}, {"minw", 7.5}, {"minh", 1.1}, {"scale", 0.68}});
            if (items[i].id) a->set("id", items[i].id);
            if (i == 0) a->set("focus_args", Value(vl::T({{"snap_to", true}})));
            contents->push(Value(UIBox_button(a)));
        }
    } else if (v == 3) {
        // C: large tiles, two per row (their labels on two lines)
        if (seeded) contents->push(seed_row(1.3));
        TableRef row;
        for (size_t i = 0; i < items.size(); i++) {
            if (i % 2 == 0) row = new_table();
            TableRef a = vl::T({{"label", Value(two_lines(items[i].label, 12))}, {"button", items[i].button}, {"minw", 5}, {"minh", 1.7},
                                {"scale", 0.66}, {"col", true}});
            if (items[i].id) a->set("id", items[i].id);
            if (i == 0) a->set("focus_args", Value(vl::T({{"snap_to", true}})));
            row->push(Value(UIBox_button(a)));
            if (i % 2 == 1 || i + 1 == items.size()) contents->push(node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.12}}), row));
        }
    } else {
        // D: the list on the left, the focused entry explained on the right
        auto detail = [](const Value &a) {
            int i = (int)a.num();
            std::vector<OptItem> its = option_items();
            if (i < 1 || i > (int)its.size()) return root_of(A({}));
            const OptItem &it = its[i - 1];
            return root_of(A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.15}}), label_lines(it.label, 0.75, 6.2, "cm", 16, col("GOLD"))),
                              node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.1}}), A({paragraph(lang_es() ? it.es : it.en, 22, 0.5)}))}));
        };
        Value dfn = detail_fn(detail);
        TableRef list = new_table();
        for (size_t i = 0; i < items.size(); i++) {
            Value item = detail_item("vl_opt_detail", dfn, Value((double)i + 1), A({tnode(items[i].label, 0.5)}), Value(items[i].button), 5.2, 0.85,
                                     col("RED"), i == 0, i == 0);
            if (items[i].id) item.table()->get(K("nodes")).get(1).get(K("config")).table()->set("id", items[i].id);
            list->push(item);
        }
        Value left = node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.05}}), list);
        Value right = detail_pane("vl_opt_detail", detail(Value(1.0)), 6.6, 4.6);
        if (seeded) contents->push(seed_row(1.2));
        contents->push(node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.1}}), A({left, node(UIT_C, vl::T({{"minw", 0.2}}), A({})), right})));
    }
    return create_UIBox_generic_options(vl::T({{"contents", Value(contents)}}));
}
}  // namespace

TableRef create_UIBox_options() {
    EventConfig e = ev_immediate([] {
        G.REFRESH_ALERTS = true;
        return true;
    });
    e.blockable = false;
    G.E_MANAGER->add_event(std::move(e));
    if (uv("options") >= 2) return options_variant();
    auto btn = [](std::initializer_list<std::pair<const char *, Value>> kv) { return Value(UIBox_button(vl::T(kv))); };
    Value restart, main_menu, your_collection, credits, current_seed;
    if (G.STAGE == RUN) {
        restart = btn({{"id", "restart_button"}, {"label", Value(A({localize("b_start_new_run")}))}, {"button", "setup_run"}, {"minw", 5}});
        main_menu = btn({{"label", Value(A({localize("b_main_menu")}))}, {"button", "go_to_menu"}, {"minw", 5}});
        your_collection = btn({{"label", Value(A({localize("b_collection")}))}, {"button", "your_collection"}, {"minw", 5}, {"id", "your_collection"}});
        bool seeded_run = fld(Value(G.GAME), "seeded").truthy();
        current_seed = node(
            UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}}),
            A({node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0}}),
                    A({node(UIT_T, vl::T({{"text", Value(localize("b_seed").to_string() + ": ")}, {"scale", 0.4}, {"colour", col("WHITE")}}))})),
               node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0}, {"minh", 0.8}}),
                    A({node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0}, {"minh", 0.8}}),
                            A({node(UIT_R,
                                    vl::T({{"align", "cm"}, {"r", 0.1}, {"colour", seeded_run ? col("RED") : col("BLACK")}, {"minw", 1.8},
                                           {"minh", 0.5}, {"padding", 0.1}, {"emboss", 0.05}}),
                                    A({node(UIT_C, vl::T({{"align", "cm"}}),
                                            A({node(UIT_T, vl::T({{"text", Value(fld(fld(Value(G.GAME), "pseudorandom"), "seed").to_string())},
                                                                  {"scale", 0.43},
                                                                  {"colour", ui_col("TEXT_LIGHT")},
                                                                  {"shadow", true}}))}))}))}))})),
               btn({{"col", true}, {"button", "copy_seed"}, {"label", Value(A({localize("b_copy")}))}, {"colour", col("BLUE")},
                    {"scale", 0.3}, {"minw", 1.3}, {"minh", 0.5}})}));
    }
    if (G.STAGE == MAIN_MENU) credits = btn({{"label", Value(A({localize("b_credits")}))}, {"button", "show_credits"}, {"minw", 5}});
    Value settings = btn({{"button", "settings"}, {"label", Value(A({localize("b_settings")}))}, {"minw", 5},
                          {"focus_args", Value(vl::T({{"snap_to", true}}))}});
    Value high_scores = btn({{"label", Value(A({localize("b_stats")}))}, {"button", "high_scores"}, {"minw", 5}});
    Value customize = btn({{"label", Value(A({localize("b_customize_deck")}))}, {"button", "customize_deck"}, {"minw", 5}});
    bool seeded = fld(Value(G.GAME), "seeded").truthy();
    return create_UIBox_generic_options(vl::T({{"contents", Value(A({settings, seeded ? current_seed : Value(), restart, main_menu, high_scores,
                                                                     your_collection, customize, credits}))}}));
}

namespace {
Value settings_tab_func() {
    return Value((Object *)new Func([](const Value &tab) { return Value(settings_tab(tab)); }));
}
Value tab_entry(const char *label, const char *arg, bool chosen) {
    TableRef t = vl::T({{"label", localize(label)}, {"tab_definition_function", settings_tab_func()}, {"tab_definition_function_args", arg}});
    if (chosen) t->set("chosen", true);
    return Value(t);
}
}  // namespace

TableRef create_UIBox_settings() {
    TableRef tabs = new_table();
    // (Vitalatro: reopened after the menu style changed, on the Graphics tab it was changed in)
    const bool graphics = G.G_TABLE->get(K("vl_settings_graphics")).truthy();
    G.G_TABLE->set("vl_settings_graphics", Value());
    if (uv("settings") == 3) {
        // C: five tabs of three settings
        auto entry = [](const Value &label, const char *arg, bool chosen) {
            TableRef t = vl::T({{"label", label}, {"tab_definition_function", settings_tab_func()}, {"tab_definition_function_args", arg}});
            if (chosen) t->set("chosen", true);
            return Value(t);
        };
        tabs->push(entry(localize("b_set_game"), "Game1", !graphics));
        tabs->push(entry(tr("Accesible", "Access"), "Access", false));
        tabs->push(entry(localize("b_set_graphics"), "Graphics1", false));
        tabs->push(entry(Value("Vita"), "Vita", graphics));
        tabs->push(entry(localize("b_set_audio"), "Audio", false));
        Value t = Value(create_tabs(vl::T({{"tabs", Value(tabs)}, {"tab_alignment", "tm"}, {"snap_to_nav", true}, {"scale", 0.95}, {"text_scale", 0.48}})));
        return create_UIBox_generic_options(vl::T({{"back_func", "options"}, {"contents", Value(A({t}))}}));
    }
    tabs->push(tab_entry("b_set_game", "Game", !graphics));
    if (G.F_VIDEO_SETTINGS) tabs->push(tab_entry("b_set_video", "Video", false));
    tabs->push(tab_entry("b_set_graphics", "Graphics", graphics));
    tabs->push(tab_entry("b_set_audio", "Audio", false));
    TableRef targs = vl::T({{"tabs", Value(tabs)}, {"tab_h", uv("settings") >= 2 ? 0 : 7.7}, {"tab_alignment", "tm"}, {"snap_to_nav", true}});
    if (uv("settings") >= 2) targs->set("scale", 1.15), targs->set("text_scale", 0.56);  // (the variants: larger tabs)
    Value t = Value(create_tabs(targs));
    return create_UIBox_generic_options(vl::T({{"back_func", "options"}, {"contents", Value(A({t}))}}));
}

namespace {
Value setting_row(const Value &label, const Value &control) {
    return node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.04}}),
                A({node(UIT_C, vl::T({{"align", "cl"}, {"minw", kRowLabelW}, {"maxw", kRowLabelW}}), label_lines(label, kRowLabelScale)),
                   node(UIT_C, vl::T({{"align", "cm"}, {"minw", kRowCtrlW}}), A({control}))}));
}
Value row_cycle(const Value &label, TableRef args) {
    args->set("label", Value());
    args->set("w", 3.2);
    args->set("scale", 0.85);
    return setting_row(label, Value(create_option_cycle(args)));
}
Value row_toggle(const Value &label, TableRef args) {
    args->set("label", " ");
    args->set("label_scale", 0.01);
    args->set("w", 0);
    args->set("scale", 1.1);
    return setting_row(label, Value(create_toggle(args)));
}
Value row_slider(const Value &label, TableRef args) {
    args->set("label", Value());
    args->set("w", 3);
    args->set("h", 0.45);
    args->set("text_scale", 0.38);
    return setting_row(label, Value(create_slider(args)));
}

// ---- the settings' layout variants (B, C, D)
struct SetItem {
    Value label;
    char kind;  // 'c' cycle, 't' toggle, 's' slider
    TableRef args;
    const char *es, *en;  // what it does (D's detail)
};

// the tab's settings, fresh (each build makes its own controls). "Game"/"Graphics" with C's split
// "Game1"/"Access" and "Graphics1"/"Vita".
std::vector<SetItem> settings_items(const std::string &tab) {
    std::vector<SetItem> v;
    const bool es = lang_es();
    if (tab == "Game" || tab == "Game1" || tab == "Access") {
        double gs = G.SETTINGS->get(K("GAMESPEED")).num();
        v.push_back({localize("b_set_gamespeed"), 'c',
                     vl::T({{"options", Value(A({0.5, 1, 2, 4}))}, {"opt_callback", "change_gamespeed"}, {"current_option", gs == 0.5 ? 1 : gs == 4 ? 4 : gs + 1}}),
                     "Qué tan rápido avanzan las animaciones de la partida.", "How fast the run's animations play."});
        v.push_back({localize("b_set_play_discard_pos"), 'c',
                     vl::T({{"options", localize("ml_play_discard_pos_opt")}, {"opt_callback", "change_play_discard_position"},
                            {"current_option", G.SETTINGS->get(K("play_button_pos"))}}),
                     "Dónde aparecen los botones Jugar y Descartar junto a la mano.", "Where the Play and Discard buttons sit by your hand."});
        if (G.F_RUMBLE)
            v.push_back({localize(G.F_MOBILE ? "b_set_vibration" : "b_set_rumble"), 't', vl::T({{"ref_table", Value(G.SETTINGS)}, {"ref_value", "rumble"}}),
                         "Vibración del mando.", "Controller vibration."});
        v.push_back({localize("b_set_screenshake"), 's',
                     vl::T({{"ref_table", Value(G.SETTINGS)}, {"ref_value", "screenshake"}, {"min", 0}, {"max", 100}}),
                     "Cuánto tiembla la pantalla con las jugadas grandes.", "How much the screen shakes on big plays."});
        v.push_back({localize("ph_display_stickers"), 't', vl::T({{"ref_table", Value(G.SETTINGS)}, {"ref_value", "run_stake_stickers"}}),
                     "Muestra en las cartas la pegatina del pozo más alto ganado con ellas.",
                     "Shows on cards the sticker of the highest stake won with them."});
        v.push_back({localize("b_high_contrast_cards"), 't',
                     vl::T({{"ref_table", Value(G.SETTINGS)}, {"ref_value", "colourblind_option"}, {"callback", "refresh_contrast_mode"}}),
                     "Palos con colores más distintos entre sí (ayuda con el daltonismo).",
                     "Suits in more distinct colours (helps with colour blindness)."});
        v.push_back({localize("b_reduced_motion"), 't', vl::T({{"ref_table", Value(G.SETTINGS)}, {"ref_value", "reduced_motion"}}),
                     "Menos movimiento en el fondo y en las cartas.", "Less motion in the background and on the cards."});
        if (tab == "Game1") v.resize(3);
        if (tab == "Access") v.erase(v.begin(), v.begin() + 3);
    } else if (tab == "Audio") {
        Value snd = G.SETTINGS->get(K("SOUND"));
        auto sl = [&](const char *label, const char *ref, const char *e, const char *n) {
            v.push_back({localize(label), 's', vl::T({{"ref_table", snd}, {"ref_value", ref}, {"min", 0}, {"max", 100}}), e, n});
        };
        sl("b_set_master_vol", "volume", "El volumen de todo el juego.", "The volume of the whole game.");
        sl("b_set_music_vol", "music_volume", "El volumen de la música.", "The music's volume.");
        sl("b_set_game_vol", "game_sounds_volume", "El volumen de los efectos de sonido.", "The sound effects' volume.");
    } else {  // Graphics, Graphics1, Vita
        Value gr = G.SETTINGS->get(K("GRAPHICS"));
        v.push_back({localize("b_set_shadows"), 'c',
                     vl::T({{"options", localize("ml_shadow_opt")}, {"opt_callback", "change_shadows"}, {"current_option", fld(gr, "shadows").equals("On") ? 1 : 2}}),
                     "Sombras bajo las cartas y los botones.", "Shadows under the cards and buttons."});
        v.push_back({localize("b_set_pixel_smoothing"), 'c',
                     vl::T({{"options", localize("ml_smoothing_opt")}, {"opt_callback", "change_pixel_smoothing"}, {"current_option", fld(gr, "texture_scaling")}}),
                     "Suaviza los píxeles del arte al escalarlo.", "Smooths the art's pixels when it is scaled."});
        v.push_back({localize("b_set_CRT"), 's', vl::T({{"ref_table", gr}, {"ref_value", "crt"}, {"min", 0}, {"max", 100}}),
                     "La intensidad del efecto de pantalla antigua (CRT).", "The strength of the old screen (CRT) effect."});
        v.push_back({Value(es ? "Menús" : "Menus"), 'c',
                     vl::T({{"options", Value(A({Value(es ? "Nuevos (Vita)" : "New (Vita)"), Value(es ? "Clásicos" : "Classic")}))},
                            {"opt_callback", "vl_change_menu_style"}, {"current_option", 1}}),
                     "Menús nuevos hechos para la Vita, o los clásicos del juego original.",
                     "New menus made for the Vita, or the original game's classic ones."});
        v.push_back({Value(es ? "Panel trasero: ordenar mano" : "Rear touchpad: sort hand"), 't',
                     vl::T({{"ref_table", Value(G.SETTINGS)}, {"ref_value", "vl_rear_touch"}}),
                     "Desliza el dedo en el panel trasero para ordenar la mano.", "Swipe on the rear touchpad to sort your hand."});
        v.push_back({Value(es ? "Reloj automático (menos calor)" : "Auto clocks (less heat)"), 't',
                     vl::T({{"ref_table", Value(G.SETTINGS)}, {"ref_value", "vl_auto_clocks"}}),
                     "La Vita usa su velocidad máxima solo cuando hace falta: menos calor y más batería.",
                     "The Vita runs at full speed only when needed: less heat, more battery."});
        if (tab == "Graphics1") v.resize(3);
        if (tab == "Vita") v.erase(v.begin(), v.begin() + 3);
    }
    return v;
}

// the item's control, k times the rows' size
Value setting_control(const SetItem &it, double k) {
    TableRef a = it.args;
    if (it.kind == 'c') {
        a->set("label", Value());
        a->set("w", 3.2);
        a->set("scale", 0.85 * k);
        return Value(create_option_cycle(a));
    }
    if (it.kind == 't') {
        a->set("label", " ");
        a->set("label_scale", 0.01);
        a->set("w", 0);
        a->set("scale", 1.1 * k);
        return Value(create_toggle(a));
    }
    a->set("label", Value());
    a->set("w", 3 * k);
    a->set("h", 0.45 * k);
    a->set("text_scale", 0.38 * k);
    return Value(create_slider(a));
}

TableRef settings_tab_variant(const std::string &tab) {
    ensure_variant_funcs();
    const int v = uv("settings");
    if (v == 2) {
        // B: one column, each label (large, centred) above its control; 3 per page
        const int per = 3, n = (int)settings_items(tab).size(), pages = (n + per - 1) / per;
        PageFn build = [tab, per](int p) {
            std::vector<SetItem> items = settings_items(tab);
            TableRef rows = new_table();
            for (int i = (p - 1) * per; i < std::min((int)items.size(), p * per); i++)
                rows->push(node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.06}}),
                                A({node(UIT_C, vl::T({{"align", "cm"}}),
                                        A({node(UIT_R, vl::T({{"align", "cm"}}), label_lines(items[i].label, 0.8, 11, "cm", 28)),
                                           node(UIT_R, vl::T({{"align", "cm"}}), A({setting_control(items[i], 1.5)}))}))})));
            return root_of(rows);
        };
        TableRef nodes = A({pager_holder("vl_set_page", build, 12.5, 7.2)});
        if (pages > 1) nodes->push(node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}}), A({pager_cycle("vl_set_page", pages, build, 3.6, 0.8)})));
        return root_of(nodes);
    }
    if (v == 3) {
        // C: more tabs with 3 settings each; rows with large labels
        TableRef rows = new_table();
        for (auto &it : settings_items(tab))
            rows->push(node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.08}}),
                            A({node(UIT_C, vl::T({{"align", "cl"}, {"minw", 6.4}, {"maxw", 6.4}}), label_lines(it.label, 0.64, 6.4, "cl", 18)),
                               node(UIT_C, vl::T({{"align", "cm"}, {"minw", 4.8}}), A({setting_control(it, 1.2)}))})));
        return TableRef(node(UIT_ROOT, vl::T({{"align", "cm"}, {"padding", 0.05}, {"colour", col("CLEAR")}, {"minh", 5.2}}), rows).table());
    }
    // D: the settings listed on the left; the chosen one's control and explanation on the right
    auto detail = [tab](const Value &a) {
        std::vector<SetItem> items = settings_items(tab);
        int i = (int)a.num();
        if (i < 1 || i > (int)items.size()) return root_of(A({}));
        const SetItem &it = items[i - 1];
        return root_of(A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.1}}), label_lines(it.label, 0.66, 7, "cm", 20, col("GOLD"))),
                          node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.15}}), A({setting_control(it, 1.35)})),
                          node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.1}}), A({paragraph(lang_es() ? it.es : it.en, 26, 0.46)}))}));
    };
    Value dfn = detail_fn(detail);
    std::vector<SetItem> items = settings_items(tab);
    TableRef list = new_table();
    for (size_t i = 0; i < items.size(); i++)
        list->push(detail_item("vl_set_detail", dfn, Value((double)i + 1), label_lines(items[i].label, 0.46, 4.5, "cm", 20), Value(), 4.7, 0.8,
                               col("RED"), i == 0, i == 0));
    return root_of(A({node(UIT_R, vl::T({{"align", "cm"}}),
                           A({node(UIT_C, vl::T({{"align", "tm"}, {"padding", 0.05}, {"minh", 5.6}}), list), node(UIT_C, vl::T({{"minw", 0.2}}), A({})),
                              detail_pane("vl_set_detail", detail(Value(1.0)), 7.2, 5.6)}))}));
}
}  // namespace

TableRef settings_tab(const Value &tab) {
    if (uv("settings") >= 2) return settings_tab_variant(std::string(tab.str()));
    auto root = [](TableRef nodes) {
        return TableRef(node(UIT_ROOT, vl::T({{"align", "cm"}, {"padding", 0.05}, {"colour", col("CLEAR")}}), nodes).table());
    };
    const bool rows = G.vita_menus();
    // (the setting's label and args: built as a row, or as the original's widget)
    auto cycle = [&](const Value &label, TableRef args) {
        if (rows) return row_cycle(label, args);
        args->set("label", label);
        return Value(create_option_cycle(args));
    };
    auto toggle = [&](const Value &label, TableRef args) {
        if (rows) return row_toggle(label, args);
        args->set("label", label);
        return Value(create_toggle(args));
    };
    auto slider = [&](const Value &label, TableRef args) {
        if (rows) return row_slider(label, args);
        args->set("label", label);
        return Value(create_slider(args));
    };
    if (tab.equals("Game")) {
        double gs = G.SETTINGS->get(K("GAMESPEED")).num();
        Value rumble;
        if (G.F_RUMBLE)
            rumble = toggle(localize(G.F_MOBILE ? "b_set_vibration" : "b_set_rumble"), vl::T({{"w", 1}, {"ref_table", Value(G.SETTINGS)}, {"ref_value", "rumble"}}));
        Value speed = cycle(localize("b_set_gamespeed"), vl::T({{"scale", 0.8},
                                                                 {"options", Value(A({0.5, 1, 2, 4}))},
                                                                 {"opt_callback", "change_gamespeed"},
                                                                 {"current_option", gs == 0.5 ? 1 : gs == 4 ? 4 : gs + 1}}));
        Value playpos = cycle(localize("b_set_play_discard_pos"), vl::T({{"w", 5},
                                                                          {"scale", 0.8},
                                                                          {"options", localize("ml_play_discard_pos_opt")},
                                                                          {"opt_callback", "change_play_discard_position"},
                                                                          {"current_option", G.SETTINGS->get(K("play_button_pos"))}}));
        Value shake = slider(localize("b_set_screenshake"),
                             vl::T({{"w", 4}, {"h", 0.4}, {"ref_table", Value(G.SETTINGS)}, {"ref_value", "screenshake"}, {"min", 0}, {"max", 100}}));
        Value stickers = toggle(localize("ph_display_stickers"), vl::T({{"ref_table", Value(G.SETTINGS)}, {"ref_value", "run_stake_stickers"}}));
        Value contrast = toggle(localize("b_high_contrast_cards"),
                                vl::T({{"ref_table", Value(G.SETTINGS)}, {"ref_value", "colourblind_option"}, {"callback", "refresh_contrast_mode"}}));
        Value motion = toggle(localize("b_reduced_motion"), vl::T({{"ref_table", Value(G.SETTINGS)}, {"ref_value", "reduced_motion"}}));
        Value crash;  // (G.F_CRASH_REPORTS is off)
        return root(A({speed, playpos, rumble, shake, stickers, contrast, motion, crash}));
    }
    if (tab.equals("Audio")) {
        Value snd = G.SETTINGS->get(K("SOUND"));
        auto sl = [&](const char *label, const char *ref) {
            return slider(localize(label), vl::T({{"w", 5}, {"h", 0.4}, {"ref_table", snd}, {"ref_value", ref}, {"min", 0}, {"max", 100}}));
        };
        return root(A({sl("b_set_master_vol", "volume"), sl("b_set_music_vol", "music_volume"), sl("b_set_game_vol", "game_sounds_volume")}));
    }
    if (tab.equals("Graphics")) {
        Value gr = G.SETTINGS->get(K("GRAPHICS"));
        Value shadows = cycle(localize("b_set_shadows"), vl::T({{"w", 4}, {"scale", 0.8}, {"options", localize("ml_shadow_opt")},
                                                                {"opt_callback", "change_shadows"}, {"current_option", fld(gr, "shadows").equals("On") ? 1 : 2}}));
        Value smoothing = cycle(localize("b_set_pixel_smoothing"), vl::T({{"w", 4}, {"scale", 0.8}, {"options", localize("ml_smoothing_opt")},
                                                                          {"opt_callback", "change_pixel_smoothing"}, {"current_option", fld(gr, "texture_scaling")}}));
        Value crt = slider(localize("b_set_CRT"), vl::T({{"w", 4}, {"h", 0.4}, {"ref_table", gr}, {"ref_value", "crt"}, {"min", 0}, {"max", 100}}));
        // Vitalatro: no localization exists for it; Spanish for the es_* languages, English otherwise
        bool es = G.LANG && G.LANG->key.compare(0, 2, "es") == 0;
        // the menu style: the new Vita menus, or the classic ones (large or not)
        const int style = G.vita_menus() ? 1 : 2;
        Value style_cycle;  // (hidden while the new menus are switched off)
        if (Globals::VITA_MENUS_AVAILABLE)
            style_cycle = cycle(Value(es ? "Men\u00fas" : "Menus"),
                                vl::T({{"w", 4}, {"scale", 0.8},
                                       {"options", Value(A({Value(es ? "Nuevos (Vita)" : "New (Vita)"), Value(es ? "Cl\u00e1sicos" : "Classic")}))},
                                       {"opt_callback", "vl_change_menu_style"}, {"current_option", style}}));
        Value large;
        if (style == 2)
            large = toggle(Value(es ? "Men\u00fas grandes" : "Large menus"), vl::T({{"ref_table", Value(G.SETTINGS)}, {"ref_value", "vl_large_menus"}}));
        // the rear touchpad's swipes sort the hand (game/input.cpp), off by default
        Value rear = toggle(Value(es ? "Panel trasero: ordenar mano" : "Rear touchpad: sort hand"),
                            vl::T({{"ref_table", Value(G.SETTINGS)}, {"ref_value", "vl_rear_touch"}}));
        // automatic clocks (game/run.cpp): the maximum only when needed, less heat; on by default
        Value autoclk = toggle(Value(es ? "Reloj autom\u00e1tico (menos calor)" : "Auto clocks (less heat)"),
                               vl::T({{"ref_table", Value(G.SETTINGS)}, {"ref_value", "vl_auto_clocks"}}));
        return root(A({shadows, smoothing, crt, style_cycle, large, rear, autoclk}));
    }
    // (the Video tab is never offered: G.F_VIDEO_SETTINGS is off on the Vita)
    return TableRef(node(UIT_ROOT, vl::T({{"align", "cm"}, {"padding", 0.05}, {"colour", col("CLEAR")}, {"minh", 5}, {"minw", 5}}), A({})).table());
}

// ------------------------------------------------------------------ controls
namespace {
void set_default(const TableRef &args, const char *k, Value d) {
    if (!args->get(Value(intern(k))).truthy()) args->set(k, d);
}
Value info_rows(const Value &info, double scale) {
    Table *inf = info.table();
    if (!inf) return Value();
    TableRef rows = new_table();
    for (int i = 1; i <= inf->len(); i++)
        rows->push(node(UIT_R, vl::T({{"align", "cm"}, {"minh", 0.05}}),
                        A({node(UIT_T, vl::T({{"text", inf->get(i)}, {"scale", scale}, {"colour", ui_col("TEXT_LIGHT")}}))})));
    return node(UIT_R, vl::T({{"align", "cm"}, {"minh", 0.05}}), rows);
}
Value shoulder_pip(const char *button, double x) {
    return node(UIT_C,
                vl::T({{"minw", 0.7}, {"align", "cm"}, {"colour", col("CLEAR")}, {"func", "set_button_pip"},
                       {"focus_args", Value(vl::T({{"button", button}, {"type", "none"}, {"orientation", "cm"}, {"scale", 0.7},
                                                   {"offset", Value(vl::T({{"x", x}, {"y", 0}}))}}))}}),
                A({}));
}
}  // namespace

TableRef create_slider(const TableRef &args) {
    set_default(args, "colour", col("RED"));
    set_default(args, "w", 1);
    set_default(args, "h", 0.5);
    set_default(args, "label_scale", 0.5);
    set_default(args, "text_scale", 0.3);
    set_default(args, "min", 0);
    set_default(args, "max", 1);
    set_default(args, "decimal_places", 0);
    double v = args->get(K("ref_table")).get(args->get(K("ref_value"))).num();
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.*f", (int)args->get(K("decimal_places")).num(), v);
    args->set("text", Value(std::string(buf)));
    double w = args->get(K("w")).num(), h = args->get(K("h")).num();
    double mn = args->get(K("min")).num(), mx = args->get(K("max")).num();
    double startval = w * (v - mn) / (mx - mn);
    Value bar = node(UIT_C,
                     vl::T({{"align", "cl"}, {"minw", w}, {"r", 0.1}, {"min_h", h}, {"collideable", true}, {"hover", true}, {"colour", col("BLACK")},
                            {"emboss", 0.05}, {"func", "slider"}, {"refresh_movement", true}}),
                     A({node(UIT_B, vl::T({{"w", startval}, {"h", h}, {"r", 0.1}, {"colour", args->get(K("colour"))}, {"ref_table", Value(args)},
                                           {"refresh_movement", true}}))}));
    Value label = node(UIT_C, vl::T({{"align", "cm"}, {"minh", h}, {"r", 0.1}, {"minw", 0.8}, {"colour", args->get(K("colour"))}, {"shadow", true}}),
                       A({node(UIT_T, vl::T({{"ref_table", Value(args)}, {"ref_value", "text"}, {"scale", args->get(K("text_scale"))},
                                             {"colour", ui_col("TEXT_LIGHT")}, {"decimal_places", args->get(K("decimal_places"))}}))}));
    Value t = node(UIT_C, vl::T({{"align", "cm"}, {"minw", w}, {"min_h", h}, {"padding", 0.1}, {"r", 0.1}, {"colour", col("CLEAR")},
                                 {"focus_args", Value(vl::T({{"type", "slider"}}))}}),
                   A({bar, label}));
    if (args->get(K("label")).truthy()) {
        double ls = args->get(K("label_scale")).num();
        t = node(UIT_R, vl::T({{"align", "cm"}, {"minh", 1}, {"minw", 1}, {"padding", 0.1 * ls}, {"colour", col("CLEAR")}}),
                 A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0}}),
                         A({node(UIT_T, vl::T({{"text", args->get(K("label"))}, {"scale", ls}, {"colour", ui_col("TEXT_LIGHT")}}))})),
                    node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0}}), A({t}))}));
    }
    return TableRef(t.table());
}

TableRef create_toggle(const TableRef &args) {
    set_default(args, "active_colour", col("RED"));
    set_default(args, "inactive_colour", col("BLACK"));
    set_default(args, "w", 3);
    set_default(args, "h", 0.5);
    set_default(args, "scale", 1);
    set_default(args, "label", "TEST?");
    set_default(args, "label_scale", 0.4);
    set_default(args, "ref_table", Value(new_table()));
    set_default(args, "ref_value", "test");
    double scale = args->get(K("scale")).num(), w = args->get(K("w")).num();
    Sprite *check = icon_sprite(0.5f * (float)scale, 0.5f * (float)scale, 1, 0);
    check->states.visible = false;
    Value info = info_rows(args->get(K("info")), 0.25);
    int uit = args->get(K("col")).truthy() ? UIT_C : UIT_R;
    Value box = node(UIT_C,
                     vl::T({{"align", "cm"}, {"r", 0.1}, {"padding", 0.03}, {"minw", 0.4 * scale}, {"minh", 0.4 * scale}, {"outline_colour", col("WHITE")},
                            {"outline", 1.2 * scale}, {"line_emboss", 0.5 * scale}, {"ref_table", Value(args)}, {"colour", args->get(K("inactive_colour"))},
                            {"button", "toggle_button"}, {"button_dist", 0.2}, {"hover", true}, {"toggle_callback", args->get(K("callback"))},
                            {"func", "toggle"}, {"focus_args", Value(vl::T({{"funnel_to", true}}))}}),
                     A({node(UIT_O, vl::T({{"object", obj(check)}}))}));
    Value t = node(uit, vl::T({{"align", "cm"}, {"padding", 0.1}, {"r", 0.1}, {"colour", col("CLEAR")}, {"focus_args", Value(vl::T({{"funnel_from", true}}))}}),
                   A({node(UIT_C, vl::T({{"align", "cr"}, {"minw", w}}),
                           A({node(UIT_T, vl::T({{"text", args->get(K("label"))}, {"scale", args->get(K("label_scale"))}, {"colour", ui_col("TEXT_LIGHT")}})),
                              node(UIT_B, vl::T({{"w", 0.1}, {"h", 0.1}}))})),
                      node(UIT_C, vl::T({{"align", "cl"}, {"minw", 0.3 * w}}), A({node(UIT_C, vl::T({{"align", "cm"}, {"r", 0.1}, {"colour", col("BLACK")}}), A({box}))}))}));
    if (info.truthy()) t = node(uit, vl::T({{"align", "cm"}}), A({t, info}));
    return TableRef(t.table());
}

TableRef create_option_cycle(const TableRef &args) {
    set_default(args, "colour", col("RED"));
    set_default(args, "options", Value(A({"Option 1", "Option 2"})));
    set_default(args, "current_option", 1);
    Table *opts = args->get(K("options")).table();
    int n = opts->len();
    int cur = (int)args->get(K("current_option")).num();
    args->set("current_option_val", opts->get(cur));
    set_default(args, "scale", 1);
    double scale = args->get(K("scale")).num();
    args->set("w", (args->get(K("w")).truthy() ? args->get(K("w")).num() : 2.5) * scale);
    args->set("h", (args->get(K("h")).truthy() ? args->get(K("h")).num() : 0.8) * scale);
    args->set("text_scale", (args->get(K("text_scale")).truthy() ? args->get(K("text_scale")).num() : 0.5) * scale);
    args->set("l", "<");
    args->set("r", ">");
    set_default(args, "focus_args", Value(new_table()));
    args->get(K("focus_args")).table()->set("type", "cycle");

    Value info = info_rows(args->get(K("info")), 0.3 * scale);
    bool disabled = n < 2;
    TableRef pips = new_table();
    // (Vitalatro: pip_scale, the pips larger; the Vita menus only)
    const double ps = args->get(K("pip_scale")).is_num() ? args->get(K("pip_scale")).num() : 1;
    for (int i = 1; i <= n; i++)
        pips->push(node(UIT_B, vl::T({{"w", 0.1 * scale * ps}, {"h", 0.1 * scale * ps}, {"r", 0.05 * (ps > 1 ? ps : 1)}, {"id", Value("pip_" + std::to_string(i))},
                                      {"colour", cur == i ? col("WHITE") : col("BLACK")}})));
    Value choice_pips;
    if (!args->get(K("no_pips")).truthy()) choice_pips = node(UIT_R, vl::T({{"align", "cm"}, {"padding", (0.05 - (n > 15 ? 0.03 : 0)) * scale * ps}}), pips);
    double ts = args->get(K("text_scale")).num();
    auto arrow = [&](const char *side) {
        return node(UIT_C,
                    vl::T({{"align", "cm"}, {"r", 0.1}, {"minw", (G.F_MOBILE ? 1.2 : 0.6) * scale}, {"hover", !disabled},
                           {"colour", !disabled ? args->get(K("colour")) : col("BLACK")}, {"shadow", !disabled},
                           {"button", !disabled ? Value("option_cycle") : Value()}, {"ref_table", Value(args)}, {"ref_value", side},
                           {"focus_args", Value(vl::T({{"type", "none"}}))}}),
                    A({node(UIT_T, vl::T({{"ref_table", Value(args)}, {"ref_value", side}, {"scale", ts},
                                          {"colour", !disabled ? ui_col("TEXT_LIGHT") : ui_col("TEXT_INACTIVE")}}))}));
    };
    Value mid;
    if (args->get(K("mid")).truthy()) {
        mid = node(UIT_C, vl::T({{"id", "cycle_main"}}),
                   A({node(UIT_R, vl::T({{"align", "cm"}, {"minh", 0.05}}), A({args->get(K("mid"))})), !disabled ? choice_pips : Value()}));
    } else {
        DynaText *dt = new DynaText(vl::T({{"string", Value(A({Value(vl::T({{"ref_table", Value(args)}, {"ref_value", "current_option_val"}}))}))},
                                           {"colours", Value(A({ui_col("TEXT_LIGHT")}))},
                                           {"pop_in", 0},
                                           {"pop_in_rate", 8},
                                           {"reset_pop_in", true},
                                           {"shadow", true},
                                           {"float", true},
                                           {"silent", true},
                                           {"bump", true},
                                           {"scale", ts},
                                           {"non_recalc", true}}));
        Value text_rows = node(UIT_R, vl::T({{"align", "cm"}}),
                               A({node(UIT_R, vl::T({{"align", "cm"}}), A({node(UIT_O, vl::T({{"object", obj(dt)}}))})),
                                  node(UIT_R, vl::T({{"align", "cm"}, {"minh", 0.05}}), A({})), !disabled ? choice_pips : Value()}));
        mid = node(UIT_C,
                   vl::T({{"id", "cycle_main"}, {"align", "cm"}, {"minw", args->get(K("w"))}, {"minh", args->get(K("h"))}, {"r", 0.1},
                          {"padding", 0.05}, {"colour", args->get(K("colour"))}, {"emboss", 0.1}, {"hover", true}, {"can_collide", true},
                          {"on_demand_tooltip", args->get(K("on_demand_tooltip"))}}),
                   A({text_rows}));
    }
    Value id = args->get(K("id"));
    Value t = node(UIT_C,
                   vl::T({{"align", "cm"}, {"padding", 0.1}, {"r", 0.1}, {"colour", col("CLEAR")},
                          {"id", id.truthy() && !args->get(K("label")).truthy() ? id : Value()}, {"focus_args", args->get(K("focus_args"))}}),
                   A({arrow("l"), mid, arrow("r")}));
    if (args->get(K("cycle_shoulders")).truthy()) {
        t = node(UIT_R, vl::T({{"align", "cm"}, {"colour", col("CLEAR")}}),
                 A({shoulder_pip("leftshoulder", -0.1), node(UIT_C, vl::T({{"id", "cycle_shoulders"}, {"padding", 0.1}}), A({t})),
                    shoulder_pip("rightshoulder", 0.1)}));
    } else {
        t = node(UIT_R, vl::T({{"align", "cm"}, {"colour", col("CLEAR")}, {"padding", 0.0}}), A({t}));
    }
    if (args->get(K("label")).truthy() || args->get(K("info")).truthy()) {
        Value label;
        if (args->get(K("label")).truthy())
            label = node(UIT_R, vl::T({{"align", "cm"}}),
                         A({node(UIT_T, vl::T({{"text", args->get(K("label"))}, {"scale", 0.5 * scale}, {"colour", ui_col("TEXT_LIGHT")}}))}));
        t = node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}, {"id", id}}), A({label, t, info}));
    }
    return TableRef(t.table());
}

TableRef create_tabs(const TableRef &args) {
    set_default(args, "colour", col("RED"));
    set_default(args, "tab_alignment", "cm");
    set_default(args, "scale", 1);
    set_default(args, "tab_w", 0);
    set_default(args, "tab_h", 0);
    set_default(args, "text_scale", 0.5);
    double scale = args->get(K("scale")).num();
    Table *tabs = args->get(K("tabs")).table();
    TableRef tab_buttons = new_table();
    Value current_v;
    for (int k = 1; k <= tabs->len(); k++) {
        Value v = tabs->get(k);
        if (fld(v, "chosen").truthy()) {
            args->set("current", Value(vl::T({{"k", k}, {"v", v}})));
            current_v = v;
        }
        std::string label = fld(v, "label").truthy() ? fld(v, "label").to_string() : "";
        tab_buttons->push(Value(UIBox_button(vl::T({{"id", Value("tab_but_" + label)},
                                                    {"ref_table", v},
                                                    {"button", "change_tab"},
                                                    {"label", Value(A({fld(v, "label")}))},
                                                    {"minh", 0.8 * scale},
                                                    {"minw", 2.5 * scale},
                                                    {"col", true},
                                                    {"choice", true},
                                                    {"scale", args->get(K("text_scale"))},
                                                    {"chosen", fld(v, "chosen")},
                                                    {"func", fld(v, "func")},
                                                    {"focus_args", Value(vl::T({{"type", "none"}}))}}))));
    }
    bool shoulders = tabs->len() > 1 && !args->get(K("no_shoulders")).truthy();
    Value fa;
    if (tabs->len() > 1)
        fa = Value(vl::T({{"type", "tab"}, {"nav", "wide"}, {"snap_to", args->get(K("snap_to_nav"))}, {"no_loop", args->get(K("no_loop"))}}));
    Func *tdf = fld(current_v, "tab_definition_function").as<Func>();
    TableRef contents_def = tdf ? TableRef(tdf->call(fld(current_v, "tab_definition_function_args")).table()) : TableRef();
    UIBox *contents = new UIBox(contents_def, vl::T({{"offset", Value(vl::T({{"x", 0}, {"y", 0}}))}}));
    Value buttons = node(UIT_C,
                         vl::T({{"id", args->get(K("no_shoulders")).truthy() ? "no_shoulders" : "tab_shoulders"}, {"ref_table", Value(args)}, {"align", "cm"},
                                {"padding", 0.15}, {"group", 1}, {"collideable", true}, {"focus_args", fa}}),
                         tab_buttons);
    Value top = node(UIT_R, vl::T({{"align", "cm"}, {"colour", col("CLEAR")}}),
                     A({shoulders ? shoulder_pip("leftshoulder", -0.1) : Value(), buttons, shoulders ? shoulder_pip("rightshoulder", 0.1) : Value()}));
    Value body = node(UIT_R,
                      vl::T({{"align", args->get(K("tab_alignment"))}, {"padding", args->get(K("padding")).truthy() ? args->get(K("padding")) : Value(0.1)},
                             {"no_fill", true}, {"minh", args->get(K("tab_h"))}, {"minw", args->get(K("tab_w"))}}),
                      A({node(UIT_O, vl::T({{"id", "tab_contents"}, {"object", obj(contents)}}))}));
    return TableRef(node(UIT_R, vl::T({{"padding", 0.0}, {"align", "cm"}, {"colour", col("CLEAR")}}), A({top, body})).table());
}

TableRef create_button_binding_pip(const TableRef &args) {
    static const std::pair<const char *, int> kMap[] = {
        {"a", 0},          {"b", 1},           {"x", 2},          {"y", 3},         {"leftshoulder", 4}, {"rightshoulder", 5}, {"triggerleft", 6},
        {"triggerright", 7}, {"start", 8},      {"back", 9},       {"dpadup", 10},   {"dpadright", 11},   {"dpaddown", 12},      {"dpadleft", 13},
        {"left", 14},      {"right", 15},      {"leftstick", 16}, {"rightstick", 17}, {"guide", 19}};
    Value button = args->get(K("button"));
    int x = 0;
    for (auto &m : kMap)
        if (button.equals(m.first)) x = m.second;
    if (G.F_SWAP_AB_PIPS && (button.equals("a") || button.equals("b"))) x = 1 - x;
#ifdef VL_VITA
    // no L2/R2 on the Vita: a free L or R stands in for them (game/input.cpp)
    if (x == 6 || x == 7) x -= 2;
#endif
    const std::string &con = G.CONTROLLER->GAMEPAD_CONSOLE;
    SpritePos p;
    p.x = (float)x;
    p.y = con == "Nintendo" ? 2.f : con == "Playstation" ? (G.F_PS4_PLAYSTATION_GLYPHS ? 3.f : 1.f) : 0.f;
    // (the default size grows with large menus: the Vita's SELECT/START pips are unreadable at 0.45)
    float scale = args->get(K("scale")).truthy() ? (float)args->get(K("scale")).num() : 0.45f * (float)small_detail_scale();
    Sprite *s = new Sprite(0, 0, scale, scale, &G.ASSET_ATLAS["gamepad_ui"], p);
    return TableRef(node(UIT_ROOT, vl::T({{"align", "cm"}, {"colour", col("CLEAR")}}), A({node(UIT_O, vl::T({{"object", obj(s)}}))})).table());
}

TableRef overlay_infotip(const Value &text_rows_in) {
    Value text_rows = text_rows_in.is_table() ? text_rows_in : Value(A({"ERROR"}));
    TableRef t = new_table();
    Table *rows = text_rows.table();
    for (int k = 1; k <= rows->len(); k++)
        t->push(node(UIT_R, vl::T({{"align", "cm"}}),
                     A({node(UIT_T, vl::T({{"text", rows->get(k)}, {"colour", ui_col("TEXT_LIGHT")}, {"scale", 0.45}, {"juice", true}, {"shadow", true},
                                           {"lang", rows->get(K("lang"))}}))})));
    return TableRef(node(UIT_ROOT, vl::T({{"align", "cm"}, {"colour", col("CLEAR")}, {"padding", 0.1}}), t).table());
}

namespace {
Value lang_text(LangDef *v, double scale) {
    return node(UIT_T, vl::T({{"text", Value(v->label)}, {"lang", obj(v)}, {"scale", scale}, {"colour", ui_col("TEXT_LIGHT")}, {"shadow", true}}));
}
Value lang_button(LangDef *v, double w, double h, double ts, bool snap) {
    return node(UIT_C, vl::T({{"align", "cm"}, {"func", "beta_lang_alert"}, {"padding", 0.05}, {"r", 0.1}, {"minh", h}, {"minw", w}, {"maxw", w},
                              {"button", v->beta ? "warn_lang" : "change_lang"}, {"ref_table", obj(v)}, {"colour", v->beta ? col("RED") : col("BLUE")},
                              {"hover", true}, {"shadow", true}, {"focus_args", Value(vl::T({{"snap_to", snap}}))}}),
                A({node(UIT_R, vl::T({{"align", "cm"}}), A({lang_text(v, ts)}))}));
}
// rows of `cols` buttons
TableRef lang_rows(const std::vector<LangDef *> &langs, size_t from, size_t to, int cols, double w, double h, double ts, double pad) {
    TableRef rows = new_table(), row = new_table();
    for (size_t i = from; i < to && i < langs.size(); i++) {
        row->push(lang_button(langs[i], w, h, ts, i == from));
        if ((int)row->len() >= cols || i + 1 == to || i + 1 == langs.size()) {
            rows->push(node(UIT_R, vl::T({{"align", "cm"}, {"padding", pad}}), row));
            row = new_table();
        }
    }
    return rows;
}
TableRef language_variant(const std::vector<LangDef *> &langs) {
    ensure_variant_funcs();
    const int v = uv("language_select");
    TableRef contents = new_table();
    if (v == 2) {
        // B: two columns, larger
        contents->push(node(UIT_R, vl::T({{"align", "cm"}}), A({node(UIT_C, vl::T({{"align", "cm"}}), lang_rows(langs, 0, langs.size(), 2, 6.4, 0.82, 0.62, 0.07))})));
    } else if (v == 3) {
        // C: pages of six (two columns of three), very large
        const int per = 6, pages = ((int)langs.size() + per - 1) / per;
        PageFn build = [langs, per](int p) {
            return root_of(lang_rows(langs, (size_t)(p - 1) * per, (size_t)p * per, 2, 6.8, 1.3, 0.85, 0.12));
        };
        contents->push(pager_holder("vl_lang_page", build, 14.6, 4.6));
        contents->push(node(UIT_R, vl::T({{"align", "cm"}}), A({pager_cycle("vl_lang_page", pages, build, 3.6, 0.9)})));
    } else {
        // D: a compact list (two columns) on the left; the chosen language large on the right
        std::vector<LangDef *> ls = langs;
        auto detail = [ls](const Value &a) {
            LangDef *l = ls[(size_t)a.num() - 1];
            TableRef nodes = A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.2}}), A({lang_text(l, 1.0)}))});
            if (l->beta) {
                nodes->push(node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}}), A({tnode(Value("BETA"), 0.6, col("RED"))})));
                for (auto &w : l->warning) nodes->push(node(UIT_R, vl::T({{"align", "cm"}}), A({node(UIT_T, vl::T({{"text", Value(w)}, {"lang", obj(l)}, {"scale", 0.36}, {"colour", ui_col("TEXT_LIGHT")}}))})));
            }
            if (l == G.LANG) nodes->push(node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.15}}), A({tnode(tr("Idioma actual", "Current language"), 0.5, col("GREEN"))})));
            return root_of(nodes);
        };
        Value dfn = detail_fn(detail);
        TableRef rows = new_table(), row = new_table();
        for (size_t i = 0; i < langs.size(); i++) {
            LangDef *l = langs[i];
            row->push(node(UIT_C, vl::T({{"align", "cm"}}),
                           A({detail_item("vl_lang_detail", dfn, Value((double)i + 1), A({lang_text(l, 0.44)}), Value(l->beta ? "warn_lang" : "change_lang"), 3.6,
                                          0.6, l->beta ? col("RED") : col("BLUE"), i == 0, i == 0, vl::T({{"ref_table", obj(l)}}))})));
            if (row->len() >= 2 || i + 1 == langs.size()) {
                rows->push(node(UIT_R, vl::T({{"align", "cm"}}), row));
                row = new_table();
            }
        }
        contents->push(node(UIT_R, vl::T({{"align", "cm"}}),
                            A({node(UIT_C, vl::T({{"align", "cm"}}), rows), node(UIT_C, vl::T({{"minw", 0.2}}), A({})),
                               detail_pane("vl_lang_detail", detail(Value(1.0)), 6.6, 4.8)})));
    }
    return create_UIBox_generic_options(vl::T({{"contents", Value(contents)}}));
}
}  // namespace

TableRef language_selector() {
    std::vector<LangDef *> langs;
    for (auto &kv : G.LANGUAGES)
        if (!kv.second->omit) langs.push_back(kv.second.get());
    // table.sort(langs, a.label < b.label): the labels are unique, so any sort gives this order
    std::sort(langs.begin(), langs.end(), [](LangDef *a, LangDef *b) { return std::strcmp(a->label.c_str(), b->label.c_str()) < 0; });
    if (uv("language_select") >= 2) return language_variant(langs);
    TableRef rows = new_table();
    TableRef row = new_table();
    for (size_t i = 0; i < langs.size(); i++) {
        LangDef *v = langs[i];
        int k = (int)i + 1;
        Value text = node(UIT_T, vl::T({{"text", Value(v->label)}, {"lang", obj(v)}, {"scale", 0.45}, {"colour", ui_col("TEXT_LIGHT")}, {"shadow", true}}));
        row->push(node(UIT_C,
                       vl::T({{"align", "cm"}, {"func", "beta_lang_alert"}, {"padding", 0.05}, {"r", 0.1}, {"minh", 0.7}, {"minw", 4.5},
                              {"button", v->beta ? "warn_lang" : "change_lang"}, {"ref_table", obj(v)}, {"colour", v->beta ? col("RED") : col("BLUE")},
                              {"hover", true}, {"shadow", true}, {"focus_args", Value(vl::T({{"snap_to", k == 1}}))}}),
                       A({node(UIT_R, vl::T({{"align", "cm"}}), A({text}))})));
        if (row->len() >= 3 || k == (int)langs.size()) {
            rows->push(node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.1}}), row));
            row = new_table();
        }
    }
    // (the language feedback link needs G.F_EXTERNAL_LINKS, which is off)
    return create_UIBox_generic_options(vl::T({{"contents", Value(A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}}), rows)}))}}));
}

// ------------------------------------------------------------------ static UI data
namespace {
// G.C.<path> for a colour reference written by the extractor ("UI.TEXT_LIGHT")
Value colour_at(std::string_view path) {
    Value v = Value(G.C);
    while (!path.empty()) {
        size_t dot = path.find('.');
        v = v.get(Value(intern(path.substr(0, dot))));
        path = dot == std::string_view::npos ? std::string_view() : path.substr(dot + 1);
    }
    return v;
}
}  // namespace

// A fresh copy of an extracted UI definition, with its colour references and builder markers
// ({__ui = 'UIBox_button', args = ...}) resolved.
Value ui_data(const Value &v) {
    Table *t = v.table();
    if (!t) return v;
    Value c = t->get(K("__C"));
    if (c.is_str()) return colour_at(c.str());
    Value ui = t->get(K("__ui"));
    if (ui.equals("UIBox_button")) return Value(UIBox_button(TableRef(ui_data(t->get(K("args"))).table())));
    if (ui.equals("create_option_cycle")) return Value(create_option_cycle(TableRef(ui_data(t->get(K("args"))).table())));
    TableRef out = new_table();
    t->each([&](const Value &k, const Value &val) { out->set(k, ui_data(val)); });
    return Value(out);
}

// ------------------------------------------------------------------ credits
namespace {
TableRef ui_credits() {
    static TableRef data;
    if (!data) data = load_data("ui_credits");
    return data;
}

TableRef multiline_credit_text(const Value &lines) {
    TableRef t = new_table();
    for (int i = 1; lines.get(Value(i)).truthy(); i++)
        t->push(node(UIT_R, vl::T({{"align", "cl"}, {"padding", 0}}),
                     A({node(UIT_T, vl::T({{"text", lines.get(Value(i))}, {"scale", 0.28}, {"colour", col("WHITE")}}))})));
    return t;
}

TableRef credits_collabs_tab() {
    if (!G.collab_credits) G.collab_credits = TableRef(ui_data(ui_credits()->get(K("collab_credits"))).table());
    Value middle = node(UIT_R, vl::T({{"align", "cm"}, {"minh", 4.8}, {"minw", 12.3}}),
                        A({node(UIT_O, vl::T({{"id", Value()}, {"func", "CREDITS_check_collab"}, {"object", obj(new Moveable(0, 0, 0, 0))}}))}));
    std::vector<std::string> names;
    G.collab_credits->each([&](const Value &k, const Value &) { names.push_back(k.to_string()); });
    std::sort(names.begin(), names.end());  // table.sort: the names are unique strings
    TableRef options = new_table();
    for (auto &n : names) options->push(Value(n));
    G.viewed_collab = names.empty() ? std::string() : names[0];
    return TableRef(
        node(UIT_ROOT,
             vl::T({{"align", "cm"}, {"padding", 0.2}, {"colour", col("L_BLACK")}, {"r", 0.1}, {"emboss", 0.05}, {"minh", 6}, {"minw", 10}}),
             A({node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.2}, {"outline_colour", col("JOKER_GREY")}, {"r", 0.1}, {"outline", 1}}),
                     A({Value(create_option_cycle(vl::T({{"options", Value(options)},
                                                         {"opt_callback", "change_viewed_collab"},
                                                         {"current_option", 1},
                                                         {"colour", col("RED")},
                                                         {"w", 4},
                                                         {"mid", middle}})))}))}))
            .table());
}

// ---- the credits' layout variants
// the collab tab: the cycle around a W x H middle (filled by viewed_collab_option, below)
TableRef credits_collabs_variant(double W, double H) {
    if (!G.collab_credits) G.collab_credits = TableRef(ui_data(ui_credits()->get(K("collab_credits"))).table());
    Value middle = node(UIT_R, vl::T({{"align", "cm"}, {"minh", H}, {"minw", W}}),
                        A({node(UIT_O, vl::T({{"id", Value()}, {"func", "CREDITS_check_collab"}, {"object", obj(new Moveable(0, 0, 0, 0))}}))}));
    std::vector<std::string> names;
    G.collab_credits->each([&](const Value &k, const Value &) { names.push_back(k.to_string()); });
    std::sort(names.begin(), names.end());
    TableRef options = new_table();
    for (auto &n : names) options->push(Value(n));
    G.viewed_collab = names.empty() ? std::string() : names[0];
    return root_of(A({Value(create_option_cycle(vl::T({{"options", Value(options)}, {"opt_callback", "change_viewed_collab"}, {"current_option", 1},
                                                       {"colour", col("RED")}, {"w", 4}, {"mid", middle}, {"focus_args", Value(vl::T({{"snap_to", true}}))}})))}));
}

// the shallowest node (3 levels at most) with 3 or more parts: what a credits page splits
Table *credits_parts(Table *n) {
    std::vector<std::pair<Table *, int>> q{{n, 0}};
    for (size_t i = 0; i < q.size(); i++) {
        Table *t = q[i].first;
        Table *nodes = t->get(K("nodes")).table();
        if (!nodes) continue;
        int parts = 0;
        for (int j = 1; j <= nodes->len(); j++)
            if (fld(nodes->get(j), "n").num() != UIT_B) parts++;
        if (parts >= 3) return t;
        if (q[i].second < 3)
            for (int j = 1; j <= nodes->len(); j++)
                if (Table *c = nodes->get(j).table()) q.push_back({c, q[i].second + 1});
    }
    return nullptr;
}
// a fresh copy of the tab's definition cut to page p, `parts` per page (gc when they are columns,
// gr when rows; 0: all of them); returns the page count
int credits_select(Value &def, const Value &tabdef, int p, int gc, int gr) {
    def = ui_data(tabdef);
    Table *root = def.table();
    if (Table *cfg = root->get(K("config")).table()) cfg->set("minw", Value()), cfg->set("minh", Value());
    int pages = 1;
    if (Table *parts = credits_parts(root)) {
        Table *nodes = parts->get(K("nodes")).table();
        TableRef keep = new_table();
        for (int j = 1; j <= nodes->len(); j++)
            if (fld(nodes->get(j), "n").num() != UIT_B) keep->push(nodes->get(j));
        const int g = fld(keep->get(1), "n").num() == UIT_C ? gc : gr;
        if (g > 0) {
            pages = (keep->len() + g - 1) / g;
            TableRef sub = new_table();
            for (int j = (p - 1) * g + 1; j <= std::min(keep->len(), p * g); j++) {
                if (sub->len() > 0 && fld(keep->get(j), "n").num() == UIT_C) sub->push(node(UIT_B, vl::T({{"w", 0.4}, {"h", 0.1}})));
                sub->push(keep->get(j));
            }
            parts->set("nodes", Value(sub));
        }
    }
    return pages;
}
// page p of a credits tab, scaled to fill W x H (at most cap times its size)
TableRef credits_text_page(const Value &tabdef, int p, int gc, int gr, double W, double H, double cap) {
    Value def;
    credits_select(def, tabdef, p, gc, gr);
    XY sz = measure(TableRef(def.table()));
    const double k = std::min({cap, W / std::max(0.1, (double)sz.x), H / std::max(0.1, (double)sz.y)});
    credits_select(def, tabdef, p, gc, gr);  // (measuring built a box on that copy: a fresh one)
    scale_tree(def, k);
    def.table()->set("n", (double)UIT_R);
    return root_of(A({node(UIT_R, vl::T({{"align", "cm"}, {"minw", W}, {"minh", H}}), A({def}))}));
}

// the port's own credits, k times larger
TableRef credits_vitalatro(double k) {
    auto row = [k](const char *text, double scale, const char *colour) {
        return node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.08}}), A({tnode(Value(text), scale * k, col(colour), false)}));
    };
    return root_of(A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.3}, {"colour", col("BLACK")}, {"r", 0.1}, {"emboss", 0.05}, {"minw", 10}}),
                           A({node(UIT_C, vl::T({{"align", "cm"}}),
                                   A({row("PS Vita port", 0.5, "WHITE"), row("TheBardockGames", 0.8, "GOLD"), row("github.com/thebardockgames/vitalatro", 0.35, "BLUE")}))}))}));
}

TableRef credits_variant() {
    ensure_variant_funcs();
    const int v = uv("credits");
    Table *data_tabs = ui_credits()->get(K("tabs")).table();
    const int n = data_tabs ? data_tabs->len() : 0;
    // tab i (1..n the game's, n + 1 the port's): its contents in a W x H area
    auto tab_contents = [data_tabs, n, v](int i, double W, double H) -> TableRef {
        if (i == n + 1) return credits_vitalatro(v == 4 ? 1.3 : 1.5);
        Value tab = data_tabs->get(i);
        Value def = fld(tab, "definition");
        if (!def.truthy()) return credits_collabs_variant(W - 1.6, H - 0.6);
        const int gc = v == 3 ? 1 : 2, gr = v == 3 ? 2 : 3;
        const double cap = v == 3 ? 2.0 : 1.6;
        Value d2;
        const int pages = credits_select(d2, def, 1, gc, gr);
        PageFn build = [def, gc, gr, W, H, cap](int p) { return credits_text_page(def, p, gc, gr, W, H, cap); };
        if (pages <= 1) return build(1);
        return root_of(A({pager_holder("vl_cred_page", build), node(UIT_R, vl::T({{"align", "cm"}}), A({pager_cycle("vl_cred_page", pages, build, 3.6, 0.85)}))}));
    };
    std::vector<Value> labels;
    for (int i = 1; i <= n; i++) labels.push_back(fld(data_tabs->get(i), "label"));
    labels.push_back(Value("Vitalatro"));
    if (v == 4) {
        // D: the tabs listed on the left, the chosen one on the right
        auto detail = [tab_contents](const Value &a) { return tab_contents((int)a.num(), 11.8, 5.8); };
        Value dfn = detail_fn(detail);
        TableRef list = new_table();
        for (size_t i = 0; i < labels.size(); i++)
            list->push(detail_item("vl_cred_detail", dfn, Value((double)i + 1), A({tnode(labels[i], 0.5)}), Value(), 3.3, 0.72, col("RED"), i == 0, i == 0));
        return create_UIBox_generic_options(vl::T(
            {{"contents", Value(A({node(UIT_R, vl::T({{"align", "cm"}}),
                                        A({node(UIT_C, vl::T({{"align", "cm"}}), list), node(UIT_C, vl::T({{"minw", 0.15}}), A({})),
                                           detail_pane("vl_cred_detail", detail(Value(1.0)), 12.2, 7)}))}))}}));
    }
    // B, C: the tabs, each split in pages of fewer parts, fitted to the area (C: one part per page)
    TableRef tabs = new_table();
    for (size_t i = 0; i < labels.size(); i++) {
        const int idx = (int)i + 1;
        TableRef t = vl::T({{"label", labels[i]},
                            {"tab_definition_function", Value((Object *)new Func([tab_contents, idx](const Value &) { return Value(tab_contents(idx, 14.6, 5.6)); }))}});
        if (i == 0) t->set("chosen", true);
        tabs->push(Value(t));
    }
    return create_UIBox_generic_options(vl::T(
        {{"contents", Value(A({Value(create_tabs(vl::T({{"tabs", Value(tabs)}, {"snap_to_nav", true}, {"scale", 0.82}, {"text_scale", 0.46}, {"tab_h", 6.6}})))}))}}));
}
}  // namespace

TableRef viewed_collab_option() {
    if (G.viewed_collab.empty()) G.viewed_collab = "The Binding of Isaac";
    Value curr = G.collab_credits->get(Value(G.viewed_collab));
    if (!curr.truthy()) curr = G.collab_credits->get(Value("The Binding of Isaac"));
    if (uv("credits") >= 2) {
        // the variants: the art and artist on the left, the legal text re-wrapped larger on the right
        SpritePos sp;
        sp.x = 2;
        Sprite *art = new Sprite(0, 0, 0.9f * G.CARD_W, 0.9f * G.CARD_H, &G.ASSET_ATLAS[fld(curr, "art").to_string() + "_1"], sp);
        std::string legal = "All rights reserved. No part of this work may be reproduced in any form or by any means\xE2\x80\x94 graphic, electronic, or "
                            "mechanical, including recording, online distribution, or information storage and retrieval systems\xE2\x80\x94without the "
                            "written permission of the publisher or the designated rightsholder, as applicable.";
        std::string ml;
        Value mlt = fld(curr, "ml_text");
        for (int i = 1; mlt.get(Value(i)).truthy(); i++) ml += (i > 1 ? " " : "") + mlt.get(Value(i)).to_string();
        Value artist = fld(curr, "artist"), link = fld(curr, "artist_link");
        TableRef left = A({node(UIT_R, vl::T({{"align", "cm"}, {"colour", col("WHITE")}, {"r", 0.3}}), A({node(UIT_O, vl::T({{"object", obj(art)}, {"can_collide", false}}))}))});
        if (artist.truthy())
            left->push(node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.08}, {"r", 0.1}, {"outline", 0.7}, {"outline_colour", col("WHITE")}}),
                            A({node(UIT_C, vl::T({{"align", "cm"}}),
                                    A({node(UIT_R, vl::T({{"align", "cm"}}), A({tnode(Value("Art created by:"), 0.36, col("WHITE"), false)})),
                                       node(UIT_R, vl::T({{"align", "cm"}}), A({tnode(artist, 0.42, col("GOLD"), false)})),
                                       link.truthy() ? node(UIT_R, vl::T({{"align", "cm"}}), A({tnode(link, 0.34, col("BLUE"), false)})) : Value()}))})));
        TableRef right = A({node(UIT_R, vl::T({{"align", "cl"}, {"padding", 0.04}}), A({paragraph(legal, 46, 0.37, col("WHITE"), "cl")}))});
        if (!ml.empty()) right->push(node(UIT_R, vl::T({{"align", "cl"}, {"padding", 0.04}}), A({paragraph(ml, 46, 0.37, col("WHITE"), "cl")})));
        return TableRef(node(UIT_ROOT, vl::T({{"align", "cm"}, {"colour", col("BLACK")}, {"r", 0.1}, {"padding", 0.1}}),
                             A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}}), A({tnode(Value(G.viewed_collab), 0.62, col("WHITE"), false)})),
                                node(UIT_R, vl::T({{"align", "cm"}}),
                                     A({node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.1}}), left), node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.1}}), right)}))}))
                            .table());
    }
    SpritePos p;
    p.x = 2;
    Sprite *collab_sprite = new Sprite(0, 0, 0.8f * G.CARD_W, 0.8f * G.CARD_H, &G.ASSET_ATLAS[fld(curr, "art").to_string() + "_1"], p);

    Value ml = fld(curr, "ml_text");
    Value artist = fld(curr, "artist"), link = fld(curr, "artist_link");
    auto text_row = [](const Value &text, const Value &colour) {
        return node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0}}),
                    A({node(UIT_T, vl::T({{"text", text}, {"scale", 0.3}, {"colour", colour}}))}));
    };
    Value art_box = artist.truthy()
                        ? node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.07}, {"r", 0.1}, {"outline", 0.7}, {"outline_colour", col("WHITE")}}),
                               A({text_row("Art created by:", col("WHITE")), text_row(artist, col("GOLD")),
                                  link.truthy() ? text_row(link, col("BLUE")) : Value()}))
                        : Value();
    TableRef rights = multiline_credit_text(Value(A({"All rights reserved. No part of this work may be",
                                                     "reproduced in any form or by any means\xE2\x80\x94 graphic,",
                                                     "electronic, or mechanical, including recording,",
                                                     "online distribution, or information storage and retrieval",
                                                     "systems\xE2\x80\x94without the written permission of the publisher",
                                                     "or the designated rightsholder, as applicable."})));
    return TableRef(
        node(UIT_ROOT, vl::T({{"align", "cm"}, {"colour", col("BLACK")}, {"r", 0.1}}),
             A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.1}}),
                     A({node(UIT_T, vl::T({{"text", Value(G.viewed_collab)}, {"scale", 0.5}, {"colour", col("WHITE")}}))})),
                node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0}}),
                     A({node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.1}, {"minw", 9}, {"minh", 4.2}}),
                             A({node(UIT_R, vl::T({{"align", "cl"}, {"padding", 0}}), rights),
                                ml.truthy() ? node(UIT_R, vl::T({{"align", "cl"}, {"padding", 0}}), multiline_credit_text(ml)) : Value()})),
                        node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.1}, {"minw", 3}, {"minh", 4.2}}),
                             A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.0}}),
                                     A({node(UIT_R, vl::T({{"align", "cm"}, {"colour", col("WHITE")}, {"r", 0.3}}),
                                             A({node(UIT_O, vl::T({{"colour", col("BLUE")},
                                                                   {"object", obj(collab_sprite)},
                                                                   {"hover", true},
                                                                   {"can_collide", false}}))}))})),
                                art_box}))}))}))
            .table());
}

TableRef credits() {
    if (uv("credits") >= 2) return credits_variant();
    TableRef tabs = new_table();
    ui_credits()->get(K("tabs")).table()->each([&](const Value &, const Value &tab) {
        Value def = fld(tab, "definition");
        Func *f = def.truthy() ? new Func([def](const Value &) { return ui_data(def); })
                               : new Func([](const Value &) { return Value(credits_collabs_tab()); });
        TableRef t = vl::T({{"label", fld(tab, "label")}, {"tab_definition_function", Value((Object *)f)}});
        if (fld(tab, "chosen").truthy()) t->set("chosen", true);
        tabs->push(Value(t));
    });
    // Vitalatro: the port's own credits, after the game's tabs
    tabs->push(Value(vl::T({{"label", "Vitalatro"}, {"tab_definition_function", Value((Object *)new Func([](const Value &) {
                                auto row = [](const char *text, double scale, const char *colour) {
                                    return node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}}),
                                                A({node(UIT_T, vl::T({{"text", text}, {"scale", scale}, {"colour", col(colour)}}))}));
                                };
                                return node(UIT_ROOT, vl::T({{"align", "cm"}, {"padding", 0.2}, {"colour", col("BLACK")}, {"r", 0.1}, {"emboss", 0.05}, {"minh", 6}, {"minw", 10}}),
                                            A({row("PS Vita port", 0.5, "WHITE"), row("TheBardockGames", 0.8, "GOLD"),
                                               row("github.com/thebardockgames/vitalatro", 0.35, "BLUE")}));
                            }))}})));
    return create_UIBox_generic_options(vl::T(
        {{"contents", Value(A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0}}),
                                    A({Value(create_tabs(vl::T({{"tabs", Value(tabs)}, {"snap_to_nav", true}})))}))}))}}));
}

// ------------------------------------------------------------------ customize deck
namespace {
// the variants' suit page: the face cards (ck times the card size), the art's cycle and the contrast
// toggle, larger
TableRef custom_deck_tab_variant(std::string_view suit) {
    const int v = uv("customize_deck");
    const float ck = v == 3 ? 1.15f : v == 2 ? 1.05f : 1.3f;
    const double cs = v == 3 ? 1.2 : v == 2 ? 1.4 : 1.1;
    const double ls = v == 2 ? 0.72 : 0.6;
    TableRef t = new_table();
    CardArea *face_cards = new CardArea(0, 0, 3.5f * ck * G.CARD_W, 1.15f * ck * G.CARD_H, vl::T({{"card_limit", 3}, {"type", "title"}, {"highlight_limit", 0}}));
    t->push(node(UIT_R, vl::T({{"align", "cm"}, {"colour", col("BLACK")}, {"r", 0.1}, {"padding", 0.07}, {"no_fill", true}}),
                 A({node(UIT_O, vl::T({{"object", obj(face_cards)}}))})));
    TableRef loc_options = new_table();
    if (Table *lo = localize(suit, "collabs").table())
        lo->each([&](const Value &k, const Value &val) { loc_options->set(Value(std::strtod(k.to_string().c_str(), nullptr)), val); });
    int current_option = 1;
    Value custom = fld(fld(Value(G.SETTINGS), "CUSTOM_DECK"), "Collabs").get(Value(suit));
    if (Table *opts = fld(fld(Value(G.COLLABS), "options"), std::string(suit).c_str()).table())
        opts->each([&](const Value &k, const Value &val) {
            if (custom.is_str() && val.is_str() && custom.str() == val.str()) current_option = (int)k.num();
        });
    t->push(node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}}),
                 A({Value(create_option_cycle(vl::T({{"options", Value(loc_options)},
                                                     {"w", v == 3 ? 4.2 : 5.2},
                                                     {"scale", cs},
                                                     {"cycle_shoulders", true},
                                                     {"curr_suit", Value(std::string(suit))},
                                                     {"opt_callback", "change_collab"},
                                                     {"current_option", current_option},
                                                     {"colour", col("RED")},
                                                     {"focus_args", Value(vl::T({{"snap_to", true}, {"nav", "wide"}}))}})))})));
    t->push(node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.04}}),
                 A({node(UIT_C, vl::T({{"align", "cr"}}), label_lines(localize("b_high_contrast_cards"), ls, v == 3 ? 4.2 : 8, "cr", v == 3 ? 14 : 40)),
                    node(UIT_C, vl::T({{"align", "cl"}}),
                         A({Value(create_toggle(vl::T({{"label", " "}, {"label_scale", 0.01}, {"w", 0}, {"scale", 1.2}, {"ref_table", Value(G.SETTINGS)},
                                                       {"ref_value", "colourblind_option"}, {"callback", "refresh_contrast_mode"}})))}))})));
    for (const char *face : {"K", "Q", "J"}) {
        std::string card_code = std::string(suit.substr(0, 1)) + "_" + face;
        Card *card = new Card(0, 0, G.CARD_W * ck, G.CARD_H * ck, G.P_CARDS->get(Value(card_code)), G.P_CENTERS->get(K("c_base")));
        card->no_ui = true;
        face_cards->emplace(card);
    }
    if (v == 3) {  // C: the cards on the left, the art's cycle and the toggle on the right
        Value cards = t->get(1), controls = node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.1}}), A({t->get(2), t->get(3)}));
        t = A({node(UIT_R, vl::T({{"align", "cm"}}), A({node(UIT_C, vl::T({{"align", "cm"}}), A({cards})), controls}))});
    }
    return TableRef(node(UIT_ROOT, vl::T({{"align", "cm"}, {"padding", 0}, {"colour", col("CLEAR")}, {"r", 0.1}}), t).table());
}

TableRef customize_deck_variant() {
    ensure_variant_funcs();
    static const char *const suits[] = {"Spades", "Hearts", "Clubs", "Diamonds"};
    if (uv("customize_deck") == 4) {
        // D: the suits listed on the left (large), the chosen suit's art on the right
        auto detail = [](const Value &a) { return custom_deck_tab_variant(suits[(int)a.num() - 1]); };
        Value dfn = detail_fn(detail);
        TableRef list = new_table();
        for (int i = 0; i < 4; i++)
            list->push(detail_item("vl_deck_detail", dfn, Value((double)i + 1), A({tnode(localize(suits[i], "suits_plural"), 0.62)}), Value(), 3.6, 1.1,
                                   col("RED"), i == 0));
        return create_UIBox_generic_options(vl::T(
            {{"back_func", "options"},
             {"contents", Value(A({node(UIT_R, vl::T({{"align", "cm"}}),
                                        A({node(UIT_C, vl::T({{"align", "cm"}}), list), node(UIT_C, vl::T({{"minw", 0.2}}), A({})),
                                           detail_pane("vl_deck_detail", detail(Value(1.0)), 8.4, 6.2)}))}))}}));
    }
    auto tab = [](const char *suit, bool chosen) {
        TableRef t = vl::T({{"label", localize(suit, "suits_plural")},
                            {"tab_definition_function", Value((Object *)new Func([](const Value &s) { return Value(custom_deck_tab(s.str())); }))},
                            {"tab_definition_function_args", suit}});
        if (chosen) t->set("chosen", true);
        return Value(t);
    };
    return create_UIBox_generic_options(vl::T(
        {{"back_func", "options"},
         {"contents", Value(A({Value(create_tabs(vl::T({{"tabs", Value(A({tab(suits[0], true), tab(suits[1], false), tab(suits[2], false), tab(suits[3], false)}))},
                                                       {"snap_to_nav", true},
                                                       {"no_shoulders", true},
                                                       {"scale", 1.2},
                                                       {"text_scale", 0.62}})))}))}}));
}
}  // namespace

TableRef create_UIBox_customize_deck() {
    if (uv("customize_deck") >= 2) return customize_deck_variant();
    auto tab = [](const char *suit, bool chosen) {
        TableRef t = vl::T({{"label", localize(suit, "suits_plural")},
                            {"tab_definition_function", Value((Object *)new Func([](const Value &s) { return Value(custom_deck_tab(s.str())); }))},
                            {"tab_definition_function_args", suit}});
        if (chosen) t->set("chosen", true);
        return Value(t);
    };
    return create_UIBox_generic_options(vl::T(
        {{"back_func", "options"},
         {"contents",
          Value(A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0}}),
                        A({Value(create_tabs(vl::T({{"tabs", Value(A({tab("Spades", true), tab("Hearts", false), tab("Clubs", false), tab("Diamonds", false)}))},
                                                    {"snap_to_nav", true},
                                                    {"no_shoulders", true}})))}))}))}}));
}

TableRef custom_deck_tab(std::string_view suit) {
    if (uv("customize_deck") >= 2) return custom_deck_tab_variant(suit);
    TableRef t = new_table();
    CardArea *face_cards = new CardArea(0, 0, 4 * G.CARD_W, 1.4f * G.CARD_H, vl::T({{"card_limit", 3}, {"type", "title"}, {"highlight_limit", 0}}));
    t->push(node(UIT_R, vl::T({{"align", "cm"}, {"colour", col("BLACK")}, {"r", 0.1}, {"padding", 0.07}, {"no_fill", true}}),
                 A({node(UIT_O, vl::T({{"object", obj(face_cards)}}))})));

    // the localized names are keyed "1", "2", ...: numbered for the cycle (G.F_BABYNAMES is off)
    TableRef loc_options = new_table();
    if (Table *lo = localize(suit, "collabs").table())
        lo->each([&](const Value &k, const Value &v) { loc_options->set(Value(std::strtod(k.to_string().c_str(), nullptr)), v); });

    int current_option = 1;
    Value custom = fld(fld(Value(G.SETTINGS), "CUSTOM_DECK"), "Collabs").get(Value(suit));
    if (Table *opts = fld(fld(Value(G.COLLABS), "options"), std::string(suit).c_str()).table())
        opts->each([&](const Value &k, const Value &v) {
            if (custom.is_str() && v.is_str() && custom.str() == v.str()) current_option = (int)k.num();
        });

    t->push(node(UIT_R, vl::T({{"align", "cm"}}),
                 A({Value(create_option_cycle(vl::T({{"options", Value(loc_options)},
                                                     {"w", 5.5},
                                                     {"cycle_shoulders", true},
                                                     {"curr_suit", Value(std::string(suit))},
                                                     {"opt_callback", "change_collab"},
                                                     {"current_option", current_option},
                                                     {"colour", col("RED")},
                                                     {"focus_args", Value(vl::T({{"snap_to", true}, {"nav", "wide"}}))}})))})));
    t->push(Value(create_toggle(vl::T({{"label", localize("b_high_contrast_cards")},
                                       {"ref_table", Value(G.SETTINGS)},
                                       {"ref_value", "colourblind_option"},
                                       {"callback", "refresh_contrast_mode"}}))));

    for (const char *face : {"K", "Q", "J"}) {
        std::string card_code = std::string(suit.substr(0, 1)) + "_" + face;
        Card *card = new Card(0, 0, G.CARD_W * 1.2f, G.CARD_H * 1.2f, G.P_CARDS->get(Value(card_code)), G.P_CENTERS->get(K("c_base")));
        card->no_ui = true;
        face_cards->emplace(card);
    }
    return TableRef(
        node(UIT_ROOT, vl::T({{"align", "cm"}, {"padding", 0}, {"colour", col("CLEAR")}, {"r", 0.1}, {"minw", 7}, {"minh", 4.2}}), t).table());
}

// ------------------------------------------------------------------ stats
namespace {
Value profile_of(const Value &n) { return G.PROFILES->get(n); }
Value current_profile() { return profile_of(G.SETTINGS->get(K("profile"))); }

Value dyna(const std::string &s, const Value &colour, double scale) {
    return node(UIT_O, vl::T({{"object", obj(new DynaText(vl::T({{"string", Value(A({Value(s)}))},
                                                                 {"colours", Value(A({colour}))},
                                                                 {"shadow", true},
                                                                 {"float", true},
                                                                 {"scale", scale}})))}}));
}
std::string fmt_int(double v) {
    char b[32];
    std::snprintf(b, sizeof b, "%.14g", v);
    return b;
}
std::string percent(double tally, double of) { return fmt_int(std::floor(0.01 + 100 * tally / of)) + "%"; }
}  // namespace

// functions/misc_functions.lua score_number_scale
double score_number_scale(double scale, const Value &amt) {
    const double E_SWITCH_POINT = 100000000000.0;
    if (!amt.is_num()) return 0.7 * scale;
    double a = amt.num();
    if (a >= E_SWITCH_POINT) return 0.7 * scale;
    if (a >= 1000000) return 14 * 0.75 / (std::floor(std::log(a)) + 4) * scale;
    return 0.75 * scale;
}

TableRef create_progress_box(const Value &profile_progress, bool smaller, double size_k) {
    Value pp = profile_progress.truthy() ? profile_progress : fld(current_profile(), "progress");
    Table *p = pp.table();
    auto ratio = [&](const char *k) { return fld(pp, k)["tally"].num() / fld(pp, k)["of"].num(); };
    // (G.FTP_LOCKED is never set)
    p->set("overall_tally", ratio("discovered") + ratio("deck_stakes") + ratio("joker_stickers") + ratio("challenges"));
    p->set("overall_of", 4);

    double text_scale = (smaller ? 0.7 : 1) * size_k;  // (k: the layout variants' larger box)
    Value bar_colour = fld(profile_of(Value(G.focused_profile)), "all_unlocked").truthy() ? col("RED") : col("BLUE");

    TableRef rows = new_table();
    for (const char *v : {"collection", "challenges", "joker_stickers", "deck_stake_wins"}) {
        const char *k = std::strcmp(v, "collection") == 0        ? "discovered"
                        : std::strcmp(v, "deck_stake_wins") == 0 ? "deck_stakes"
                                                                 : v;
        Value tab = fld(pp, k);
        double tally = fld(tab, "tally").num(), of = fld(tab, "of").num();
        TableRef filling = A({dyna(percent(tally, of), col("WHITE"), 0.55 * text_scale),
                              node(UIT_T, vl::T({{"text", Value(" (" + fmt_int(tally) + "/" + fmt_int(of) + ")")},
                                                 {"scale", 0.35 * size_k},
                                                 {"colour", col("JOKER_GREY")}}))});
        rows->push(node(
            UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}, {"r", 0.1}, {"colour", Value(darken(col("JOKER_GREY"), 0.1f))}, {"emboss", 0.05}}),
            A({node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.05}, {"minw", 3.5 * text_scale}, {"maxw", 3.5 * text_scale}}),
                    G.vita_menus() ? label_lines(localize(std::string("k_") + v), 0.5 * size_k, 3.5 * text_scale, "cm", 14)
                                   : A({node(UIT_T, vl::T({{"text", localize(std::string("k_") + v)},
                                                           {"scale", 0.5 * text_scale},
                                                           {"colour", ui_col("TEXT_LIGHT")},
                                                           {"shadow", true}}))})),
               node(UIT_C,
                    vl::T({{"align", "cl"},
                           {"minh", (smaller ? 0.5 : 0.8) * size_k},
                           {"r", 0.1},
                           {"minw", 3.5 * text_scale},
                           {"colour", col("BLACK")},
                           {"emboss", 0.05},
                           {"progress_bar", Value(vl::T({{"max", of},
                                                         {"ref_table", tab},
                                                         {"ref_value", "tally"},
                                                         {"empty_col", col("BLACK")},
                                                         {"filled_col", Value(adjust_alpha(bar_colour, 0.5f))}}))}}),
                    A({node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.05}, {"r", 0.1}, {"minw", 3.5 * text_scale}}), filling)}))})));
    }
    return TableRef(
        node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}, {"r", 0.1}, {"colour", col("BLACK")}, {"emboss", 0.05}}),
             A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}}),
                     A({node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.05}, {"minw", 3.5 * text_scale}, {"maxw", 3.5 * text_scale}}),
                             A({node(UIT_T, vl::T({{"text", localize("k_progress")}, {"scale", 0.5 * size_k}, {"colour", ui_col("TEXT_LIGHT")}, {"shadow", true}}))})),
                        node(UIT_C,
                             vl::T({{"align", "cl"},
                                    {"minh", 0.6 * size_k},
                                    {"r", 0.1},
                                    {"minw", 3.5 * text_scale},
                                    {"colour", col("BLACK")},
                                    {"emboss", 0.05},
                                    {"progress_bar", Value(vl::T({{"max", fld(pp, "overall_of")},
                                                                  {"ref_table", pp},
                                                                  {"ref_value", "overall_tally"},
                                                                  {"empty_col", col("BLACK")},
                                                                  {"filled_col", Value(adjust_alpha(bar_colour, 0.5f))}}))}}),
                             A({node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.05}, {"r", 0.1}, {"minw", 3.5 * text_scale}}),
                                     A({dyna(percent(fld(pp, "overall_tally").num(), fld(pp, "overall_of").num()), col("WHITE"), 0.55 * size_k)}))}))})),
                node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}}), rows)}))
            .table());
}

// the high score's value nodes, k times the original's size (k: the layout variants)
TableRef high_score_value(const char *score, double k) {
    Value prof = current_profile();
    Value hs = fld(fld(prof, "high_scores"), score);
    if (!hs.truthy()) return nullptr;
    Value amt = fld(hs, "amt");
    TableRef score_tab;
    if (std::strcmp(score, "poker_hand") == 0) {
        Value handname = localize("k_none");
        double amount = 0;
        if (Table *hu = fld(prof, "hand_usage").table())
            hu->each([&](const Value &, const Value &v) {
                if (fld(v, "count").num() > amount) {
                    handname = fld(v, "order");
                    amount = fld(v, "count").num();
                }
            });
        score_tab = A({dyna((amount < 1 ? handname : localize(handname.str(), "poker_hands")).to_string(), col("WHITE"), 0.55 * k),
                       node(UIT_T, vl::T({{"text", Value(" (" + fmt_int(amount) + ")")}, {"scale", 0.45 * k}, {"colour", col("JOKER_GREY")}}))});
    } else if (std::strcmp(score, "most_money") == 0) {
        score_tab = A({dyna(localize("$").to_string() + number_format(amt), col("MONEY"), score_number_scale(0.85, amt) * k)});
    } else if (std::strcmp(score, "win_streak") == 0) {
        Value cur = fld(fld(fld(prof, "high_scores"), "current_streak"), "amt");
        score_tab = A({dyna(number_format(amt), col("WHITE"), score_number_scale(0.85, amt) * k),
                       node(UIT_T, vl::T({{"text", Value(" (" + cur.to_string() + ")")}, {"scale", 0.45 * k}, {"colour", col("JOKER_GREY")}}))});
    } else if (std::strcmp(score, "hand") == 0) {
        Sprite *chip_sprite = new Sprite(0, 0, 0.4f * (float)k, 0.4f * (float)k,
                                         &G.ASSET_ATLAS[G.SETTINGS->get(K("colourblind_option")).truthy() ? "ui_2" : "ui_1"], SpritePos{});
        chip_sprite->states.drag.can = false;
        score_tab = A({node(UIT_C, vl::T({{"align", "cm"}}), A({node(UIT_O, vl::T({{"w", 0.4 * k}, {"h", 0.4 * k}, {"object", obj(chip_sprite)}}))})),
                       node(UIT_C, vl::T({{"align", "cm"}}),
                            A({dyna(number_format(amt), col("RED"), std::min(0.75, score_number_scale(1.5, amt)) * k)}))});
    } else if (std::strcmp(score, "collection") == 0) {
        double tot = fld(hs, "tot").num();
        score_tab = A({node(UIT_C, vl::T({{"align", "cm"}}),
                            A({dyna("%" + fmt_int(std::floor(0.01 + 100 * amt.num() / tot)), col("WHITE"), std::min(0.75, score_number_scale(1.5, amt)) * k),
                               node(UIT_T, vl::T({{"text", Value(" (" + amt.to_string() + "/" + fmt_int(tot) + ")")},
                                                  {"scale", 0.45 * k},
                                                  {"colour", col("JOKER_GREY")}}))}))});
    } else {
        score_tab = A({dyna(number_format(amt), col("FILTER"), score_number_scale(0.85, amt) * k)});
    }
    return score_tab;
}

Value create_UIBox_high_scores_row(const char *score, double k = 1) {
    Value hs = fld(fld(current_profile(), "high_scores"), score);
    TableRef score_tab = high_score_value(score, k);
    if (!score_tab) return Value();
    double label_scale = 0.65 - 0.025 * std::max<double>((double)fld(hs, "label").to_string().size() - 8, 0);
    const double label_w = 3.5 * k, score_w = 4 * k, h = 0.8 * k;
    // (Vita menus: a long label on two lines at a readable size)
    TableRef label = G.vita_menus() ? label_lines(localize(score, "high_scores"), 0.55 * k, label_w, "cm", 14)
                                    : A({node(UIT_T, vl::T({{"text", localize(score, "high_scores")},
                                                            {"scale", label_scale},
                                                            {"colour", ui_col("TEXT_LIGHT")},
                                                            {"shadow", true}}))});
    return node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}, {"r", 0.1}, {"colour", Value(darken(col("JOKER_GREY"), 0.1f))}, {"emboss", 0.05}}),
                A({node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.05}, {"minw", label_w}, {"maxw", label_w}}), label),
                   node(UIT_C, vl::T({{"align", "cl"}, {"minh", h}, {"r", 0.1}, {"minw", score_w}, {"colour", col("BLACK")}, {"emboss", 0.05}}),
                        A({node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.05}, {"r", 0.1}, {"minw", score_w}, {"maxw", score_w}}), score_tab)}))}));
}

namespace {
const char *const kScores[] = {"hand", "furthest_round", "furthest_ante", "poker_hand", "most_money", "win_streak"};

Value card_stats_button(double k, bool snap = false) {
    TableRef fa = vl::T({{"nav", "wide"}});
    if (snap) fa->set("snap_to", true);
    return Value(UIBox_button(vl::T({{"button", "usage"}, {"label", Value(A({localize("k_card_stats")}))}, {"minw", 7.5 * k}, {"minh", 1 * k},
                                     {"scale", 0.5 * k}, {"focus_args", Value(fa)}})));
}

TableRef high_scores_variant() {
    ensure_variant_funcs();
    const int v = uv("stats");
    G.focused_profile = (int)G.SETTINGS->get(K("profile")).num();
    TableRef contents = new_table();
    if (v == 2) {
        // B: one column, larger; the records on page 1, the progress on page 2
        PageFn build = [](int p) {
            if (p == 1) {
                TableRef rows = new_table();
                for (const char *s : kScores) rows->push(create_UIBox_high_scores_row(s, 1.3));
                return root_of(rows, 0.08);
            }
            return root_of(A({Value(create_progress_box(Value(), false, 1.3)), node(UIT_R, vl::T({{"minh", 0.2}}), A({})), card_stats_button(1.1)}));
        };
        contents->push(pager_holder("vl_hs_page", build, 10.4, 8.2));
        contents->push(node(UIT_R, vl::T({{"align", "cm"}}),
                            A({pager_cycle("vl_hs_page", 2, build, 4.2, 0.9, A({tr("Récords", "Records"), localize("k_progress")}))})));
    } else if (v == 3) {
        // C: three tabs, three records (or the progress) each, very large
        auto tab = [](const Value &label, int which, bool chosen) {
            TableRef t = vl::T({{"label", label},
                                {"tab_definition_function", Value((Object *)new Func([](const Value &w) {
                                     int i = (int)w.num();
                                     if (i == 3)
                                         return Value(root_of(
                                             A({Value(create_progress_box(Value(), false, 1.35)), node(UIT_R, vl::T({{"minh", 0.2}}), A({})), card_stats_button(1.15)})));
                                     TableRef rows = new_table();
                                     for (int j = 0; j < 3; j++) rows->push(create_UIBox_high_scores_row(kScores[(i - 1) * 3 + j], 1.7));
                                     return Value(root_of(rows, 0.12));
                                 }))},
                                {"tab_definition_function_args", which}});
            if (chosen) t->set("chosen", true);
            return Value(t);
        };
        TableRef tabs = A({tab(tr("Puntos", "Scores"), 1, true), tab(tr("Récords", "Records"), 2, false), tab(localize("k_progress"), 3, false)});
        contents->push(Value(create_tabs(vl::T({{"tabs", Value(tabs)}, {"snap_to_nav", true}, {"scale", 1.2}, {"text_scale", 0.6}}))));
    } else {
        // D: the records listed on the left; the chosen one's value very large on the right
        auto detail = [](const Value &a) {
            int i = (int)a.num();
            if (i == 7)
                return root_of(A({Value(create_progress_box(Value(), false, 1.12))}));
            if (i == 8)
                return root_of(A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.15}}), label_lines(localize("k_card_stats"), 0.75, 6.5, "cm", 18, col("GOLD"))),
                                  paragraph(lang_es() ? "Las cartas que más has usado: comodines, consumibles y vales."
                                                      : "The cards you have used the most: Jokers, consumables and Vouchers.",
                                            24, 0.5)}));
            const char *s = kScores[i - 1];
            TableRef val = high_score_value(s, 2.1);
            return root_of(A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.15}}), label_lines(localize(s, "high_scores"), 0.8, 7, "cm", 16, col("GOLD"))),
                              node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.2}, {"r", 0.1}, {"colour", col("L_BLACK")}, {"minw", 6.5}, {"minh", 2}, {"emboss", 0.05}}),
                                   val ? val : A({}))}));
        };
        Value dfn = detail_fn(detail);
        TableRef list = new_table();
        for (int i = 0; i < 6; i++)
            list->push(detail_item("vl_hs_detail", dfn, Value((double)i + 1), label_lines(localize(kScores[i], "high_scores"), 0.42, 3.9, "cm", 18),
                                   Value(), 4.1, 0.72, Value(darken(col("JOKER_GREY"), 0.1f)), i == 0, i == 0));
        list->push(detail_item("vl_hs_detail", dfn, Value(7.0), A({tnode(localize("k_progress"), 0.42)}), Value(), 4.1, 0.72,
                               Value(darken(col("JOKER_GREY"), 0.1f)), false));
        list->push(detail_item("vl_hs_detail", dfn, Value(8.0), A({tnode(localize("k_card_stats"), 0.42)}), Value("usage"), 4.1, 0.72, col("RED"), false));
        contents->push(node(UIT_R, vl::T({{"align", "cm"}}),
                            A({node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.03}}), list), node(UIT_C, vl::T({{"minw", 0.2}}), A({})),
                               detail_pane("vl_hs_detail", detail(Value(1.0)), 7.6, 6.2)})));
    }
    return create_UIBox_generic_options(vl::T({{"back_func", "options"}, {"snap_back", true}, {"contents", Value(contents)}}));
}
}  // namespace

TableRef create_UIBox_high_scores() {
    fetch_achievements();
    set_profile_progress();
    set_discover_tallies();
    if (uv("stats") >= 2) return high_scores_variant();
    TableRef scores = A({create_UIBox_high_scores_row("hand"), create_UIBox_high_scores_row("furthest_round"),
                         create_UIBox_high_scores_row("furthest_ante"), create_UIBox_high_scores_row("poker_hand"),
                         create_UIBox_high_scores_row("most_money"), create_UIBox_high_scores_row("win_streak")});
    G.focused_profile = (int)G.SETTINGS->get(K("profile")).num();
    TableRef cheevs = new_table();
    return create_UIBox_generic_options(vl::T(
        {{"back_func", "options"},
         {"snap_back", true},
         {"contents",
          Value(A({node(UIT_C, vl::T({{"align", "cm"}, {"minw", 3}, {"padding", 0.2}, {"r", 0.1}, {"colour", col("CLEAR")}}),
                        A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.1}}), scores)})),
                   node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.1}, {"r", 0.1}, {"colour", col("CLEAR")}}),
                        A({Value(create_progress_box(Value(), false)),
                           Value(UIBox_button(vl::T({{"button", "usage"},
                                                     {"label", Value(A({localize("k_card_stats")}))},
                                                     {"minw", 7.5},
                                                     {"minh", 1},
                                                     {"focus_args", Value(vl::T({{"nav", "wide"}}))}})))})),
                   !G.F_NO_ACHIEVEMENTS ? node(UIT_C, vl::T({{"align", "cm"}, {"r", 0.1}, {"colour", col("CLEAR")}}), cheevs) : Value()}))}}));
}

namespace {
struct UsedCard {
    double count;
    Value key;
};
std::vector<UsedCard> used_cards_of(const Value &_type, const Value &_set, double &max_amt) {
    std::vector<UsedCard> used;
    max_amt = 0;
    if (Table *u = fld(current_profile(), std::string(_type.str()).c_str()).table())
        u->each([&](const Value &k, const Value &v) {
            Value c = G.P_CENTERS->get(k);
            if (c.truthy() && (!_set.truthy() || fld(c, "set").equals(_set.str())) && fld(c, "discovered").truthy()) {
                used.push_back({fld(v, "count").num(), k});
                if (fld(v, "count").num() > max_amt) max_amt = fld(v, "count").num();
            }
        });
    lua_sort(used, [](const UsedCard &a, const UsedCard &b) { return a.count > b.count; });
    return used;
}
// a card shown alone (its own CardArea), at `scale` times the card size
Value lone_card(const Value &center, float scale) {
    Card *card = new Card(0, 0, scale * G.CARD_W, scale * G.CARD_H, Value(), center);
    card->ambient_tilt = 0.8f;
    CardArea *area = new CardArea(G.ROOM->T->x + 0.2f * G.ROOM->T->w / 2, G.ROOM->T->h, G.CARD_W * scale, G.CARD_H * scale,
                                  vl::T({{"card_limit", 2}, {"type", "title"}, {"highlight_limit", 0}}));
    area->emplace(card);
    return node(UIT_O, vl::T({{"object", obj(area)}}));
}
Value card_name(const Value &center) {
    return localize(vl::T({{"type", "name_text"}, {"key", fld(center, "key")}, {"set", fld(center, "set")}}));
}

TableRef usage_variant(const Value &args) {
    ensure_variant_funcs();
    const int v = uv("card_stats");
    Value _type = args[1], _set = args[2];
    double max_amt = 0;
    std::vector<UsedCard> used = used_cards_of(_type, _set, max_amt);
    const char *title = _type.equals("joker_usage") ? "ph_stat_joker" : _type.equals("consumeable_usage") ? "ph_stat_consumable" : "ph_stat_voucher";
    Value count_col = Value(mix_colours(col("FILTER"), col("WHITE"), 0.8f));
    Value secondary = col("SECONDARY_SET");
    Value title_row = node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.08}}),
                           A({node(UIT_B, vl::T({{"w", 0.25}, {"h", 0.25}, {"r", 0.1}, {"colour", col("FILTER")}})), node(UIT_B, vl::T({{"w", 0.1}, {"h", 0.1}})),
                              tnode(localize(title), v == 4 ? 0.42 : 0.5, col("WHITE"))}));
    const int n = std::min<int>(10, (int)used.size());
    if (v == 2 || v == 3) {
        // B: five large cards per page, with their counts and bars; C: a table of five rows per page
        PageFn build = [used, max_amt, v, count_col, secondary](int p) {
            TableRef cols = new_table();
            for (int i = (p - 1) * 5; i < p * 5; i++) {
                const bool has = i < (int)used.size();
                Value center = has ? G.P_CENTERS->get(used[i].key) : Value();
                Value bar_col = has ? secondary.get(fld(center, "set")) : Value();
                if (!bar_col.truthy()) bar_col = col("RED");
                const double frac = has && max_amt > 0 ? used[i].count / max_amt : 0;
                if (v == 2) {
                    cols->push(node(UIT_C, vl::T({{"align", "bm"}, {"minh", 6.4}, {"minw", 2.1}, {"colour", ui_col("TRANSPARENT_DARK")}, {"r", 0.1}, {"padding", 0.05}}),
                                    A({node(UIT_R, vl::T({{"align", "bm"}}),
                                            A({node(UIT_R, vl::T({{"align", "cm"}, {"minh", G.CARD_H + 0.1}, {"minw", G.CARD_W}}),
                                                    has ? A({lone_card(center, 1)}) : A({})),
                                               node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.08}}),
                                                    A({tnode(Value(has ? fmt_int(used[i].count) : std::string("-")), 0.6, count_col)})),
                                               node(UIT_R, vl::T({{"align", "cm"}}),
                                                    A({node(UIT_R, vl::T({{"align", "cm"}, {"minh", has ? std::max(0.2, frac * 2.6) : 0.2}, {"minw", 1.1},
                                                                          {"colour", has ? bar_col : ui_col("TRANSPARENT_LIGHT")}, {"res", 0.15}, {"r", 0.001}}),
                                                            new_table())}))}))})));
                } else {
                    Value name = has ? card_name(center) : Value("-");
                    cols->push(node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.06}, {"r", 0.1}, {"colour", ui_col("TRANSPARENT_DARK")}, {"minw", 12}}),
                                    A({node(UIT_C, vl::T({{"align", "cm"}, {"minw", 0.9}}), A({tnode(Value(std::to_string(i + 1) + "."), 0.6, col("WHITE"))})),
                                       node(UIT_C, vl::T({{"align", "cl"}, {"minw", 5.4}, {"maxw", 5.4}}), A({tnode(name, 0.62, has ? ui_col("TEXT_LIGHT") : count_col)})),
                                       node(UIT_C, vl::T({{"align", "cr"}, {"minw", 1.5}}), A({tnode(Value(has ? fmt_int(used[i].count) : std::string("")), 0.66, count_col)})),
                                       node(UIT_B, vl::T({{"w", 0.25}, {"h", 0.1}})),
                                       node(UIT_C, vl::T({{"align", "cl"}, {"minw", 3.8}, {"minh", 0.5}, {"r", 0.1}, {"colour", col("BLACK")}}),
                                            A({node(UIT_C, vl::T({{"minw", std::max(0.05, frac * 3.8)}, {"minh", 0.5}, {"r", 0.1}, {"colour", has ? bar_col : col("BLACK")}}),
                                                    A({}))}))})));
                }
            }
            return root_of(A({node(v == 2 ? UIT_R : UIT_C, vl::T({{"align", "cm"}, {"padding", 0.08}}), cols)}));
        };
        return root_of(A({title_row, pager_holder("vl_use_page", build), node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.04}}),
                                                                             A({pager_cycle("vl_use_page", 2, build, 3.6, 0.85)}))}),
                       0.08);
    }
    // D: the top ten listed on the left; the chosen card large on the right with its count
    auto detail = [used, max_amt, title](const Value &a) {
        int i = (int)a.num() - 1;
        if (i < 0 || i >= (int)used.size())
            return root_of(A({tnode(Value("-"), 0.8)}));
        Value center = G.P_CENTERS->get(used[i].key);
        return root_of(A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.1}}), label_lines(card_name(center), 0.66, 6.4, "cm", 18, col("GOLD"))),
                          node(UIT_R, vl::T({{"align", "cm"}, {"minh", 1.45 * G.CARD_H + 0.1}}), A({lone_card(center, 1.45f)})),
                          node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.1}}),
                               A({tnode(Value(fmt_int(used[i].count)), 1.1, col("FILTER"))})),
                          node(UIT_R, vl::T({{"align", "cm"}}), A({paragraph(localize(title).to_string(), 30, 0.4)}))}));
    };
    Value dfn = detail_fn(detail);
    TableRef list = new_table();
    for (int i = 0; i < 10; i++) {
        const bool has = i < n;
        Value label = has ? card_name(G.P_CENTERS->get(used[i].key)) : Value("-");
        list->push(detail_item("vl_use_detail", dfn, Value((double)i + 1),
                               A({node(UIT_C, vl::T({{"align", "cl"}, {"minw", 4.1}, {"maxw", 4.1}}), A({tnode(Value(std::to_string(i + 1) + ". " + label.to_string()), 0.46)})),
                                  node(UIT_C, vl::T({{"align", "cr"}, {"minw", 1.1}}), A({tnode(Value(has ? fmt_int(used[i].count) : std::string("")), 0.46, count_col)}))}),
                               Value(), 5.5, 0.56, Value(darken(col("JOKER_GREY"), 0.1f)), i == 0));
    }
    return root_of(A({node(UIT_R, vl::T({{"align", "cm"}}),
                           A({node(UIT_C, vl::T({{"align", "cm"}}), list), node(UIT_C, vl::T({{"minw", 0.2}}), A({})),
                              detail_pane("vl_use_detail", detail(Value(1.0)), 7, 6.6)}))}),
                   0.08);
}
}  // namespace

TableRef create_UIBox_usage(const Value &args) {
    if (uv("card_stats") >= 2) return usage_variant(args);
    Value _type = args[1], _set = args[2];
    struct Used {
        double count;
        Value key;
    };
    std::vector<Used> used_cards;
    double max_amt = 0;
    if (Table *u = fld(current_profile(), std::string(_type.str()).c_str()).table())
        u->each([&](const Value &k, const Value &v) {
            Value c = G.P_CENTERS->get(k);
            if (c.truthy() && (!_set.truthy() || fld(c, "set").equals(_set.str())) && fld(c, "discovered").truthy()) {
                used_cards.push_back({fld(v, "count").num(), k});
                if (fld(v, "count").num() > max_amt) max_amt = fld(v, "count").num();
            }
        });
    Value secondary = col("SECONDARY_SET");
    lua_sort(used_cards, [](const Used &a, const Used &b) { return a.count > b.count; });

    TableRef histograms = new_table();
    Value count_col = Value(mix_colours(col("FILTER"), col("WHITE"), 0.8f));
    for (int i = 0; i < 10; i++) {
        if (i < (int)used_cards.size()) {
            const Used &v = used_cards[i];
            Value center = G.P_CENTERS->get(v.key);
            Card *card = new Card(0, 0, 0.7f * G.CARD_W, 0.7f * G.CARD_H, Value(), center);
            card->ambient_tilt = 0.8f;
            CardArea *cardarea = new CardArea(G.ROOM->T->x + 0.2f * G.ROOM->T->w / 2, G.ROOM->T->h, G.CARD_W * 0.7f, G.CARD_H * 0.7f,
                                              vl::T({{"card_limit", 2}, {"type", "title"}, {"highlight_limit", 0}}));
            cardarea->emplace(card);
            Value bar_col = secondary.get(fld(center, "set"));
            histograms->push(node(
                UIT_C, vl::T({{"align", "bm"}, {"minh", 6.2}, {"colour", ui_col("TRANSPARENT_DARK")}, {"r", 0.1}}),
                A({node(UIT_R, vl::T({{"align", "bm"}}),
                        A({node(UIT_R, vl::T({{"align", "cm"}, {"minh", 0.7 * G.CARD_H + 0.1}}), A({node(UIT_O, vl::T({{"object", obj(cardarea)}}))})),
                           node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.1}}),
                                A({node(UIT_T, vl::T({{"text", Value(fmt_int(v.count))}, {"scale", 0.35}, {"colour", count_col}, {"shadow", true}}))})),
                           node(UIT_R, vl::T({{"align", "cm"}}),
                                A({node(UIT_R, vl::T({{"align", "cm"},
                                                      {"minh", v.count / max_amt * 3.6},
                                                      {"minw", 0.8},
                                                      {"colour", bar_col.truthy() ? bar_col : col("RED")},
                                                      {"res", 0.15},
                                                      {"r", 0.001}}),
                                        new_table())}))}))})));
        } else {
            histograms->push(node(
                UIT_C, vl::T({{"align", "bm"}, {"minh", 6.2}, {"colour", ui_col("TRANSPARENT_DARK")}, {"r", 0.1}}),
                A({node(UIT_R, vl::T({{"align", "bm"}}),
                        A({node(UIT_R, vl::T({{"align", "cm"}, {"minh", 0.7 * G.CARD_H + 0.1}, {"minw", 0.7 * G.CARD_W}}), new_table()),
                           node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.1}}),
                                A({node(UIT_T, vl::T({{"text", "-"}, {"scale", 0.35}, {"colour", count_col}, {"shadow", true}}))})),
                           node(UIT_R, vl::T({{"align", "cm"}}),
                                A({node(UIT_R, vl::T({{"align", "cm"}, {"minh", 0.2}, {"minw", 0.8}, {"colour", ui_col("TRANSPARENT_LIGHT")}, {"res", 0.15}, {"r", 0.001}}),
                                        new_table())}))}))})));
        }
    }
    const char *title = _type.equals("joker_usage")         ? "ph_stat_joker"
                        : _type.equals("consumeable_usage") ? "ph_stat_consumable"
                                                            : "ph_stat_voucher";
    return TableRef(node(UIT_ROOT, vl::T({{"align", "cm"}, {"minw", 3}, {"padding", 0.1}, {"r", 0.1}, {"colour", ui_col("TRANSPARENT_DARK")}}),
                         A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.1}}),
                                 A({node(UIT_B, vl::T({{"w", 0.2}, {"h", 0.2}, {"r", 0.1}, {"colour", col("FILTER")}})),
                                    node(UIT_T, vl::T({{"text", localize(title)}, {"scale", 0.35}, {"colour", col("WHITE")}}))})),
                            node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.1}}), histograms)}))
                        .table());
}

TableRef usage_tabs() {
    auto tab = [](const char *label, Value args, bool chosen) {
        TableRef t = vl::T({{"label", localize(label)},
                            {"tab_definition_function", Value((Object *)new Func([](const Value &a) { return Value(create_UIBox_usage(a)); }))},
                            {"tab_definition_function_args", args}});
        if (chosen) t->set("chosen", true);
        return Value(t);
    };
    TableRef tabs = A({tab("b_stat_jokers", Value(A({"joker_usage"})), true), tab("b_stat_consumables", Value(A({"consumeable_usage"})), false),
                       tab("b_stat_tarots", Value(A({"consumeable_usage", "Tarot"})), false),
                       tab("b_stat_planets", Value(A({"consumeable_usage", "Planet"})), false),
                       tab("b_stat_spectrals", Value(A({"consumeable_usage", "Spectral"})), false),
                       tab("b_stat_vouchers", Value(A({"voucher_usage", "Voucher"})), false)});
    return create_UIBox_generic_options(vl::T(
        {{"back_func", "high_scores"},
         {"contents", Value(A({Value(create_tabs(vl::T({{"tabs", Value(tabs)}, {"tab_h", uv("card_stats") >= 2 ? 0 : 8}, {"snap_to_nav", true}})))}))}}));
}

// ------------------------------------------------------------------ text input
TableRef create_text_input(const TableRef &args) {
    args->set("colour", Value(args->get(K("colour")).truthy() ? args->get(K("colour")).table()->deep_copy() : col("BLUE").table()->deep_copy()));
    args->set("hooked_colour", Value(args->get(K("hooked_colour")).truthy() ? args->get(K("hooked_colour")).table()->deep_copy()
                                                                             : darken(Value(col("BLUE").table()->deep_copy()), 0.3f)));
    auto def = [&](const char *k, const Value &v) {
        if (!args->get(Value(intern(k))).truthy()) args->set(k, v);
    };
    def("w", 2.5);
    def("h", 0.7);
    def("text_scale", 0.4);
    def("max_length", 16);
    def("all_caps", false);
    def("prompt_text", localize("k_enter_text"));
    args->set("current_prompt_text", "");

    Value ref_table = args->get(K("ref_table")), ref_value = args->get(K("ref_value"));
    std::string current = ref_table.get(ref_value).to_string();
    TableRef letters = new_table();
    TableRef text = vl::T({{"ref_table", ref_table}, {"ref_value", ref_value}, {"letters", Value(letters)}, {"current_position", (double)current.size()}});
    TableRef ui_letters = new_table();
    int max_length = (int)args->get(K("max_length")).num();
    double text_scale = args->get(K("text_scale")).num();
    for (int i = 1; i <= max_length; i++) {
        letters->set(i, Value(i <= (int)current.size() ? current.substr(i - 1, 1) : std::string()));
        ui_letters->push(node(UIT_T, vl::T({{"ref_table", Value(letters)},
                                            {"ref_value", i},
                                            {"scale", text_scale},
                                            {"colour", ui_col("TEXT_LIGHT")},
                                            {"id", Value("letter_" + std::to_string(i))}})));
    }
    args->set("text", Value(text));

    Value position_text_colour = Value(lighten(Value(col("BLUE").table()->deep_copy()), 0.4f));
    ui_letters->push(node(UIT_T, vl::T({{"ref_table", Value(args)},
                                        {"ref_value", "current_prompt_text"},
                                        {"scale", text_scale},
                                        {"colour", Value(lighten(Value(args->get(K("colour")).table()->deep_copy()), 0.4f))},
                                        {"id", "prompt"}})));
    ui_letters->push(node(UIT_B, vl::T({{"r", 0.03}, {"w", 0.1}, {"h", 0.4}, {"colour", position_text_colour}, {"id", "position"}, {"func", "flash"}})));

    return TableRef(
        node(UIT_C, vl::T({{"align", "cm"}, {"draw_layer", 1}, {"colour", col("CLEAR")}}),
             A({node(UIT_C, vl::T({{"id", "text_input"}, {"align", "cm"}, {"padding", 0.05}, {"r", 0.1}, {"draw_layer", 2}, {"hover", true},
                                   {"colour", args->get(K("colour"))}, {"minw", args->get(K("w"))}, {"min_h", args->get(K("h"))},
                                   {"button", "select_text_input"}, {"shadow", true}}),
                     A({node(UIT_R, vl::T({{"ref_table", Value(args)}, {"padding", 0.05}, {"align", "cm"}, {"r", 0.1}, {"colour", col("CLEAR")}}),
                             A({node(UIT_R, vl::T({{"ref_table", Value(args)}, {"align", "cm"}, {"r", 0.1}, {"colour", col("CLEAR")}, {"func", "text_input"}}),
                                     ui_letters)}))}))}))
            .table());
}

namespace {
Value create_keyboard_button(const std::string &key, const char *binding) {
    double overall_scale = G.F_MOBILE ? 1.9 : 1;
    std::string key_label = key == "backspace" ? "Backspace" : key == " " ? "Space" : key == "back" ? "Back" : key == "return" ? "Enter" : key;
    double minw = key == " " ? overall_scale * 6 : (key == "return" || key == "backspace" || key == "back") ? overall_scale * 2.5 : overall_scale * 0.8;
    double minh = (key == "return" || key == "backspace") ? 1.5 : key == "back" ? 0.8 : overall_scale * 0.7;
    TableRef b = vl::T({{"label", Value(A({Value(key_label)}))},
                        {"scale", overall_scale * 0.5},
                        {"button", "key_button"},
                        {"ref_table", Value(vl::T({{"key", Value(key == "back" ? std::string("return") : key)}}))},
                        {"minw", minw},
                        {"minh", minh},
                        {"col", true},
                        {"colour", col("GREY")}});
    if (binding)
        b->set("focus_args", Value(vl::T({{"button", binding}, {"orientation", (key == " " || key == "back") ? "cr" : "bm"}, {"set_button_pip", true}})));
    return Value(UIBox_button(b));
}
}  // namespace

TableRef create_keyboard_input(const TableRef &args) {
    const char *keyboard_rows[] = {"1234567890", "QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM", args->get(K("space_key")).truthy() ? " " : nullptr};
    TableRef rows[5];
    for (int k = 0; k < 5; k++) {
        rows[k] = new_table();
        if (!keyboard_rows[k]) continue;
        for (const char *c = keyboard_rows[k]; *c; c++) rows[k]->push(create_keyboard_button(std::string(1, *c), *c == ' ' ? "y" : nullptr));
    }
    Value grey = col("GREY");
    bool side = args->get(K("backspace_key")).truthy() || args->get(K("return_key")).truthy();
    auto row = [&](TableRef nodes) { return node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.07}, {"colour", col("CLEAR")}}), nodes); };
    auto key_row = [&](const char *key, const char *binding) {
        return node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}, {"colour", col("CLEAR")}}), A({create_keyboard_button(key, binding)}));
    };
    Value side_col = side ? node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.05}, {"colour", col("CLEAR")}}),
                                 A({args->get(K("backspace_key")).truthy() ? key_row("backspace", "x") : Value(),
                                    args->get(K("return_key")).truthy() ? key_row("return", "start") : Value(), key_row("back", "b")}))
                          : Value();
    return TableRef(
        node(UIT_ROOT, vl::T({{"align", "cm"}, {"padding", 15}, {"r", 0.1}, {"colour", Value(A({grey[1], grey[2], grey[3], 0.7}))}}),
             A({node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.05}, {"colour", col("CLEAR")}}),
                     A({node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.05}, {"colour", col("BLACK")}, {"emboss", 0.05}, {"r", 0.1}, {"mid", true}}),
                             A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}}),
                                     A({node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.05}, {"colour", col("CLEAR")}}),
                                             A({row(rows[0]), row(rows[1]), row(rows[2]), row(rows[3]), row(rows[4])})),
                                        side_col}))}))}))}))
            .table());
}

// ------------------------------------------------------------------ profiles
TableRef profile_select() {
    if (!G.focused_profile) G.focused_profile = G.SETTINGS->get(K("profile")).truthy() ? (int)G.SETTINGS->get(K("profile")).num() : 1;
    TableRef tabs = new_table();
    for (int i = 1; i <= 3; i++) {
        TableRef t = vl::T({{"label", i},
                            {"tab_definition_function", Value((Object *)new Func([](const Value &p) { return Value(profile_option((int)p.num())); }))},
                            {"tab_definition_function_args", i}});
        if (G.focused_profile == i) t->set("chosen", true);
        tabs->push(Value(t));
    }
    return create_UIBox_generic_options(vl::T(
        {{"padding", 0},
         {"contents", Value(A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0}, {"draw_layer", 1}, {"minw", 4}}),
                                    A({Value(create_tabs(vl::T({{"tabs", Value(tabs)}, {"snap_to_nav", true}})))}))}))}}));
}

namespace {
// the profile's action buttons (fresh), w wide with text scale ts
TableRef profile_buttons(int _profile, const Value &profile_data, double w, double minh, double ts, bool two_line = false) {
    int current = (int)G.SETTINGS->get(K("profile")).num();
    Value prof = G.PROFILES->get(_profile);
    const bool es = lang_es();
    auto button = [&](const Value &colour, const char *func, const char *btn, const Value &text) {
        TableRef label = two_line ? two_lines(text, 14) : A({text});
        TableRef rows = new_table();
        for (int i = 1; i <= label->len(); i++)
            rows->push(node(UIT_R, vl::T({{"align", "cm"}}), A({node(UIT_T, vl::T({{"text", label->get(i)}, {"scale", ts}, {"colour", ui_col("TEXT_LIGHT")}}))})));
        return node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}}),
                    A({node(UIT_C, vl::T({{"align", "cm"}, {"minw", w}, {"maxw", w}, {"minh", minh}, {"padding", 0.12}, {"r", 0.1}, {"hover", true},
                                          {"colour", colour}, {"func", func}, {"button", btn}, {"shadow", true}, {"focus_args", Value(vl::T({{"nav", "wide"}}))}}),
                            rows)}));
    };
    // (the texts the buttons' funcs refresh: the first row's T node)
    auto text_of = [](Value b) { return b.get(K("nodes")).get(1).get(K("nodes")).get(1).get(K("nodes")).get(1).get(K("config")).table(); };
    TableRef out = new_table();
    Value load_text = _profile == current ? localize("b_current_profile") : profile_data.truthy() ? localize("b_load_profile") : localize("b_create_profile");
    Value load_btn = button(col("BLUE"), "can_load_profile", "load_profile", load_text);
    if (!two_line) text_of(load_btn)->set("ref_value", "load_button_text");
    out->push(load_btn);
    out->push(button(col("RED"), "can_delete_profile", "delete_profile", _profile == current ? localize("b_reset_profile") : localize("b_delete_profile")));
    if (_profile == current && !fld(G.PROFILES->get(current), "all_unlocked").truthy())
        out->push(button(col("ORANGE"), "can_unlock_all", "unlock_all", localize("b_unlock_all")));
    else if (fld(prof, "all_unlocked").truthy() && !G.F_NO_ACHIEVEMENTS)
        out->push(node(UIT_R, vl::T({{"align", "cm"}, {"maxw", w}}), A({tnode(localize("k_achievements_disabled"), ts * 0.75)})));
    if (find_pc_import(_profile).found)
        out->push(button(col("GREEN"), "can_import_pc_save", "import_pc_save", Value(es ? "Importar partida de PC" : "Import PC save")));
    if (profile_data.truthy() || _profile == current) {
        const char *export_label = es ? "Exportar para PC" : "Export for PC";
        G.G_TABLE->set("vl_export_text", export_label);
        Value b = button(col("BLUE"), "can_export_pc_save", "export_pc_save", Value(export_label));
        if (!two_line) {
            text_of(b)->set("ref_table", Value(G.G_TABLE));
            text_of(b)->set("ref_value", "vl_export_text");
        }
        out->push(b);
    }
    return out;
}

Value wins_node(const Value &profile_data, double k) {
    if (!profile_data.truthy()) return Value();
    return node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}}),
                A({tnode(Value(localize("k_wins").to_string() + ": "), 0.7 * k),
                   tnode(Value(fld(fld(profile_data, "career_stats"), "c_wins").to_string()), 1 * k, col("RED"))}));
}

Value progress_or_empty(const Value &prof, double k, bool smaller) {
    Value progress = fld(prof, "progress");
    if (progress.truthy() && fld(progress, "discovered").truthy()) return Value(create_progress_box(progress, smaller, k));
    return node(UIT_R, vl::T({{"align", "cm"}}),
                A({node(UIT_C, vl::T({{"align", "cm"}, {"minh", 4 * k}, {"minw", 5.2 * k}, {"colour", col("BLACK")}, {"r", 0.1}}),
                        A({tnode(localize("k_empty_caps"), 0.5 * k, ui_col("TRANSPARENT_LIGHT"))}))}));
}

// the progress as large tiles: the overall one on top and the four parts 2 x 2, or (row) the five in one row
Value progress_tiles(const Value &prof, bool row = false) {
    Value pp = fld(prof, "progress");
    if (!pp.truthy() || !fld(pp, "discovered").truthy()) return progress_or_empty(prof, row ? 1.0 : 1.2, false);
    auto ratio = [&](const char *k) { return fld(pp, k)["tally"].num() / fld(pp, k)["of"].num(); };
    pp.table()->set("overall_tally", ratio("discovered") + ratio("deck_stakes") + ratio("joker_stickers") + ratio("challenges"));
    pp.table()->set("overall_of", 4);
    Value bar_colour = fld(prof, "all_unlocked").truthy() ? col("RED") : col("BLUE");
    const double k = row ? 0.88 : 1;  // (the row's tiles narrower: their texts a bit smaller)
    auto tile = [&](const Value &label, double tally, double of, Value tab, const char *ref, double w, bool counts = true) {
        return node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.08}, {"r", 0.1}, {"minw", w}, {"colour", Value(darken(col("JOKER_GREY"), 0.1f))}, {"emboss", 0.05}}),
                    A({node(UIT_R, vl::T({{"align", "cm"}, {"minh", 0.95}}), label_lines(label, 0.56 * k, w - 0.2, "cm", 14)),
                       node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.04}, {"r", 0.1}, {"minw", w - 0.3}, {"minh", 0.7}, {"colour", col("BLACK")},
                                          {"progress_bar", Value(vl::T({{"max", of}, {"ref_table", tab}, {"ref_value", ref}, {"empty_col", col("BLACK")},
                                                                        {"filled_col", Value(adjust_alpha(bar_colour, 0.5f))}}))}}),
                            A({tnode(Value(percent(tally, of)), 0.7 * k, col("WHITE")),
                               counts ? tnode(Value(" (" + fmt_int(tally) + "/" + fmt_int(of) + ")"), 0.42 * k, col("JOKER_GREY")) : Value()}))}));
    };
    const char *keys[][2] = {{"collection", "discovered"}, {"challenges", "challenges"}, {"joker_stickers", "joker_stickers"}, {"deck_stake_wins", "deck_stakes"}};
    auto part = [&](int i, double w) {
        Value tab = fld(pp, keys[i][1]);
        return tile(localize(std::string("k_") + keys[i][0]), fld(tab, "tally").num(), fld(tab, "of").num(), tab, "tally", w);
    };
    TableRef rows = new_table();
    if (row) {
        TableRef cols = A({tile(localize("k_progress"), fld(pp, "overall_tally").num(), fld(pp, "overall_of").num(), pp, "overall_tally", 3.3, false)});
        for (int i = 0; i < 4; i++) cols->push(node(UIT_C, vl::T({{"minw", 0.1}}), A({}))), cols->push(part(i, 3.3));
        rows->push(node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.06}}), cols));
    } else {
        rows->push(node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.06}}),
                        A({tile(localize("k_progress"), fld(pp, "overall_tally").num(), fld(pp, "overall_of").num(), pp, "overall_tally", 9.3, false)})));
        for (int r = 0; r < 2; r++)
            rows->push(node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.06}}), A({part(r * 2, 4.6), node(UIT_C, vl::T({{"minw", 0.1}}), A({})), part(r * 2 + 1, 4.6)})));
    }
    return node(UIT_R, vl::T({{"align", "cm"}}),
                A({node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.06}, {"r", 0.1}, {"colour", col("BLACK")}, {"emboss", 0.05}}), rows)}));
}

// the profile's layouts, all on one screen (no pages). C (chosen): the name and the wins, the
// progress tiles | the buttons in a column; B: the name and the wins, the five tiles in a row, the
// buttons in a row; D: the name, the tiles | the wins large over the buttons
TableRef profile_variant(int _profile, Value name_row, const Value &profile_data) {
    ensure_variant_funcs();
    const int v = uv("profile");
    Value prof = G.PROFILES->get(_profile);
    scale_tree(name_row, 1.2);
    Value warning = node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0}}),
                         A({node(UIT_T, vl::T({{"id", "warning_text"}, {"text", localize("ph_click_confirm")}, {"scale", 0.5}, {"colour", col("CLEAR")}}))}));
    TableRef nodes = new_table();
    if (v == 4)
        nodes->push(node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.1}, {"minh", 0.8}}), A({name_row})));
    else  // (the wins beside the name, to save a row)
        nodes->push(node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.08}, {"minh", 0.8}}),
                         A({node(UIT_C, vl::T({{"align", "cm"}}), A({name_row})), node(UIT_C, vl::T({{"minw", 0.4}}), A({})),
                            node(UIT_C, vl::T({{"align", "cm"}}), A({wins_node(profile_data, 1)}))})));
    auto column = [](const TableRef &b) { return node(UIT_C, vl::T({{"align", "cm"}}), b); };
    if (v == 2) {
        TableRef b = profile_buttons(_profile, profile_data, 3.3, 0.95, 0.46, true), row = new_table();
        for (int i = 1; i <= b->len(); i++) row->push(node(UIT_C, vl::T({{"align", "cm"}}), A({b->get(i)})));
        nodes->push(node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}}), A({progress_tiles(prof, true)})));
        nodes->push(node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}}), row));
    } else if (v == 4) {
        Value right = node(UIT_C, vl::T({{"align", "cm"}}),
                           A({wins_node(profile_data, 1.3), node(UIT_R, vl::T({{"align", "cm"}}), profile_buttons(_profile, profile_data, 5.0, 0.75, 0.48))}));
        nodes->push(node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}}),
                         A({column(A({progress_tiles(prof)})), node(UIT_C, vl::T({{"minw", 0.2}}), A({})), right})));
    } else {
        nodes->push(node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}}),
                         A({column(A({progress_tiles(prof)})), node(UIT_C, vl::T({{"minw", 0.2}}), A({})),
                            column(profile_buttons(_profile, profile_data, 5.0, 0.95, 0.52))})));  // (one line: the load / export texts refresh)
    }
    nodes->push(warning);
    return TableRef(node(UIT_ROOT, vl::T({{"align", "cm"}, {"colour", col("CLEAR")}}), nodes).table());
}
}  // namespace

TableRef profile_option(int _profile) {
    set_discover_tallies();
    G.focused_profile = _profile;
    G.load_profile(G.focused_profile);
    Value profile_data = G.FILES->get(Value(std::to_string(_profile) + "/profile.jkr"));
    if (!profile_data.is_table() || profile_data.table()->empty() || fld(profile_data, "deleted").truthy()) profile_data = Value();
    if (profile_data.truthy() && !fld(profile_data, "name").truthy()) profile_data.table()->set("name", Value("P" + std::to_string(_profile)));
    Value prof = G.PROFILES->get(_profile);
    prof.table()->set("name", profile_data.truthy() ? fld(profile_data, "name") : Value(""));

    const double lwidth = 1, rwidth = 1, scale = 1;
    G.CHECK_PROFILE_DATA = -1;
    int current = (int)G.SETTINGS->get(K("profile")).num();
    Value name_row =
        (_profile == current || !profile_data.truthy())
            ? node(UIT_R, vl::T({{"align", "cm"}}),
                   A({Value(create_text_input(vl::T({{"w", 4},
                                                     {"max_length", 16},
                                                     {"prompt_text", localize("k_enter_name")},
                                                     {"ref_table", prof},
                                                     {"ref_value", "name"},
                                                     {"extended_corpus", true},
                                                     {"keyboard_offset", 2},
                                                     {"callback", Value((Object *)new Func([](const Value &) {
                                                          G.save_settings();
                                                          G.FILE_HANDLER->set("force", true);
                                                          return Value();
                                                      }))}})))}))
            : node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.1}, {"minw", 4}, {"r", 0.1}, {"colour", col("BLACK")}, {"minh", 0.6}}),
                   A({node(UIT_T, vl::T({{"text", fld(prof, "name")}, {"scale", 0.45}, {"colour", col("WHITE")}}))}));
    if (uv("profile") >= 2) return profile_variant(_profile, name_row, profile_data);
    Value progress = fld(prof, "progress");
    Value progress_col = (progress.truthy() && fld(progress, "discovered").truthy())
                             ? Value(create_progress_box(progress, true))
                             : node(UIT_C, vl::T({{"align", "cm"}, {"minh", 4}, {"minw", 5.2}, {"colour", col("BLACK")}, {"r", 0.1}}),
                                    A({node(UIT_T, vl::T({{"text", localize("k_empty_caps")}, {"scale", 0.5}, {"colour", ui_col("TRANSPARENT_LIGHT")}}))}));
    Value wins = profile_data.truthy()
                     ? node(UIT_R, vl::T({{"align", "cm"}}),
                            A({node(UIT_C, vl::T({{"align", "cm"}, {"minw", lwidth}}),
                                    A({node(UIT_T, vl::T({{"text", localize("k_wins")}, {"colour", ui_col("TEXT_LIGHT")}, {"scale", scale * 0.7}}))})),
                               node(UIT_C, vl::T({{"align", "cm"}}),
                                    A({node(UIT_T, vl::T({{"text", ": "}, {"colour", ui_col("TEXT_LIGHT")}, {"scale", scale * 0.7}}))})),
                               node(UIT_C, vl::T({{"align", "cl"}, {"minw", rwidth}}),
                                    A({node(UIT_T, vl::T({{"text", Value(fld(fld(profile_data, "career_stats"), "c_wins").to_string())},
                                                          {"colour", col("RED")},
                                                          {"shadow", true},
                                                          {"scale", 1 * scale}}))}))}))
                     : Value();
    auto button = [&](double minw, double maxw, double minh, const Value &colour, const char *func, const char *btn, const Value &text, double tscale) {
        return node(UIT_R, vl::T({{"align", "cm"}, {"minw", minw}, {"maxw", maxw}, {"minh", minh}, {"padding", 0.2}, {"r", 0.1}, {"hover", true},
                                  {"colour", colour}, {"func", func}, {"button", btn}, {"shadow", true},
                                  {"focus_args", Value(vl::T({{"nav", "wide"}}))}}),
                    A({node(UIT_T, vl::T({{"text", text}, {"scale", tscale}, {"colour", ui_col("TEXT_LIGHT")}}))}));
    };
    Value load_text = _profile == current        ? localize("b_current_profile")
                      : profile_data.truthy() ? localize("b_load_profile")
                                              : localize("b_create_profile");
    Value load_btn = button(4, 4, 0.8, col("BLUE"), "can_load_profile", "load_profile", load_text, 0.5);
    // (Vita menus: the small buttons' text larger; the Vitalatro buttons in Spanish for es_*)
    const double bs = G.vita_menus() ? 0.42 : 0.3, bw = G.vita_menus() ? 4.2 : 3;
    const bool es = G.LANG && G.LANG->key.compare(0, 2, "es") == 0;
    const char *export_label = es ? "Exportar para PC" : "Export for PC";
    load_btn.table()->get(K("nodes"))[1]["config"].table()->set("ref_value", "load_button_text");
    // Vitalatro: "Export for PC"; its text says where the files went once pressed (export_pc_save)
    G.G_TABLE->set("vl_export_text", export_label);
    Value export_btn = button(bw, bw + 1, 0.6, col("BLUE"), "can_export_pc_save", "export_pc_save", Value(export_label), bs);
    export_btn.table()->get(K("nodes"))[1]["config"].table()->set("ref_table", Value(G.G_TABLE));
    export_btn.table()->get(K("nodes"))[1]["config"].table()->set("ref_value", "vl_export_text");
    bool all_unlocked = fld(prof, "all_unlocked").truthy();
    Value third =
        (_profile == current && !fld(G.PROFILES->get(current), "all_unlocked").truthy())
            ? node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0}, {"minh", 0.7}}),
                   A({button(bw, bw + 1, 0.6, col("ORANGE"), "can_unlock_all", "unlock_all", localize("b_unlock_all"), bs)}))
            : node(UIT_R, vl::T({{"align", "cm"}, {"minw", 3}, {"maxw", 4}, {"minh", 0.7}}),
                   A({(all_unlocked && !G.F_NO_ACHIEVEMENTS)
                          ? node(UIT_T, vl::T({{"text", localize("k_achievements_disabled")}, {"scale", 0.3}, {"colour", ui_col("TEXT_LIGHT")}}))
                          : Value()}));
    // (a profile with data is taller than an empty one, and one with a PC save to import has one more
    // button: every tab gets the height of the tallest, so that the menu, drawn zoomed to fill the
    // screen, does not change its size from one tab to the next)
    const bool any_import = find_pc_import(1).found || find_pc_import(2).found || find_pc_import(3).found;
    return TableRef(
        node(UIT_ROOT, vl::T({{"align", "cm"}, {"colour", col("CLEAR")}, {"minh", any_import ? 7.2 : 6.25}}),
             A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.1}, {"minh", 0.8}}), A({name_row})),
                node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.1}}),
                     A({node(UIT_C, vl::T({{"align", "cm"}, {"minw", 6}}), A({progress_col})),
                        node(UIT_C, vl::T({{"align", "cm"}, {"minh", 4}}),
                             A({node(UIT_R, vl::T({{"align", "cm"}, {"minh", 1}}), A({wins})),
                                node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.2}}),
                                     A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0}}), A({load_btn})),
                                        node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0}, {"minh", 0.7}}),
                                             A({button(bw, bw + 1, 0.6, col("RED"), "can_delete_profile", "delete_profile",
                                                       _profile == current ? localize("b_reset_profile") : localize("b_delete_profile"), bs)})),
                                        third,
                                        // Vitalatro: a PC save to import (memory card or VPK), see import_pc_save
                                        find_pc_import(_profile).found
                                            ? node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0}, {"minh", 0.7}}),
                                                   A({button(bw, bw + 1, 0.6, col("GREEN"), "can_import_pc_save", "import_pc_save",
                                                             Value(es ? "Importar partida de PC" : "Import PC save"), bs)}))
                                            : Value(),
                                        // Vitalatro: the slot's files for the PC game (export/<n>/), see export_pc_save
                                        profile_data.truthy() || _profile == current
                                            ? node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0}, {"minh", 0.7}}), A({export_btn}))
                                            : Value()}))}))})),
                node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0}}),
                     A({node(UIT_T, vl::T({{"id", "warning_text"}, {"text", localize("ph_click_confirm")}, {"scale", 0.4}, {"colour", col("CLEAR")}}))}))}))
            .table());
}

// ------------------------------------------------------------------ collection
namespace {
Value pool(const char *name) { return G.P_CENTER_POOLS->get(Value(intern(name))); }
int pool_len(const char *name) { return pool(name).table() ? pool(name).table()->len() : 0; }

// G.your_collection[j] = CardArea(G.ROOM.T.x + 0.2*G.ROOM.T.w/2, G.ROOM.T.h, w, h, config)
CardArea *collection_area(float w, float h, TableRef config) {
    return new CardArea(G.ROOM->T->x + 0.2f * G.ROOM->T->w / 2, G.ROOM->T->h, w, h, config);
}
TableRef area_rows(const std::vector<CardArea *> &areas, double padding) {
    TableRef t = new_table();
    for (CardArea *a : areas)
        t->push(node(UIT_R, vl::T({{"align", "cm"}, {"padding", padding}, {"no_fill", true}}), A({node(UIT_O, vl::T({{"object", obj(a)}}))})));
    return t;
}
Card *collection_card(CardArea *a, const Value &front, const Value &center, float scale = 1) {
    return new Card(a->T->x + a->T->w / 2, a->T->y, G.CARD_W * scale, G.CARD_H * scale, front, center);
}
TableRef page_options(int pages, int shown_pages) {
    TableRef t = new_table();
    for (int i = 1; i <= pages; i++)
        t->push(Value(localize("k_page").to_string() + " " + std::to_string(i) + "/" + std::to_string(shown_pages)));
    return t;
}
Value page_cycle(TableRef options, const char *callback, bool focus_first) {
    TableRef a = vl::T({{"options", Value(options)},
                        {"w", 4.5},
                        {"cycle_shoulders", true},
                        {"opt_callback", callback},
                        {"current_option", 1},
                        {"colour", col("RED")},
                        {"no_pips", true},
                        {"focus_args", Value(vl::T({{"snap_to", true}, {"nav", "wide"}}))}});
    (void)focus_first;
    return Value(create_option_cycle(a));
}
TableRef black_box_rows(TableRef deck_tables) {
    return TableRef(node(UIT_R, vl::T({{"align", "cm"}, {"minw", 2.5}, {"padding", 0.1}, {"r", 0.1}, {"colour", col("BLACK")}, {"emboss", 0.05}}), deck_tables)
                        .table());
}

// ---- the collection's layout variants
struct CollItem {
    const char *button, *label, *count, *id, *colour_set;  // (colour_set: a SECONDARY_SET colour)
};
const CollItem kCollItems[] = {
    {"your_collection_jokers", "b_jokers", "jokers", "your_collection_jokers", nullptr},
    {"your_collection_decks", "b_decks", "backs", nullptr, nullptr},
    {"your_collection_vouchers", "b_vouchers", "vouchers", "your_collection_vouchers", nullptr},
    {"your_collection_tarots", "b_tarot_cards", "tarots", "your_collection_tarots", "Tarot"},
    {"your_collection_planets", "b_planet_cards", "planets", "your_collection_planets", "Planet"},
    {"your_collection_spectrals", "b_spectral_cards", "spectrals", "your_collection_spectrals", "Spectral"},
    {"your_collection_enhancements", "b_enhanced_cards", nullptr, nullptr, nullptr},
    {"your_collection_seals", "b_seals", nullptr, "your_collection_seals", nullptr},
    {"your_collection_editions", "b_editions", "editions", "your_collection_editions", nullptr},
    {"your_collection_boosters", "b_booster_packs", "boosters", "your_collection_boosters", nullptr},
    {"your_collection_tags", "b_tags", "tags", "your_collection_tags", nullptr},
    {"your_collection_blinds", "b_blinds", "blinds", "your_collection_blinds", nullptr},
};
Value coll_colour(const CollItem &it) { return it.colour_set ? col("SECONDARY_SET")[it.colour_set] : col("RED"); }
std::string coll_count(const CollItem &it) {
    if (!it.count) return "";
    Value c = fld(Value(G.DISCOVER_TALLIES), it.count);
    return fld(c, "tally").to_string() + " / " + fld(c, "of").to_string();
}
// a collection button: its label (ts) and count (cs) on one row or two
Value coll_button(const CollItem &it, double w, double h, double ts, double cs, bool one_row, bool snap = false) {
    std::string count = coll_count(it);
    Value lang_en = Value((Object *)G.LANGUAGES["en-us"].get());
    Value count_node = count.empty() ? Value()
                                     : node(UIT_T, vl::T({{"text", Value(count)}, {"scale", cs}, {"lang", lang_en}, {"colour", Value(A({1, 1, 1, 0.9}))}}));
    TableRef rows = one_row ? A({node(UIT_R, vl::T({{"align", "cm"}}),
                                      A({node(UIT_C, vl::T({{"align", "cl"}, {"minw", w - 2.4}, {"maxw", w - 2.4}}), A({tnode(localize(it.label), ts)})),
                                         node(UIT_C, vl::T({{"align", "cr"}, {"minw", 2}}), A({count_node}))}))})
                            : A({node(UIT_R, vl::T({{"align", "cm"}, {"maxw", w - 0.2}}), A({tnode(localize(it.label), ts)})),
                                 count.empty() ? Value() : node(UIT_R, vl::T({{"align", "cm"}}), A({count_node}))});
    TableRef cfg = vl::T({{"align", "cm"}, {"minw", w}, {"minh", h}, {"padding", 0.08}, {"r", 0.1}, {"hover", true}, {"shadow", true},
                          {"colour", coll_colour(it)}, {"button", it.button}});
    if (it.id) cfg->set("id", it.id);
    if (snap) cfg->set("focus_args", Value(vl::T({{"snap_to", true}})));
    return node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}}), A({node(UIT_C, cfg, rows)}));
}

TableRef your_collection_variant() {
    ensure_variant_funcs();
    const int v = uv("collection");
    TableRef contents = new_table();
    if (v == 2) {
        // B: one column of large buttons, six per page
        PageFn build = [](int p) {
            G.REFRESH_ALERTS = true;
            TableRef rows = new_table();
            for (int i = (p - 1) * 6; i < p * 6; i++) rows->push(coll_button(kCollItems[i], 8.6, 1.0, 0.66, 0.5, true, i % 6 == 0));
            return root_of(rows);
        };
        contents->push(pager_holder("vl_coll_page", build));
        contents->push(node(UIT_R, vl::T({{"align", "cm"}}), A({pager_cycle("vl_coll_page", 2, build, 4, 0.9)})));
    } else if (v == 3) {
        // C: four tabs of three very large buttons
        auto tab = [](const Value &label, int which, bool chosen) {
            TableRef t = vl::T({{"label", label},
                                {"tab_definition_function", Value((Object *)new Func([](const Value &w) {
                                     G.REFRESH_ALERTS = true;
                                     int i0 = ((int)w.num() - 1) * 3;
                                     TableRef rows = new_table();
                                     for (int i = i0; i < i0 + 3; i++) rows->push(coll_button(kCollItems[i], 8.4, 1.45, 0.8, 0.52, false, i == i0));
                                     return Value(root_of(rows));
                                 }))},
                                {"tab_definition_function_args", which}});
            if (chosen) t->set("chosen", true);
            return Value(t);
        };
        TableRef tabs = A({tab(tr("Cartas", "Cards"), 1, true), tab(tr("Consumibles", "Consumables"), 2, false), tab(tr("Mejoras", "Modifiers"), 3, false),
                           tab(tr("Otros", "Other"), 4, false)});
        contents->push(Value(create_tabs(vl::T({{"tabs", Value(tabs)}, {"snap_to_nav", true}, {"scale", 1.1}, {"text_scale", 0.52}}))));
    } else {
        // D: the sections listed on the left; the chosen one's progress large on the right
        auto detail = [](const Value &a) {
            const CollItem &it = kCollItems[(int)a.num() - 1];
            TableRef nodes = A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.15}}), label_lines(localize(it.label), 0.85, 6.6, "cm", 14, col("GOLD")))});
            if (it.count) {
                Value c = fld(Value(G.DISCOVER_TALLIES), it.count);
                double tally = fld(c, "tally").num(), of = std::max(1.0, fld(c, "of").num());
                nodes->push(node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.1}}), A({tnode(Value(coll_count(it)), 1.0, col("WHITE"))})));
                nodes->push(node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}}),
                                 A({node(UIT_C, vl::T({{"align", "cl"}, {"minw", 5.5}, {"minh", 0.45}, {"r", 0.1}, {"colour", col("L_BLACK")}}),
                                         A({node(UIT_C, vl::T({{"minw", std::max(0.1, 5.5 * tally / of)}, {"minh", 0.45}, {"r", 0.1}, {"colour", coll_colour(it)}}),
                                                 A({}))}))})));
            }
            nodes->push(node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.2}}), A({tnode(tr("Pulsa para abrir", "Press to open"), 0.45, ui_col("TEXT_INACTIVE"))})));
            return root_of(nodes);
        };
        Value dfn = detail_fn(detail);
        TableRef list = new_table();
        for (int i = 0; i < 12; i++) {
            const CollItem &it = kCollItems[i];
            Value item = detail_item("vl_coll_detail", dfn, Value((double)i + 1), A({tnode(localize(it.label), 0.44)}), Value(it.button), 4.8, 0.52,
                                     coll_colour(it), i == 0, i == 0);
            if (it.id) item.table()->get(K("nodes")).get(1).get(K("config")).table()->set("id", it.id);
            list->push(item);
        }
        contents->push(node(UIT_R, vl::T({{"align", "cm"}}),
                            A({node(UIT_C, vl::T({{"align", "cm"}}), list), node(UIT_C, vl::T({{"minw", 0.2}}), A({})),
                               detail_pane("vl_coll_detail", detail(Value(1.0)), 7.2, 5.5)})));
    }
    return create_UIBox_generic_options(vl::T({{"back_func", G.STAGE == RUN ? "options" : "exit_overlay_menu"}, {"contents", Value(contents)}}));
}

// the card pages' grids: rows x cols cards of `scale` (the card's own size times it)
struct CollGrid {
    int rows, cols;
    float scale;
};
CollGrid coll_grid(const std::string &kind, int v) {
    const bool booster = kind == "Booster", voucher = kind == "Voucher";
    // (the vouchers come in pairs, base and upgrade: an even number per row keeps each pair together)
    if (v == 2) {
        // (a row that fills the panel leaves no room for the tilted cards: they touched its border)
        if (kind == "Seal") return {1, 4, 1.2f};
        if (kind == "Edition") return {1, 5, 1.15f};
        if (kind == "Enhanced") return {1, 4, 1.15f};
        if (voucher) return {1, 4, 1.25f};
        if (booster) return {1, 4, 1.0f};
        if (kind == "Joker") return {2, 4, 1.2f};
        return {1, 5, 1.2f};
    }
    if (v == 3) {
        if (kind == "Seal" || kind == "Enhanced" || voucher) return {1, 4, 0.95f};
        if (booster) return {1, 4, 0.8f};
        return {1, 5, 0.9f};
    }
    if (kind == "Seal") return {2, 2, 0.95f};
    if (kind == "Edition") return {2, 3, 0.9f};
    if (voucher) return {3, 2, 0.72f};
    if (booster) return {2, 3, 0.55f};
    return {3, 3, 0.7f};
}
int coll_total(const std::string &kind) { return kind == "Edition" ? 5 : pool_len(kind.c_str()); }

// a page's cards for the variants: index (page-1)*rows*cols + (row-1)*cols + i
void collection_fill_variant(const std::string &kind, int page) {
    const int v = uv(coll_screen(kind));
    CollGrid g = coll_grid(kind, v);
    auto &yc = G.your_collection;
    static const char *const eds[] = {"base", "foil", "holo", "polychrome", "negative"};
    for (size_t j = 1; j <= yc.size(); j++)
        for (int i = 1; i <= g.cols; i++) {
            const int idx = (page - 1) * g.rows * g.cols + ((int)j - 1) * g.cols + i;
            if (idx > coll_total(kind)) break;
            CardArea *a = yc[j - 1].get();
            Card *card = nullptr;
            if (kind == "Seal") {
                card = collection_card(a, G.P_CARDS->get(K("empty")), G.P_CENTERS->get(K("c_base")), g.scale);
                card->set_seal(fld(pool("Seal")[idx], "key"), true);
            } else if (kind == "Enhanced") {
                card = collection_card(a, G.P_CARDS->get(K("empty")), pool("Enhanced")[idx], g.scale);
            } else if (kind == "Edition") {
                Value center = G.P_CENTERS->get(Value(std::string("e_") + eds[idx - 1]));
                card = collection_card(a, G.P_CARDS->get(K("empty")), center, g.scale);
                card->start_materialize();
                if (fld(center, "discovered").truthy()) card->set_edition(Value(vl::T({{eds[idx - 1], true}})), true, true);
            } else {
                Value center = pool(kind.c_str())[idx];
                if (!center.truthy()) break;
                Value front = (page == 1 || kind == "Booster") ? Value() : G.P_CARDS->get(K("empty"));
                card = collection_card(a, front, center, kind == "Booster" ? 1.27f * g.scale : g.scale);
                if (kind == "Joker") card->sticker = get_joker_win_sticker(center);
                else card->start_materialize(nullptr, i > 1 || j > 1);
                if (kind == "Voucher" && page == 1) card->ability->set("order", idx);
            }
            card->no_ui = v != 2;  // (C, D: the description goes to the detail pane, not a popup)
            a->emplace(card);
        }
    for (auto &a : yc)
        for (auto &c : a->cards) c->update_alert();
}

TableRef collection_cards_variant(const std::string &kind) {
    ensure_variant_funcs();
    if (!G.FUNCS_T.count("vl_collection_page"))
        G.FUNCS_T["vl_collection_page"] = [](const TableRef &a) {
            Value cc = a ? a->get(K("cycle_config")) : Value();
            if (!cc.truthy()) return;
            Controller::NoSnap keep_focus(*G.CONTROLLER);
            for (auto &area : G.your_collection)
                for (int i = (int)area->cards.size() - 1; i >= 0; i--) {
                    Card *c = area->remove_card(area->cards[i].get());
                    if (c) c->remove();
                }
            collection_fill_variant(std::string(fld(cc, "vl_kind").str()), (int)fld(cc, "current_option").num());
            // (the detail pane: the new page's first card)
            UIBox *o = overlay_box();
            UIElement *h = o ? o->get_UIE_by_ID("vl_card_detail") : nullptr;
            Card *first = !G.your_collection.empty() && !G.your_collection[0]->cards.empty() ? G.your_collection[0]->cards[0].get() : nullptr;
            if (h && first) {
                h->config->set("vl_card", Value((Object *)first));
                replace_object(h, card_detail_def(first, h->config->get(K("vl_k")).num(), h->config->get(K("vl_w")).num(), h->config->get(K("vl_h")).num(),
                                                  h->config->get(K("vl_beside")).truthy()));
            }
        };
    const int v = uv(coll_screen(kind));
    CollGrid g = coll_grid(kind, v);
    auto &yc = G.your_collection;
    yc.clear();
    const bool special = kind == "Seal" || kind == "Edition" || kind == "Enhanced";
    const float card_scale = kind == "Booster" ? 1.27f * g.scale : g.scale;
    for (int j = 1; j <= g.rows; j++)
        yc.push_back(collection_area((g.cols + 0.5f) * G.CARD_W * card_scale, (kind == "Joker" ? 0.95f : 1.03f) * G.CARD_H * card_scale,
                                     vl::T({{"card_limit", g.cols}, {"type", "title"}, {"highlight_limit", 0}, {"collection", !special || kind == "Edition"}})));
    std::vector<CardArea *> raw;
    for (auto &a : yc) raw.push_back(a.get());
    const int pages = std::max(1, (int)std::ceil(coll_total(kind) / (double)(g.rows * g.cols)));
    collection_fill_variant(kind, 1);
    Value box = Value(black_box_rows(area_rows(raw, kind == "Joker" ? 0.07 : 0)));
    Value cycle;
    if (pages > 1) {
        TableRef a = vl::T({{"options", Value(page_options(pages, pages))}, {"w", 4.5}, {"cycle_shoulders", true}, {"opt_callback", "vl_collection_page"},
                            {"vl_kind", Value(kind)}, {"current_option", 1}, {"colour", col("RED")}, {"no_pips", true}, {"text_scale", 0.6},
                            {"focus_args", Value(vl::T({{"snap_to", true}, {"nav", "wide"}}))}});
        cycle = node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}}), A({Value(create_option_cycle(a))}));
    }
    Value info;
    if (special) {
        std::string text;
        if (Table *t = localize("ml_edition_seal_enhancement_explanation").table())
            for (int i = 1; i <= t->len(); i++) text += (i > 1 ? " " : "") + t->get(i).to_string();
        info = paragraph(text, v == 4 ? 34 : 46, v == 2 ? 0.48 : 0.42);
    }
    const double detail_k = 2.4;
    Card *first = !yc.empty() && !yc[0]->cards.empty() ? yc[0]->cards[0].get() : nullptr;
    const double pane_w = v == 3 ? 11.5 : 8.6, pane_h = v == 3 ? 3.9 : 6.6;
    // (B has no pane: nothing built for it, a built description's texts would be left floating)
    TableRef hint_root = v == 2 ? nullptr
                         : first ? card_detail_def(first, detail_k, pane_w - 0.3, pane_h - 0.3, v == 3)
                               : root_of(A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.2}}),
                                                 A({paragraph(lang_es() ? "Elige una carta para ver qué hace." : "Pick a card to see what it does.", 18, 0.5,
                                                              ui_col("TEXT_INACTIVE"))}))}));
    TableRef nodes = new_table();
    if (v == 2) {
        nodes = A({box, cycle, info});
    } else {
        // C: the description strip under one row of cards; D: the grid left, the description right
        Value pane = node(UIT_C, vl::T({{"align", "cm"}, {"minw", pane_w}, {"minh", pane_h}, {"r", 0.1}, {"padding", 0.1},
                                        {"colour", col("BLACK")}, {"emboss", 0.05}}),
                          A({node(UIT_O, vl::T({{"id", "vl_card_detail"}, {"object", obj(new UIBox(hint_root, vl::T({{"offset", xy0()}})))},
                                                {"func", "vl_card_detail"}, {"vl_k", detail_k}, {"vl_w", pane_w - 0.3}, {"vl_h", pane_h - 0.3}, {"vl_beside", v == 3},
                                                {"vl_card", first ? obj(first) : Value()}}))}));
        if (v == 3) nodes = A({box, cycle, node(UIT_R, vl::T({{"align", "cm"}}), A({pane})), info});
        else
            nodes = A({node(UIT_R, vl::T({{"align", "cm"}}),
                            A({node(UIT_C, vl::T({{"align", "cm"}}), A({box, cycle})), node(UIT_C, vl::T({{"minw", 0.15}}), A({})), pane})),
                       info});
    }
    return create_UIBox_generic_options(vl::T({{"back_func", "your_collection"}, {"snap_back", special}, {"contents", Value(nodes)}}));
}
}  // namespace

TableRef create_UIBox_your_collection() {
    set_discover_tallies();
    if (uv("collection") >= 2) {
        EventConfig ev = ev_immediate([] {
            G.REFRESH_ALERTS = true;
            return true;
        });
        ev.blockable = false;
        G.E_MANAGER->add_event(std::move(ev));
        return your_collection_variant();
    }
    EventConfig e = ev_immediate([] {
        G.REFRESH_ALERTS = true;
        return true;
    });
    e.blockable = false;
    G.E_MANAGER->add_event(std::move(e));
    Value tallies = Value(G.DISCOVER_TALLIES);
    auto btn = [&](const char *button, const char *label, const char *count, double minw, std::initializer_list<std::pair<const char *, Value>> extra) {
        TableRef a = vl::T({{"button", button}, {"label", Value(A({localize(label)}))}, {"minw", minw}});
        if (count) a->set("count", fld(tallies, count));
        for (auto &kv : extra) a->set(kv.first, kv.second);
        return Value(UIBox_button(a));
    };
    Value secondary = col("SECONDARY_SET");
    return create_UIBox_generic_options(vl::T(
        {{"back_func", G.STAGE == RUN ? "options" : "exit_overlay_menu"},
         {"contents",
          Value(A({node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.15}}),
                        A({btn("your_collection_jokers", "b_jokers", "jokers", 5, {{"minh", 1.7}, {"scale", 0.6}, {"id", "your_collection_jokers"}}),
                           btn("your_collection_decks", "b_decks", "backs", 5, {}),
                           btn("your_collection_vouchers", "b_vouchers", "vouchers", 5, {{"id", "your_collection_vouchers"}}),
                           node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.1}, {"r", 0.2}, {"colour", col("BLACK")}}),
                                A({node(UIT_C, vl::T({{"align", "cm"}, {"maxh", 2.9}}),
                                        A({node(UIT_T, vl::T({{"text", localize("k_cap_consumables")}, {"scale", 0.45}, {"colour", col("L_BLACK")}, {"vert", true}, {"maxh", 2.2}}))})),
                                   node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.15}}),
                                        A({btn("your_collection_tarots", "b_tarot_cards", "tarots", 4, {{"id", "your_collection_tarots"}, {"colour", secondary["Tarot"]}}),
                                           btn("your_collection_planets", "b_planet_cards", "planets", 4, {{"id", "your_collection_planets"}, {"colour", secondary["Planet"]}}),
                                           btn("your_collection_spectrals", "b_spectral_cards", "spectrals", 4,
                                               {{"id", "your_collection_spectrals"}, {"colour", secondary["Spectral"]}})}))}))})),
                   node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.15}}),
                        A({btn("your_collection_enhancements", "b_enhanced_cards", nullptr, 5, {}),
                           btn("your_collection_seals", "b_seals", nullptr, 5, {{"id", "your_collection_seals"}}),
                           btn("your_collection_editions", "b_editions", "editions", 5, {{"id", "your_collection_editions"}}),
                           btn("your_collection_boosters", "b_booster_packs", "boosters", 5, {{"id", "your_collection_boosters"}}),
                           btn("your_collection_tags", "b_tags", "tags", 5, {{"id", "your_collection_tags"}}),
                           btn("your_collection_blinds", "b_blinds", "blinds", 5,
                               {{"minh", 2.0}, {"id", "your_collection_blinds"}, {"focus_args", Value(vl::T({{"snap_to", !G.vita_nav()}}))}})}))}))}}));
}

// Fills G.your_collection for a page (the *_page callbacks share it with the first page).
void collection_fill(const std::string &kind, int page) {
    if (uv(coll_screen(kind)) >= 2) return collection_fill_variant(kind, page);
    auto &yc = G.your_collection;
    if (kind == "Joker") {
        for (int i = 1; i <= 5; i++)
            for (size_t j = 1; j <= yc.size(); j++) {
                Value center = pool("Joker")[i + ((int)j - 1) * 5 + (5 * (int)yc.size() * (page - 1))];
                if (!center.truthy()) break;
                Card *card = collection_card(yc[j - 1].get(), page == 1 ? Value() : G.P_CARDS->get(K("empty")), center);
                card->sticker = get_joker_win_sticker(center);
                yc[j - 1]->emplace(card);
            }
    } else if (kind == "Tarot" || kind == "Spectral" || kind == "Planet" || kind == "Booster") {
        for (size_t j = 1; j <= yc.size(); j++) {
            int n = kind == "Tarot" ? 4 + (int)j : kind == "Spectral" ? 3 + (int)j : kind == "Planet" ? 6 : 4;
            for (int i = 1; i <= n; i++) {
                int idx = kind == "Tarot"    ? i + ((int)j - 1) * 5 + 11 * (page - 1)
                          : kind == "Planet" ? i + ((int)j - 1) * 6
                          : kind == "Booster" ? i + ((int)j - 1) * 4 + 8 * (page - 1)
                          // the first spectral page indexes (j-1)*3 + j-1, the page callback (j-1)*4: the same
                                              : i + ((int)j - 1) * 4 + 9 * (page - 1);
                Value center = pool(kind.c_str())[idx];
                if (!center.truthy()) break;
                Value front = (page == 1 || kind == "Booster") ? Value() : G.P_CARDS->get(K("empty"));
                Card *card = collection_card(yc[j - 1].get(), front, center, kind == "Booster" ? 1.27f : 1);
                card->start_materialize(nullptr, i > 1 || j > 1);
                yc[j - 1]->emplace(card);
            }
        }
    } else if (kind == "Voucher") {
        for (int i = 1; i <= 4; i++)
            for (size_t j = 1; j <= yc.size(); j++) {
                Value center = pool("Voucher")[i + ((int)j - 1) * 4 + 8 * (page - 1)];
                if (!center.truthy()) break;
                Card *card = collection_card(yc[j - 1].get(), page == 1 ? Value() : G.P_CARDS->get(K("empty")), center);
                if (page == 1) card->ability->set("order", i + ((int)j - 1) * 4);
                card->start_materialize(nullptr, i > 1 || j > 1);
                yc[j - 1]->emplace(card);
            }
    }
    // INIT_COLLECTION_CARD_ALERTS
    for (auto &a : yc)
        for (auto &c : a->cards) c->update_alert();
}

TableRef create_UIBox_your_collection_cards(const std::string &kind) {
    if (uv(coll_screen(kind)) >= 2) return collection_cards_variant(kind);
    auto &yc = G.your_collection;
    yc.clear();
    TableRef options;
    const char *callback = nullptr;
    int rows = kind == "Joker" ? 3 : 2;
    for (int j = 1; j <= rows; j++) {
        CardArea *a = nullptr;
        if (kind == "Joker")
            a = collection_area(5 * G.CARD_W, 0.95f * G.CARD_H, vl::T({{"card_limit", 5}, {"type", "title"}, {"highlight_limit", 0}, {"collection", true}}));
        else if (kind == "Tarot")
            a = collection_area((4.25f + j) * G.CARD_W, G.CARD_H, vl::T({{"card_limit", 4 + j}, {"type", "title"}, {"highlight_limit", 0}, {"collection", true}}));
        else if (kind == "Booster")
            a = collection_area(5.25f * G.CARD_W, 1.3f * G.CARD_H, vl::T({{"card_limit", 4}, {"type", "title"}, {"highlight_limit", 0}, {"collection", true}}));
        else if (kind == "Planet")
            a = collection_area(6.25f * G.CARD_W, G.CARD_H, vl::T({{"card_limit", 6}, {"type", "title"}, {"highlight_limit", 0}, {"collection", true}}));
        else if (kind == "Spectral")
            a = collection_area((3.25f + j) * G.CARD_W, G.CARD_H, vl::T({{"card_limit", 3 + j}, {"type", "title"}, {"highlight_limit", 0}, {"collection", true}}));
        else  // Voucher
            a = collection_area(4.25f * G.CARD_W, G.CARD_H, vl::T({{"card_limit", 4}, {"type", "voucher"}, {"highlight_limit", 0}, {"collection", true}}));
        yc.push_back(a);
    }
    std::vector<CardArea *> raw;
    for (auto &a : yc) raw.push_back(a.get());
    TableRef deck_tables = area_rows(raw, kind == "Joker" ? 0.07 : 0);
    if (kind == "Joker") {
        int pages = (int)std::ceil(pool_len("Joker") / (5.0 * yc.size()));
        options = page_options(pages, pages);
        callback = "your_collection_joker_page";
    } else if (kind == "Tarot") {
        options = page_options(pool_len("Tarot") / 11, pool_len("Tarot") / 11);
        callback = "your_collection_tarot_page";
    } else if (kind == "Booster") {
        int pages = (int)std::ceil(pool_len("Booster") / 8.0);
        options = page_options(pages, pages);
        callback = "your_collection_booster_page";
    } else if (kind == "Spectral") {
        // (sic) the page count comes from the Tarot pool, the label from the Spectral pool
        options = page_options(pool_len("Tarot") / 9, pool_len("Spectral") / 9);
        callback = "your_collection_spectral_page";
    } else if (kind == "Voucher") {
        int pages = (int)std::ceil(pool_len("Voucher") / (4.0 * yc.size()));
        options = page_options(pages, pages);
        callback = "your_collection_voucher_page";
    }
    collection_fill(kind, 1);

    Value box = kind == "Joker"
                    ? node(UIT_R, vl::T({{"align", "cm"}, {"r", 0.1}, {"colour", col("BLACK")}, {"emboss", 0.05}}), deck_tables)
                    : Value(black_box_rows(deck_tables));
    Value bottom = kind == "Planet" ? node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.7}}), new_table())
                                    : node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0}}), A({page_cycle(options, callback, true)}));
    return create_UIBox_generic_options(vl::T({{"back_func", "your_collection"}, {"contents", Value(A({box, bottom}))}}));
}

TableRef create_UIBox_your_collection_special(const std::string &kind) {
    if (uv(coll_screen(kind)) >= 2) return collection_cards_variant(kind);
    auto &yc = G.your_collection;
    yc.clear();
    Value info = localize("ml_edition_seal_enhancement_explanation");
    if (kind == "Seal") {
        CardArea *a = collection_area(4.25f * G.CARD_W, 1.03f * G.CARD_H, vl::T({{"card_limit", 4}, {"type", "title"}, {"highlight_limit", 0}}));
        yc.push_back(a);
        for (int k = 1; k <= pool_len("Seal"); k++) {
            Card *card = collection_card(a, G.P_CARDS->get(K("empty")), G.P_CENTERS->get(K("c_base")));
            card->set_seal(fld(pool("Seal")[k], "key"), true);
            a->emplace(card);
        }
    } else if (kind == "Enhanced") {
        for (int j = 1; j <= 2; j++)
            yc.push_back(collection_area(4.25f * G.CARD_W, 1.03f * G.CARD_H, vl::T({{"card_limit", 4}, {"type", "title"}, {"highlight_limit", 0}})));
        for (int i = 1; i <= 4; i++)
            for (int j = 1; j <= 2; j++)
                yc[j - 1]->emplace(collection_card(yc[j - 1].get(), G.P_CARDS->get(K("empty")), pool("Enhanced")[i + (j - 1) * 4]));
    } else {  // Edition
        CardArea *a = collection_area(5.3f * G.CARD_W, 1.03f * G.CARD_H, vl::T({{"card_limit", 5}, {"type", "title"}, {"highlight_limit", 0}, {"collection", true}}));
        yc.push_back(a);
        for (const char *ed : {"base", "foil", "holo", "polychrome", "negative"}) {
            Value center = G.P_CENTERS->get(Value(std::string("e_") + ed));
            Card *card = collection_card(a, G.P_CARDS->get(K("empty")), center);
            card->start_materialize();
            if (fld(center, "discovered").truthy()) card->set_edition(Value(vl::T({{ed, true}})), true, true);
            a->emplace(card);
        }
        for (auto &c : a->cards) c->update_alert();
    }
    std::vector<CardArea *> raw;
    for (auto &a : yc) raw.push_back(a.get());
    TableRef deck_tables = area_rows(raw, 0);
    return create_UIBox_generic_options(vl::T({{"infotip", info},
                                               {"back_func", "your_collection"},
                                               {"snap_back", true},
                                               {"contents", Value(A({Value(black_box_rows(deck_tables))}))}}));
}

}  // namespace vl
