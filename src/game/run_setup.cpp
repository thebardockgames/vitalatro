// The run setup screen (UI_definitions.lua G.UIDEF.run_setup / run_setup_option / stake_option /
// viewed_stake_option / stake_description / deck_stake_column, back.lua Back:generate_UI) and its
// callbacks (button_callbacks.lua setup_run, start_setup_run, change_viewed_back, change_stake,
// RUN_SETUP_check_*, toggle_seeded_run, can_start_run, can_continue).
#include <algorithm>
#include <functional>
#include <map>

#include "engine/controller.h"
#include "engine/text.h"
#include "engine/ui.h"
#include "game/button_callbacks.h"
#include "game/card.h"
#include "game/card_ui.h"
#include "game/functions.h"
#include "game/g.h"
#include "game/save_manager.h"
#include "game/state_events.h"
#include "game/ui_definitions.h"

namespace vl {

namespace {
inline Value fld(const Value &t, const char *k) { return t.get(Value(intern(k))); }
Value node(int uit, const TableRef &cfg, const TableRef &nodes = nullptr) {
    TableRef t = vl::T({{"n", (double)uit}, {"config", Value(cfg)}});
    if (nodes) t->set("nodes", Value(nodes));
    return Value(t);
}
Value col(const char *n) { return G.colour(n); }
Value ui_col(const char *n) { return fld(G.colour("UI"), n); }
Value obj(Object *o) { return Value(o); }
Table *profile() { return G.PROFILES->get(G.SETTINGS->get(K("profile"))).table(); }
Table *memory() {
    Table *p = profile();
    if (!p->get(K("MEMORY")).is_table()) p->set("MEMORY", Value(new_table()));
    return p->get(K("MEMORY")).table();
}
// G.viewed_stake, G.run_setup_seed, G.setup_seed... live on G (G_TABLE: UI ref_tables point at G)
Value gget(const char *k) { return G.G_TABLE->get(Value(intern(k))); }
void gset(const char *k, const Value &v) { G.G_TABLE->set(k, v); }
int viewed_stake() { return gget("viewed_stake").truthy() ? (int)gget("viewed_stake").num() : 1; }
Back *viewed_back() { return G.GAME->get(K("viewed_back")).as<Back>(); }
// Vitalatro: with large menus the run setup's New Run and Continue tabs (deck, its text, stake) are
// drawn this much larger, filling the panel's width (the original's leave it half empty; New Run's
// arrows leave less room)
// the run setup tab shown (current_setup): its screen id for G.ui_variant
const char *setup_screen() {
    const std::string t = G.SETTINGS->get(K("current_setup")).to_string();
    return t == "Continue" ? "run_setup_continue" : t == "New Run" ? "run_setup_new" : "run_setup_challenges";
}
int setup_uv() { return G.ui_variant(setup_screen()); }
double setup_k() {
    if (!G.vita_menus()) return 1;
    const std::string t = G.SETTINGS->get(K("current_setup")).to_string();
    switch (setup_uv()) {  // (the layout variants)
    case 2: return t == "Continue" ? 1.6 : t == "New Run" ? 1.6 : 1;
    case 3: return t == "Continue" ? 1.6 : t == "New Run" ? 1.55 : 1;
    case 4: return t == "Continue" ? 1.3 : t == "New Run" ? 1.2 : 1;
    default: return t == "Continue" || t == "New Run" ? 1.3 : 1;  // (A: its stake box; see run_setup_option_variant)
    }
}
// A (1) with the Vita menus: the width of the deck box and of the stake box (their arrows in line); 0 otherwise
double setup_w() {
    if (!G.vita_menus() || setup_uv() != 1) return 0;
    return G.SETTINGS->get(K("current_setup")).to_string() == "Continue" ? 11.6 : 11.6;
}
// the factor a RUN_SETUP_check_* element was built with (config.vl_k; the deck viewer has none)
double elem_k(UIElement *e) {
    const Value v = e->config->get(K("vl_k"));
    return v.is_num() ? v.num() : 1;
}
// multiplies every text scale and container size (minw/maxw/minh/maxh) in a UI node tree by f
void scale_ui(const Value &n, double f) {
    if (!n.is_table()) return;
    if (Table *c = n.get(K("config")).table())
        for (const char *k : {"scale", "minw", "maxw", "minh", "maxh"}) {
            const Value v = c->get(Value(intern(k)));
            if (v.is_num()) c->set(k, v.num() * f);
        }
    const Value kids = n.get(K("nodes"));
    if (kids.is_table())
        for (int i = 1; i <= kids.table()->len(); i++) scale_ui(kids.table()->get(i), f);
}
// multiplies every text scale in a UI node tree by f
void scale_texts(const Value &n, double f) {
    if (!n.is_table()) return;
    const Value cfg = n.get(K("config"));
    if (cfg.is_table() && cfg.get(K("scale")).is_num()) cfg.table()->set("scale", cfg.get(K("scale")).num() * f);
    const Value kids = n.get(K("nodes"));
    if (kids.is_table())
        for (int i = 1; i <= kids.table()->len(); i++) scale_texts(kids.table()->get(i), f);
}
Value viewed_center() { return viewed_back() ? viewed_back()->effect->get(K("center")) : Value(); }
int max_stake_of_viewed() {
    int m = get_deck_win_stake(fld(viewed_center(), "key"));
    if (profile()->get(K("all_unlocked")).truthy()) m = 8;
    return m;
}
Func *func(std::function<Value(const Value &)> f) { return new Func(std::move(f)); }
// e.config.object:remove(); e.config.object = UIBox{definition, config = {offset 0, align, parent = e}}
void replace_object(UIElement *e, const TableRef &def, const char *align) {
    if (e->REMOVED) return;  // (its new object would never be removed)
    if (Node *o = e->config->get(K("object")).as<Node>()) o->remove();
    TableRef cfg = vl::T({{"offset", Value(vl::T({{"x", 0}, {"y", 0}}))}, {"parent", obj(e)}});
    if (align) cfg->set("align", align);
    e->config->set("object", obj(new UIBox(def, cfg)));
}
std::map<std::string, std::function<TableRef(int)>> &pager_fns() {
    static std::map<std::string, std::function<TableRef(int)>> m;
    return m;
}
std::map<std::string, std::function<TableRef(int)>> &detail_fns() {
    static std::map<std::string, std::function<TableRef(int)>> m;
    return m;
}
// puts a new UIBox(def) as the object of e (a UIT_O slot), then lays the menu out again
void fill_slot(UIElement *e, const TableRef &def) {
    Controller::NoSnap keep_focus(*G.CONTROLLER);  // (the focus stays on the list entry / the page cycle)
    if (Node *o = e->config->get(K("object")).as<Node>()) o->remove();
    e->config->set("object", obj(new UIBox(def, vl::T({{"offset", Value(vl::T({{"x", 0}, {"y", 0}}))}, {"align", "cm"}, {"parent", obj(e)}}))));
    e->box->recalculate();
    if (auto *ov = dynamic_cast<UIBox *>(G.OVERLAY_MENU.get())) ov->recalculate();
}
UIElement *overlay_uie(const std::string &id) {
    auto *ov = dynamic_cast<UIBox *>(G.OVERLAY_MENU.get());
    return ov ? ov->get_UIE_by_ID(id) : nullptr;
}
}  // namespace

// ---------------------------------------------------------------- Vitalatro layout variants
// Shared by the variant layouts of run_setup.cpp, challenges.cpp, run_info.cpp and game_over.cpp.

// multiplies every text scale in a UI node tree by f
void vl_scale_texts(const Value &n, double f) { scale_texts(n, f); }

// a slot showing page 1 of page_fn, and below it (pages > 1) a "Page i/n" cycle that swaps the page
Value vl_pager(const std::string &id, int pages, std::function<TableRef(int)> page_fn, double cycle_w, double cycle_scale) {
    pager_fns()[id] = page_fn;
    Value slot = node(UIT_R, vl::T({{"align", "cm"}}),
                      A({node(UIT_O, vl::T({{"id", Value(id)}, {"object", obj(new UIBox(page_fn(1), vl::T({{"offset", Value(vl::T({{"x", 0}, {"y", 0}}))}})))}}))}));
    if (pages < 2) return node(UIT_R, vl::T({{"align", "cm"}}), A({slot}));
    TableRef options = new_table();
    for (int i = 1; i <= pages; i++) options->push(Value(localize("k_page").to_string() + " " + std::to_string(i) + "/" + std::to_string(pages)));
    Value cycle = Value(create_option_cycle(vl::T({{"options", Value(options)}, {"opt_callback", "vl_pager_page"}, {"current_option", 1}, {"colour", col("RED")},
                                                    {"no_pips", true}, {"w", cycle_w}, {"scale", cycle_scale}, {"vl_pager_id", Value(id)}})));
    return node(UIT_R, vl::T({{"align", "cm"}}), A({slot, node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}}), A({cycle}))}));
}

// list + detail: vl_list_item(list, i, ...) entries; focusing, hovering or pressing one shows
// detail_fn(i) in the vl_detail_slot(list, ...)
Value vl_detail_slot(const std::string &list, std::function<TableRef(int)> detail_fn, int first) {
    detail_fns()[list] = detail_fn;
    return node(UIT_O, vl::T({{"id", Value("vl_detail_" + list)}, {"vl_cur", (double)first},
                              {"object", obj(new UIBox(detail_fn(first), vl::T({{"offset", Value(vl::T({{"x", 0}, {"y", 0}}))}})))}}));
}
Value vl_list_item(const std::string &list, int i, const TableRef &label_nodes, double minw, double minh, const Value &colour, bool snap) {
    TableRef cfg = vl::T({{"align", "cm"}, {"minw", minw}, {"minh", minh}, {"padding", 0.06}, {"r", 0.1}, {"hover", true}, {"shadow", true},
                          {"colour", colour.truthy() ? colour : col("RED")}, {"button", "vl_list_pick"}, {"func", "vl_list_check"},
                          {"vl_list", Value(list)}, {"vl_idx", (double)i}});
    if (snap) cfg->set("focus_args", Value(vl::T({{"snap_to", true}})));
    return node(UIT_R, cfg, label_nodes);
}
namespace {
// the detail slot of a list (cached: the list entries ask every frame)
UIElement *detail_slot(const std::string &list) {
    static std::map<std::string, Ref<UIElement>> cache;
    Ref<UIElement> &r = cache[list];
    if (!r || r->REMOVED) r = Ref<UIElement>(overlay_uie("vl_detail_" + list));
    return r.get();
}
void list_pick(UIElement *e) {
    const std::string list = e->config->get(K("vl_list")).to_string();
    const int i = (int)e->config->get(K("vl_idx")).num();
    UIElement *slot = detail_slot(list);
    auto it = detail_fns().find(list);
    if (!slot || it == detail_fns().end() || slot->config->get(K("vl_cur")).num() == i) return;
    slot->config->set("vl_cur", (double)i);
    fill_slot(slot, it->second(i));
}
}  // namespace

// shows entry i of a list in its detail slot (an entry that is not a vl_list_item: a blind chip...)
void vl_detail_show(const std::string &list, int i) {
    UIElement *slot = detail_slot(list);
    auto it = detail_fns().find(list);
    if (!slot || it == detail_fns().end() || slot->config->get(K("vl_cur")).num() == i) return;
    slot->config->set("vl_cur", (double)i);
    fill_slot(slot, it->second(i));
}

// simple_text_container(_loc, args)
Value simple_text_container(const char *loc, const TableRef &args) {
    Value r = localize(loc);
    if (!r.is_table()) return Value();
    TableRef container = new_table();
    auto a = [&](const char *k) { return args ? args->get(Value(intern(k))) : Value(); };
    for (int k = 1; k <= r.table()->len(); k++)
        container->push(node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0}}),
                             A({node(UIT_T, vl::T({{"text", r.table()->get(k)},
                                                   {"scale", a("scale").truthy() ? a("scale") : Value(0.35)},
                                                   {"colour", a("colour").truthy() ? a("colour") : ui_col("TEXT_DARK")},
                                                   {"shadow", a("shadow")}}))})));
    return node(a("col").truthy() ? UIT_C : UIT_R, vl::T({{"align", "cm"}, {"padding", a("padding").truthy() ? a("padding") : Value(0.03)}}), container);
}

// misc_functions.lua get_deck_win_sticker(_center)
Value get_deck_win_sticker(const Value &center) {
    const Value du = fld(profile()->get(K("deck_usage")), fld(center, "key").to_string().c_str());
    Table *wins = fld(du, "wins").table();
    if (!wins) return Value();
    int w = -1;
    wins->each([&](const Value &k, const Value &) {
        if (k.is_num()) w = std::max(w, (int)k.num());
    });
    if (w > 0 && w <= (int)G.sticker_map.size()) return Value(G.sticker_map[w - 1]);
    return Value();
}

// Back:generate_UI(other, ui_scale, min_dims, challenge)
TableRef Back::generate_UI(const Value &other, double, double min_dims) {
    const Value bc = other.truthy() ? other : effect->get(K("center"));
    const std::string name_to_check = other.truthy() ? fld(other, "name").to_string() : name;
    const Value ec = other.truthy() ? fld(other, "config") : effect->get(K("config"));
    TableRef loc_nodes = new_table();
    Value loc_args;
    auto name_text = [](const char *set, const Value &key) { return localize(vl::T({{"type", "name_text"}, {"set", set}, {"key", key}})); };
    auto desc = [&](const char *set, const Value &key) {
        localize(vl::T({{"type", "descriptions"}, {"key", key}, {"set", set}, {"nodes", Value(loc_nodes)}, {"vars", loc_args}}));
    };
    if (!fld(bc, "unlocked").truthy()) {
        const Value uc = fld(bc, "unlock_condition");
        const Value ut = fld(uc, "type");
        if (!uc.truthy() || fld(bc, "demo").truthy()) {
            desc("Other", Value("demo_locked"));
        } else if (ut.equals("win_deck")) {
            Value other_name = localize("k_unknown");
            if (fld(G.P_CENTERS->get(fld(uc, "deck")), "unlocked").truthy()) other_name = name_text("Back", fld(uc, "deck"));
            loc_args = Value(A({other_name}));
            desc("Other", Value("deck_locked_win"));
        } else if (ut.equals("discover_amount")) {
            loc_args = Value(A({Value(fld(uc, "amount").to_string())}));
            desc("Other", Value("deck_locked_discover"));
        } else if (ut.equals("win_stake")) {
            const int st = (int)fld(uc, "stake").num();
            TableRef la = A({name_text("Stake", fld(G.P_CENTER_POOLS->get(K("Stake")).get(st), "key"))});
            la->set("colours", Value(A({get_stake_col(st)})));
            loc_args = Value(la);
            desc("Other", Value("deck_locked_stake"));
        }
    } else {
        auto c = [&](const char *k) { return fld(ec, k); };
        if (name_to_check == "Blue Deck") loc_args = Value(A({c("hands")}));
        else if (name_to_check == "Red Deck") loc_args = Value(A({c("discards")}));
        else if (name_to_check == "Yellow Deck") loc_args = Value(A({c("dollars")}));
        else if (name_to_check == "Green Deck") loc_args = Value(A({c("extra_hand_bonus"), c("extra_discard_bonus")}));
        else if (name_to_check == "Black Deck") loc_args = Value(A({c("joker_slot"), Value(-c("hands").num())}));
        else if (name_to_check == "Magic Deck") loc_args = Value(A({name_text("Voucher", Value("v_crystal_ball")), name_text("Tarot", Value("c_fool"))}));
        else if (name_to_check == "Nebula Deck") loc_args = Value(A({name_text("Voucher", Value("v_telescope")), Value(-1)}));
        else if (name_to_check == "Zodiac Deck")
            loc_args = Value(A({name_text("Voucher", Value("v_tarot_merchant")), name_text("Voucher", Value("v_planet_merchant")),
                                name_text("Voucher", Value("v_overstock_norm"))}));
        else if (name_to_check == "Painted Deck") loc_args = Value(A({c("hand_size"), c("joker_slot")}));
        else if (name_to_check == "Anaglyph Deck") loc_args = Value(A({name_text("Tag", Value("tag_double"))}));
        else if (name_to_check == "Plasma Deck") loc_args = Value(A({c("ante_scaling")}));
        desc("Back", fld(bc, "key"));
    }
    // (the Challenge Deck's button belongs to the challenges screen)
    return TableRef(node(UIT_ROOT, vl::T({{"align", "cm"}, {"minw", min_dims * 5}, {"minh", min_dims * 2.5}, {"id", Value(name)}, {"colour", col("CLEAR")}}),
                         A({desc_from_rows(Value(loc_nodes), true, Value(min_dims * 5))}))
                        .table());
}

// G.UIDEF.deck_stake_column(_deck_key)
TableRef deck_stake_column(const Value &deck_key) {
    const Value du = fld(profile()->get(K("deck_usage")), deck_key.to_string().c_str());
    const Value wins = fld(du, "wins");
    const bool all = profile()->get(K("all_unlocked")).truthy();
    TableRef stake_col = new_table();
    bool valid = false;
    // (Vita menus: the stake bars taller and wider, filling the deck box's height)
    const double kh = G.vita_menus() ? 1.5 : 1, kw = G.vita_menus() ? 1.3 : 1;
    const int n = G.P_CENTER_POOLS->get(K("Stake")).table()->len();
    for (int i = n; i >= 1; i--) {
        const double w = wins.get(i).num();
        if ((du.truthy() && wins.get(i - 1).truthy()) || i == 1 || all) valid = true;
        stake_col->push(node(UIT_R,
                             vl::T({{"id", i}, {"align", "cm"}, {"colour", w > 0 ? col("GREY") : col("CLEAR")}, {"outline", 0}, {"outline_colour", col("WHITE")}, {"r", 0.1},
                                    {"minh", 0.25 * kh}, {"minw", (valid ? 0.45 : 0.25) * kw}, {"func", "RUN_SETUP_check_back_stake_highlight"}}),
                             A({node(UIT_R, vl::T({{"align", "cm"}, {"minh", (valid ? 0.17 : 0.13) * kh}, {"minw", (valid ? 0.37 : 0.13) * kw},
                                                   {"colour", w > 0 ? get_stake_col(i) : ui_col("TRANSPARENT_LIGHT")}, {"r", 0.1}}),
                                     new_table())})));
        if (i > 1) stake_col->push(node(UIT_R, vl::T({{"align", "cm"}, {"minh", 0.1 * kh}, {"minw", 0.04}}), new_table()));
    }
    return TableRef(node(UIT_ROOT, vl::T({{"align", "cm"}, {"colour", col("CLEAR")}}), stake_col).table());
}

// G.UIDEF.stake_description(_stake)
Value stake_description(int stake) {
    const Value sc = G.P_CENTER_POOLS->get(K("Stake")).get(stake);
    TableRef ret = new_table();
    if (sc.truthy()) localize(vl::T({{"type", "descriptions"}, {"key", fld(sc, "key")}, {"set", fld(sc, "set")}, {"nodes", Value(ret)}}));
    TableRef desc_t = new_table();
    // (A: the texts larger still, the box filling the stake box's width)
    const double w = setup_w(), k = w > 0 ? 1.45 : setup_k();
    for (int i = 1; i <= ret->len(); i++) {
        Value row = node(UIT_R, vl::T({{"align", "cm"}, {"maxw", w > 0 ? w - 3.4 : 5.3 * k}}), TableRef(ret->get(i).table()));
        if (k != 1) scale_texts(row, k);
        desc_t->push(row);
    }
    return node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.05}, {"r", 0.1}, {"colour", col("L_BLACK")}}),
                A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0}}),
                        A({node(UIT_T, vl::T({{"text", localize(vl::T({{"type", "name_text"}, {"key", fld(sc, "key")}, {"set", fld(sc, "set")}}))},
                                              {"scale", 0.35 * k}, {"colour", col("WHITE")}}))})),
                   node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.03}, {"colour", col("WHITE")}, {"r", 0.1}, {"minh", 1 * k}, {"minw", w > 0 ? w - 3.2 : 5.5 * k}}), desc_t)}));
}

// G.UIDEF.viewed_stake_option()
TableRef viewed_stake_option() {
    gset("viewed_stake", (double)std::min(max_stake_of_viewed() + 1, viewed_stake()));
    // (the original's `_type ~= 'Continue'` reads an undefined global: always true)
    memory()->set("stake", (double)viewed_stake());
    const double k = setup_k();
    Sprite *stake_sprite = get_stake_sprite(viewed_stake(), (float)k);
    TableRef cfg = vl::T({{"align", "cm"}, {"colour", col("BLACK")}, {"r", 0.1}});
    if (setup_w() > 0) cfg->set("minw", setup_w());  // (A: as wide as the deck box)
    return TableRef(node(UIT_ROOT, cfg,
                         A({node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0}}),
                                 A({node(UIT_T, vl::T({{"text", localize("k_stake")}, {"scale", 0.4 * k}, {"colour", col("L_BLACK")}, {"vert", true}}))})),
                            node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.1}}),
                                 A({node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0}}),
                                         A({node(UIT_O, vl::T({{"colour", col("BLUE")}, {"object", obj(stake_sprite)}, {"hover", true}, {"can_collide", false}}))})),
                                    stake_description(viewed_stake())}))}))
                        .table());
}

// G.UIDEF.stake_option(_type)
TableRef stake_option(const std::string &type) {
    const double k = setup_k();
    Value middle = node(UIT_R, vl::T({{"align", "cm"}, {"minh", setup_w() > 0 ? 2.15 : 1.7}, {"minw", std::max(7.3 * k, setup_w())}}),
                        A({node(UIT_O, vl::T({{"func", "RUN_SETUP_check_stake2"}, {"object", obj(new Moveable(0, 0, 0, 0))}}))}));
    TableRef options = new_table();
    for (int i = 1; i <= std::min(max_stake_of_viewed() + 1, 8); i++) options->push(Value((double)i));
    Value content = type == "Continue" ? middle
                                        : Value(create_option_cycle(vl::T({{"options", Value(options)}, {"opt_callback", "change_stake"}, {"current_option", (double)viewed_stake()},
                                                                           {"colour", col("RED")}, {"w", 6 * k}, {"mid", middle},
                                                                           {"pip_scale", setup_w() > 0 ? 1.8 : 1}})));
    return TableRef(node(UIT_ROOT, vl::T({{"align", "tm"}, {"colour", col("CLEAR")}, {"minh", 2.03}, {"minw", 8.3 * k}}), A({content})).table());
}

// G.FUNCS.can_continue(e): a saved run of this version (sets G.SAVED_GAME); e (when given) turns
// inactive otherwise, and stops asking (e.config.func is cleared)
bool can_continue(UIElement *e) {
    if (e && !e->config->get(K("func")).truthy()) return false;
    bool ok = false;
    const Value savefile = files_get(G.SETTINGS->get(K("profile")).to_string() + "/save.jkr");
    if (savefile.truthy()) {
        if (!G.G_TABLE->get(K("SAVED_GAME")).truthy()) G.G_TABLE->set("SAVED_GAME", savefile);
        const Value ver = fld(G.G_TABLE->get(K("SAVED_GAME")), "VERSION");
        ok = ver.truthy() && ver.to_string() >= "0.9.2";
    }
    if (e) {
        if (!ok) {
            e->config->set("colour", ui_col("BACKGROUND_INACTIVE"));
            e->config->set("button", Value());
        }
        e->config->set("func", Value());
    }
    return ok;
}

// ---------------------------------------------------------------- Vitalatro layout variants: New Run / Continue
// B (2): one column, larger: no deck picture, the deck's text and the stake big;
// C (3): the deck and the stake on two tabs of their own, big;
// D (4): New Run: a list of the decks + the chosen deck big; Continue: the deck | the run's stats
namespace {
// the deck preview: 10 face-down cards in a thin deck, of size k
CardArea *deck_area(double k) {
    const float cw = G.CARD_W * (float)k, ch = G.CARD_H * (float)k;
    CardArea *area = new CardArea(G.ROOM->T->x + 0.2f * G.ROOM->T->w / 2, G.ROOM->T->h, cw, ch,
                                  vl::T({{"card_limit", 5}, {"type", "deck"}, {"highlight_limit", 0}, {"deck_height", 0.75}, {"thin_draw", 1}}));
    for (int i = 1; i <= 10; i++) {
        Card *card = new Card(G.ROOM->T->x + 0.2f * G.ROOM->T->w / 2, G.ROOM->T->h, cw, ch, pseudorandom_element(Value(G.P_CARDS)), G.P_CENTERS->get(K("c_base")),
                              vl::T({{"playing_card", i}, {"viewed_back", true}}));
        card->sprite_facing = "back";
        card->facing = "back";
        area->emplace(card);
        if (i == 10) {
            G.sticker_card = card;
            card->sticker = get_deck_win_sticker(viewed_center());
        }
    }
    return area;
}
Value card_pic(double k) {
    return node(UIT_C, vl::T({{"align", "cm"}}), A({node(UIT_R, vl::T({{"align", "cm"}, {"shadow", false}}), A({node(UIT_O, vl::T({{"object", obj(deck_area(k))}}))}))}));
}
Value name_slot(double k) {
    return node(UIT_R, vl::T({{"align", "cm"}, {"r", 0.1}, {"minw", 4 * k}, {"maxw", 4 * k}, {"minh", 0.6 * k}}),
                A({node(UIT_O, vl::T({{"func", "RUN_SETUP_check_back_name"}, {"vl_k", k}, {"object", obj(new Moveable(0, 0, 0, 0))}}))}));
}
Value stake_col_node() {
    return node(UIT_C, vl::T({{"align", "cm"}}),
                A({node(UIT_O, vl::T({{"id", Value(viewed_back()->name)},
                                      {"func", "RUN_SETUP_check_back_stake_column"},
                                      {"object", obj(new UIBox(deck_stake_column(fld(viewed_center(), "key")), vl::T({{"offset", Value(vl::T({{"x", 0}, {"y", 0}}))}})))}}))}));
}
// the deck's description, its texts k larger
Value deck_desc(double k, double minw) {
    TableRef back_ui = viewed_back()->generate_UI();
    if (k != 1) scale_ui(Value(back_ui), k);
    return node(UIT_R, vl::T({{"align", "cm"}, {"colour", col("WHITE")}, {"minh", 1.2 * k}, {"minw", minw}, {"r", 0.1}}),
                A({node(UIT_O, vl::T({{"id", Value(viewed_back()->name)},
                                      {"func", "RUN_SETUP_check_back"},
                                      {"vl_k", k},
                                      {"object", obj(new UIBox(back_ui, vl::T({{"offset", Value(vl::T({{"x", 0}, {"y", 0}}))}})))}}))}));
}
// the saved run's stats (round, ante, money, best hand, seed), text scale s
Value run_stats(double s, double lwidth, double rwidth) {
    const Value sg = fld(G.G_TABLE->get(K("SAVED_GAME")), "GAME");
    auto stat = [&](const char *label, const Value &text, const char *colour, double ts) {
        return node(UIT_R, vl::T({{"align", "cm"}}),
                    A({node(UIT_C, vl::T({{"align", "cm"}, {"minw", lwidth}, {"maxw", lwidth}}),
                            A({node(UIT_T, vl::T({{"text", localize(label)}, {"colour", ui_col("TEXT_DARK")}, {"scale", s * 0.8}}))})),
                       node(UIT_C, vl::T({{"align", "cm"}}), A({node(UIT_T, vl::T({{"text", ": "}, {"colour", ui_col("TEXT_DARK")}, {"scale", s * 0.8}}))})),
                       node(UIT_C, vl::T({{"align", "cl"}, {"minw", rwidth}, {"maxw", rwidth}}),
                            A({node(UIT_T, vl::T({{"text", text}, {"colour", col(colour)}, {"scale", ts}}))}))}));
    };
    const Value best = fld(fld(fld(sg, "round_scores"), "hand"), "amt");
    TableRef stats = A({stat("k_round", Value(fld(sg, "round").to_string()), "RED", 0.8 * s),
                        stat("k_ante", Value(fld(fld(sg, "round_resets"), "ante").to_string()), "BLUE", 0.8 * s),
                        stat("k_money", Value(localize("$").to_string() + fld(sg, "dollars").to_string()), "ORANGE", 0.8 * s),
                        stat("k_best_hand", Value(number_format(best)), "RED", scale_number(best, 0.8 * s))});
    if (fld(sg, "seeded").truthy()) stats->push(stat("k_seed", Value(fld(fld(sg, "pseudorandom"), "seed").to_string()), "RED", 0.8 * s));
    return node(UIT_R, vl::T({{"align", "cm"}, {"colour", col("WHITE")}, {"padding", 0.08}, {"r", 0.1}}), stats);
}
// the deck: [picture] [name + description/stats] [stake column], in a black box
Value deck_box(const std::string &type, double k, bool picture, bool stakes, double text_w) {
    TableRef inner = new_table();
    if (picture) inner->push(card_pic(k > 1.3 ? 1.3 : k));
    Value body = type == "Continue" ? run_stats(0.47 * k, 1.8 * k, 2.2 * k) : deck_desc(k, text_w);
    inner->push(node(UIT_C, vl::T({{"align", "cm"}, {"r", 0.1}, {"colour", col("L_BLACK")}, {"padding", 0.1}, {"minw", text_w}}), A({name_slot(k), body})));
    if (stakes) inner->push(stake_col_node());
    return node(UIT_C, vl::T({{"align", "cm"}, {"colour", col("BLACK")}, {"padding", 0.15}, {"r", 0.1}, {"emboss", 0.05}}), inner);
}
Value deck_cycle(const Value &mid, double w, double pip_scale = 1) {
    TableRef ordered_names = new_table();
    int viewed_deck = 1;
    Table *backs = G.P_CENTER_POOLS->get(K("Back")).table();
    for (int i = 1; i <= backs->len(); i++) {
        ordered_names->push(fld(backs->get(i), "name"));
        if (fld(backs->get(i), "name").equals(viewed_back()->name)) viewed_deck = i;
    }
    return Value(create_option_cycle(vl::T({{"options", Value(ordered_names)}, {"opt_callback", "change_viewed_back"}, {"current_option", (double)viewed_deck},
                                            {"colour", col("RED")}, {"w", w}, {"mid", mid}, {"pip_scale", pip_scale}})));
}
Value stake_slot_row(const std::string &type) {
    Value stake_slot = node(UIT_O, vl::T({{"func", "RUN_SETUP_check_stake"}, {"insta_func", true}, {"object", obj(new Moveable(0, 0, 0, 0))}}));
    // (the stake box is built later: room for it, as large as setup_k makes it)
    return node(UIT_R, vl::T({{"align", "cm"}, {"minh", setup_w() > 0 ? (type == "Continue" ? 2.3 : 2.95) : std::max(2.2, 1.75 * setup_k())}}), A({stake_slot}));
}
Value play_row(const std::string &type, double k) {
    TableRef seed_col = new_table();
    if (type == "New Run")
        seed_col->push(Value(create_toggle(vl::T({{"col", true}, {"label", localize("k_seeded_run")}, {"label_scale", 0.3 * k}, {"w", 0}, {"scale", 0.7 * k},
                                                  {"ref_table", Value(G.G_TABLE)}, {"ref_value", "run_setup_seed"}}))));
    return node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0}}),
                A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}}),
                        A({node(UIT_O, vl::T({{"align", "cm"}, {"func", "toggle_seeded_run"}, {"object", obj(new Moveable(0, 0, 0, 0))}}), new_table())})),
                   node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0}}),
                        A({node(UIT_C, vl::T({{"align", "cm"}, {"minw", 2.4 * k}, {"id", "run_setup_seed"}}), seed_col),
                           node(UIT_C, vl::T({{"align", "cm"}, {"minw", 5}, {"minh", 0.8}, {"padding", 0.2}, {"r", 0.1}, {"hover", true}, {"colour", col("BLUE")},
                                              {"button", "start_setup_run"}, {"shadow", true}, {"func", "can_start_run"}}),
                                A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0}}),
                                        A({node(UIT_T, vl::T({{"text", localize("b_play_cap")}, {"scale", 0.8}, {"colour", ui_col("TEXT_LIGHT")}, {"func", "set_button_pip"},
                                                              {"focus_args", Value(vl::T({{"button", "x"}, {"set_button_pip", true}}))}}))}))})),
                           node(UIT_C, vl::T({{"align", "cm"}, {"minw", 2.4 * k}}), new_table())}))}));
}
TableRef root_rows(const TableRef &rows) { return TableRef(node(UIT_ROOT, vl::T({{"align", "cm"}, {"colour", col("CLEAR")}}), rows).table()); }
}  // namespace

TableRef run_setup_option_variant(const std::string &type) {
    const int v = setup_uv();
    const double k = setup_k();
    if (v == 1) {
        // A: the deck picture | its name and text (or the saved run's stats) | the stake column, the
        // stake below; the texts larger, both boxes setup_w() wide (their arrows in line), larger pips
        const bool cont = type == "Continue";
        const double tw = cont ? 6.6 : 6.6;
        Value body = cont ? run_stats(0.68, 2.8, 2.9) : deck_desc(1.8, tw);
        Value text = node(UIT_C, vl::T({{"align", "cm"}, {"r", 0.1}, {"colour", col("L_BLACK")}, {"padding", 0.1}, {"minw", tw}}), A({name_slot(1.4), body}));
        Value box = node(UIT_C, vl::T({{"align", "cm"}, {"colour", col("BLACK")}, {"padding", 0.15}, {"r", 0.1}, {"emboss", 0.05}, {"minw", setup_w()}}),
                         A({card_pic(cont ? 1.3 : 1.2), text, stake_col_node()}));
        Value top = cont ? box : deck_cycle(box, 3, 1.8);
        return root_rows(A({node(UIT_R, vl::T({{"align", "cm"}}), A({top})), stake_slot_row(type), play_row(type, 1.3)}));
    }
    if (v == 2) {
        Value top = type == "Continue" ? deck_box(type, k, false, true, 6.2) : deck_cycle(deck_box(type, k, false, true, 7.8), 3);
        return root_rows(A({node(UIT_R, vl::T({{"align", "cm"}}), A({top})), stake_slot_row(type), play_row(type, 1.3)}));
    }
    if (v == 3) {
        // the inner tabs (the run setup's L/R keep switching New Run / Continue / Challenges)
        auto tab = [type](const char *label, bool chosen, int which) {
            TableRef t = vl::T({{"label", localize(label)},
                                {"tab_definition_function", obj(func([type, which](const Value &) {
                                     const double kk = setup_k();
                                     if (which == 1) {
                                         Value box = deck_box(type, kk, true, true, 6.6);
                                         return Value(root_rows(A({node(UIT_R, vl::T({{"align", "cm"}, {"minh", 4.4}}), A({type == "Continue" ? box : deck_cycle(box, 3)}))})));
                                     }
                                     return Value(root_rows(A({node(UIT_R, vl::T({{"align", "cm"}, {"minh", 4.4}}), A({stake_slot_row(type)}))})));
                                 }))}});
            if (chosen) t->set("chosen", true);
            return Value(t);
        };
        TableRef tabs = A({tab(type == "Continue" ? "b_stats" : "b_deck", true, 1), tab("b_stake", false, 2)});
        return root_rows(A({Value(create_tabs(vl::T({{"tabs", Value(tabs)}, {"no_shoulders", true}, {"text_scale", 0.5}, {"scale", 1.1}, {"padding", 0.05}}))),
                            play_row(type, 1.3)}));
    }
    // D
    if (type == "Continue") {
        Value left = node(UIT_C, vl::T({{"align", "cm"}, {"colour", col("BLACK")}, {"padding", 0.15}, {"r", 0.1}, {"emboss", 0.05}}),
                          A({node(UIT_R, vl::T({{"align", "cm"}}), A({card_pic(1.2)})), node(UIT_R, vl::T({{"align", "cm"}, {"r", 0.1}, {"colour", col("L_BLACK")}}), A({name_slot(0.9)})),
                             node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}}), A({stake_col_node()}))}));
        Value right = node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.1}}),
                           A({node(UIT_R, vl::T({{"align", "cm"}, {"colour", col("BLACK")}, {"padding", 0.12}, {"r", 0.1}}), A({run_stats(0.78, 3.1, 3.4)})), stake_slot_row(type)}));
        return root_rows(A({node(UIT_R, vl::T({{"align", "cm"}}), A({left, right})), play_row(type, 1.2)}));
    }
    // New Run: the decks as a list (two columns), the chosen one's picture, name and text on the right
    Table *backs = G.P_CENTER_POOLS->get(K("Back")).table();
    int cur = 1;
    for (int i = 1; i <= backs->len(); i++)
        if (fld(backs->get(i), "name").equals(viewed_back()->name)) cur = i;
    TableRef c1 = new_table(), c2 = new_table();
    const int half = (backs->len() + 1) / 2;
    for (int i = 1; i <= backs->len(); i++) {
        const Value b = backs->get(i);
        const Value label = fld(b, "unlocked").truthy() ? localize(vl::T({{"type", "name_text"}, {"set", "Back"}, {"key", fld(b, "key")}})) : localize("k_locked");
        (i <= half ? c1 : c2)
            ->push(vl_list_item("setup_decks", i, A({node(UIT_T, vl::T({{"text", label}, {"scale", 0.42}, {"colour", ui_col("TEXT_LIGHT")}, {"shadow", true}}))}), 3.3, 0.5,
                                fld(b, "unlocked").truthy() ? col("RED") : col("GREY"), i == cur));
    }
    // (the list changes the viewed deck; the deck box below follows it by itself)
    Value picker = vl_detail_slot(
        "setup_decks",
        [](int i) {
            auto it = G.FUNCS_T.find("change_viewed_back");
            if (it != G.FUNCS_T.end()) it->second(vl::T({{"to_key", (double)i}, {"to_val", fld(G.P_CENTER_POOLS->get(K("Back")).get(i), "name")}}));
            return TableRef(node(UIT_ROOT, vl::T({{"align", "cm"}, {"colour", col("CLEAR")}}), new_table()).table());
        },
        cur);
    Value lists = node(UIT_C, vl::T({{"align", "cm"}, {"colour", col("BLACK")}, {"r", 0.1}, {"padding", 0.08}}),
                       A({node(UIT_R, vl::T({{"align", "cm"}}), A({node(UIT_C, vl::T({{"align", "tm"}, {"padding", 0.04}}), c1), node(UIT_C, vl::T({{"align", "tm"}, {"padding", 0.04}}), c2)})),
                          node(UIT_R, vl::T({{"align", "cm"}}), A({picker}))}));
    Value right = node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.05}}),
                       A({node(UIT_R, vl::T({{"align", "cm"}}), A({deck_box(type, k, true, true, 5.2)})), stake_slot_row(type)}));
    return root_rows(A({node(UIT_R, vl::T({{"align", "cm"}}), A({lists, right})), play_row(type, 1.1)}));
}

// G.UIDEF.run_setup_option(type)
TableRef run_setup_option(const std::string &type) {
    const std::string prof = G.SETTINGS->get(K("profile")).to_string();
    if (!G.G_TABLE->get(K("SAVED_GAME")).truthy()) G.G_TABLE->set("SAVED_GAME", files_get(std::to_string(G.focused_profile) + "/save.jkr"));
    G.SETTINGS->set("current_setup", Value(type));
    G.GAME->set("viewed_back", obj(new Back(get_deck_from_name(memory()->get(K("deck"))))));
    if (!memory()->get(K("stake")).truthy()) memory()->set("stake", 1);
    const Value saved = G.G_TABLE->get(K("SAVED_GAME"));
    if (type == "Continue") {
        gset("viewed_stake", 1);
        if (saved.truthy()) {
            Value viewed_deck("b_red");
            const Value bn = fld(fld(saved, "BACK"), "name");
            G.P_CENTERS->each([&](const Value &k, const Value &v) {
                if (fld(v, "name") == bn) viewed_deck = k;
            });
            viewed_back()->change_to(G.P_CENTERS->get(viewed_deck));
            const Value st = fld(fld(saved, "GAME"), "stake");
            gset("viewed_stake", st.truthy() ? st : Value(1));
        }
    }
    UIBox *ov = dynamic_cast<UIBox *>(G.OVERLAY_MENU.get());
    UIElement *seed_toggle = ov ? ov->get_UIE_by_ID("run_setup_seed") : nullptr;
    if (type == "New Run") {
        if (seed_toggle) seed_toggle->states.visible = true;
        gset("viewed_stake", memory()->get(K("stake")).truthy() ? memory()->get(K("stake")) : Value(1));
        auto it = G.FUNCS_T.find("change_stake");
        if (it != G.FUNCS_T.end()) it->second(vl::T({{"to_key", gget("viewed_stake")}}));
    } else {
        gset("run_setup_seed", Value());
        if (seed_toggle) seed_toggle->states.visible = false;
    }

    if (setup_uv() >= 1) {  // (Vitalatro: the Vita menus' layouts)
        gset("setup_seed", "");
        return run_setup_option_variant(type);
    }
    // the deck preview: 10 face-down cards in a thin deck
    const double k = setup_k();  // (current_setup is set above)
    const float cw = G.CARD_W * (float)k, ch = G.CARD_H * (float)k;
    CardArea *area = new CardArea(G.ROOM->T->x + 0.2f * G.ROOM->T->w / 2, G.ROOM->T->h, cw, ch,
                                  vl::T({{"card_limit", 5}, {"type", "deck"}, {"highlight_limit", 0}, {"deck_height", 0.75}, {"thin_draw", 1}}));
    for (int i = 1; i <= 10; i++) {
        Card *card = new Card(G.ROOM->T->x + 0.2f * G.ROOM->T->w / 2, G.ROOM->T->h, cw, ch, pseudorandom_element(Value(G.P_CARDS)),
                              G.P_CENTERS->get(K("c_base")), vl::T({{"playing_card", i}, {"viewed_back", true}}));
        card->sprite_facing = "back";
        card->facing = "back";
        area->emplace(card);
        if (i == 10) {
            G.sticker_card = card;
            card->sticker = get_deck_win_sticker(viewed_center());
        }
    }

    TableRef ordered_names = new_table();
    int viewed_deck = 1;
    Table *backs = G.P_CENTER_POOLS->get(K("Back")).table();
    for (int k = 1; k <= backs->len(); k++) {
        ordered_names->push(fld(backs->get(k), "name"));
        if (fld(backs->get(k), "name").equals(viewed_back()->name)) viewed_deck = k;
    }
    // (large: the stats a bit larger again, the white box has room for them)
    const double sk = k > 1 ? 1.15 : 1, lwidth = 1.4 * k * sk, rwidth = 1.8 * k, scale = 0.39 * k * sk;
    gset("setup_seed", "");

    auto back_name_slot = [k] {
        return node(UIT_R, vl::T({{"align", "cm"}, {"r", 0.1}, {"minw", 4 * k}, {"maxw", 4 * k}, {"minh", 0.6 * k}}),
                    A({node(UIT_O, vl::T({{"func", "RUN_SETUP_check_back_name"}, {"vl_k", k}, {"object", obj(new Moveable(0, 0, 0, 0))}}))}));
    };
    auto stake_column = [&] {
        return node(UIT_C, vl::T({{"align", "cm"}}),
                    A({node(UIT_O, vl::T({{"id", Value(viewed_back()->name)},
                                          {"func", "RUN_SETUP_check_back_stake_column"},
                                          {"object", obj(new UIBox(deck_stake_column(fld(viewed_center(), "key")), vl::T({{"offset", Value(vl::T({{"x", 0}, {"y", 0}}))}})))}}))}));
    };
    Value top;
    if (type == "Continue") {
        const Value sg = fld(saved, "GAME");
        auto stat = [&](const char *label, const Value &text, const char *colour, double s) {
            return node(UIT_R, vl::T({{"align", "cm"}}),
                        A({node(UIT_C, vl::T({{"align", "cm"}, {"minw", lwidth}, {"maxw", lwidth}}),
                                A({node(UIT_T, vl::T({{"text", localize(label)}, {"colour", ui_col("TEXT_DARK")}, {"scale", scale * 0.8}}))})),
                           node(UIT_C, vl::T({{"align", "cm"}}), A({node(UIT_T, vl::T({{"text", ": "}, {"colour", ui_col("TEXT_DARK")}, {"scale", scale * 0.8}}))})),
                           node(UIT_C, vl::T({{"align", "cl"}, {"minw", rwidth}, {"maxw", lwidth}}),
                                A({node(UIT_T, vl::T({{"text", text}, {"colour", col(colour)}, {"scale", s}}))}))}));
        };
        const Value best = fld(fld(fld(sg, "round_scores"), "hand"), "amt");
        TableRef stats = A({stat("k_round", Value(fld(sg, "round").to_string()), "RED", 0.8 * scale),
                            stat("k_ante", Value(fld(fld(sg, "round_resets"), "ante").to_string()), "BLUE", 0.8 * scale),
                            stat("k_money", Value(localize("$").to_string() + fld(sg, "dollars").to_string()), "ORANGE", 0.8 * scale),
                            stat("k_best_hand", Value(number_format(best)), "RED", scale_number(best, 0.8 * scale))});
        if (fld(sg, "seeded").truthy()) stats->push(stat("k_seed", Value(fld(fld(sg, "pseudorandom"), "seed").to_string()), "RED", 0.8 * scale));
        top = node(UIT_R, vl::T({{"align", "tm"}, {"minh", 3.8}, {"padding", 0.15}}),
                   A({node(UIT_R, vl::T({{"align", "cm"}, {"minh", 3.3}, {"minw", 6.8}}),
                           A({node(UIT_C, vl::T({{"align", "cm"}, {"colour", col("BLACK")}, {"padding", 0.15}, {"r", 0.1}, {"emboss", 0.05}}),
                                   A({node(UIT_C, vl::T({{"align", "cm"}}), A({node(UIT_R, vl::T({{"align", "cm"}, {"shadow", false}}), A({node(UIT_O, vl::T({{"object", obj(area)}}))}))})),
                                      node(UIT_C, vl::T({{"align", "cm"}, {"minw", 4 * k}, {"maxw", 4 * k}, {"minh", 1.7 * k}, {"r", 0.1}, {"colour", col("L_BLACK")}, {"padding", 0.1}}),
                                           A({back_name_slot(),
                                              node(UIT_R, vl::T({{"align", "cm"}, {"colour", col("WHITE")}, {"padding", 0.03}, {"minh", 1.75 * k}, {"minw", 3.9 * k}, {"r", 0.1}}), stats)})),
                                      stake_column()}))}))}));
    } else {
        TableRef back_ui = viewed_back()->generate_UI();
        if (k != 1) scale_texts(Value(back_ui), k);
        Value mid = node(
            UIT_R, vl::T({{"align", "cm"}, {"minh", 3.3 * k}, {"minw", 5 * k}}),
            A({node(UIT_C, vl::T({{"align", "cm"}, {"colour", col("BLACK")}, {"padding", 0.15}, {"r", 0.1}, {"emboss", 0.05}}),
                    A({node(UIT_C, vl::T({{"align", "cm"}}), A({node(UIT_R, vl::T({{"align", "cm"}, {"shadow", false}}), A({node(UIT_O, vl::T({{"object", obj(area)}}))}))})),
                       node(UIT_C, vl::T({{"align", "cm"}, {"minh", 1.7 * k}, {"r", 0.1}, {"colour", col("L_BLACK")}, {"padding", 0.1}}),
                            A({back_name_slot(),
                               node(UIT_R, vl::T({{"align", "cm"}, {"colour", col("WHITE")}, {"minh", 1.7 * k}, {"r", 0.1}}),
                                    A({node(UIT_O, vl::T({{"id", Value(viewed_back()->name)},
                                                          {"func", "RUN_SETUP_check_back"},
                                                          {"vl_k", k},
                                                          {"object", obj(new UIBox(back_ui, vl::T({{"offset", Value(vl::T({{"x", 0}, {"y", 0}}))}})))}}))}))})),
                       stake_column()}))}));
        top = node(UIT_R, vl::T({{"align", "cm"}, {"minh", 3.8}}),
                   A({Value(create_option_cycle(vl::T({{"options", Value(ordered_names)}, {"opt_callback", "change_viewed_back"}, {"current_option", (double)viewed_deck},
                                                       {"colour", col("RED")}, {"w", 3.5 * k}, {"mid", mid}})))}));
    }
    Value stake_slot = node(UIT_O, vl::T({{"func", "RUN_SETUP_check_stake"}, {"insta_func", true}, {"object", obj(new Moveable(0, 0, 0, 0))}}));
    Value stake_row = type == "Continue" ? node(UIT_R, vl::T({{"align", "cm"}, {"minh", 2.2}, {"minw", 5}}),
                                                A({node(UIT_R, vl::T({{"align", "cm"}, {"minh", 0.17}}), new_table()), node(UIT_R, vl::T({{"align", "cm"}}), A({stake_slot}))}))
                                         : node(UIT_R, vl::T({{"align", "cm"}, {"minh", 2.2}, {"minw", 6.8}}), A({stake_slot}));
    TableRef seed_col = new_table();
    if (type == "New Run")
        seed_col->push(Value(create_toggle(vl::T({{"col", true}, {"label", localize("k_seeded_run")}, {"label_scale", 0.25 * k}, {"w", 0}, {"scale", 0.7 * k},
                                                  {"ref_table", Value(G.G_TABLE)}, {"ref_value", "run_setup_seed"}}))));
    return TableRef(
        node(UIT_ROOT, vl::T({{"align", "cm"}, {"colour", col("CLEAR")}, {"minh", 6.6}, {"minw", 6}}),
             A({top, node(UIT_R, vl::T({{"align", "cm"}}), A({stake_row})),
                node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}, {"minh", k > 1 ? 0.3 : 0.9}}),
                     A({node(UIT_O, vl::T({{"align", "cm"}, {"func", "toggle_seeded_run"}, {"object", obj(new Moveable(0, 0, 0, 0))}}), new_table())})),
                node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0}}),
                     A({node(UIT_C, vl::T({{"align", "cm"}, {"minw", 2.4}, {"id", "run_setup_seed"}}), seed_col),
                        node(UIT_C, vl::T({{"align", "cm"}, {"minw", 5}, {"minh", 0.8}, {"padding", 0.2}, {"r", 0.1}, {"hover", true}, {"colour", col("BLUE")},
                                           {"button", "start_setup_run"}, {"shadow", true}, {"func", "can_start_run"}}),
                             A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0}}),
                                     A({node(UIT_T, vl::T({{"text", localize("b_play_cap")}, {"scale", 0.8}, {"colour", ui_col("TEXT_LIGHT")}, {"func", "set_button_pip"},
                                                           {"focus_args", Value(vl::T({{"button", "x"}, {"set_button_pip", true}}))}}))}))})),
                        node(UIT_C, vl::T({{"align", "cm"}, {"minw", 2.5}}), new_table())}))}))
            .table());
}

// the Challenges tab (challenges.cpp)
TableRef challenges_tab(bool from_game_over, bool chosen);

// G.UIDEF.run_setup(from_game_over)
TableRef run_setup(const std::string &from) {
    gset("run_setup_seed", Value());
    const bool challenge_chosen = from == "challenge_list";
    const bool from_game_over = !from.empty() && !challenge_chosen;
    const bool can_cont = G.MAIN_MENU_UI && can_continue(nullptr);
    auto tab = [&](const char *label, const std::string &arg, bool chosen) {
        TableRef t = vl::T({{"label", localize(label)},
                            {"chosen", chosen},
                            {"tab_definition_function", obj(func([](const Value &a) { return Value(run_setup_option(a.to_string())); }))},
                            {"tab_definition_function_args", Value(arg)}});
        return t;
    };
    TableRef tabs = A({Value(tab("b_new_run", "New Run", !challenge_chosen && !can_cont))});
    if (G.STAGE == MAIN_MENU) {
        TableRef cont = tab("b_continue", "Continue", !challenge_chosen && can_cont);
        cont->set("func", "can_continue");
        tabs->push(Value(cont));
    }
    if (TableRef ch = challenges_tab(from_game_over, challenge_chosen)) tabs->push(Value(ch));
    return create_UIBox_generic_options(vl::T({{"no_back", from_game_over},
                                               {"no_esc", from_game_over},
                                               {"contents", Value(A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0}, {"draw_layer", 1}}),
                                                                          A({Value(create_tabs(vl::T({{"tabs", Value(tabs)}, {"snap_to_nav", true}})))}))}))}}));
}

void open_run_setup(const std::string &from) {
    G.SETTINGS->set("paused", true);
    overlay_menu(run_setup(from));
    if (from == "from_game_over" || from == "from_game_won")
        if (G.OVERLAY_MENU) dynamic_cast<UIBox *>(G.OVERLAY_MENU.get())->config->set("no_esc", true);
}

namespace {
// the collection's deck picture: 52 face-down cards of size s
Value collection_deck_pic(float s) {
    CardArea *area = new CardArea(G.ROOM->T->x + 0.2f * G.ROOM->T->w / 2, G.ROOM->T->h, s * G.CARD_W, s * G.CARD_H,
                                  vl::T({{"card_limit", 52}, {"type", "deck"}, {"highlight_limit", 0}}));
    for (int i = 1; i <= 52; i++) {
        Card *card = new Card(G.ROOM->T->x + 0.2f * G.ROOM->T->w / 2, G.ROOM->T->h, G.CARD_W * s, G.CARD_H * s, pseudorandom_element(Value(G.P_CARDS)),
                              G.P_CENTERS->get(K("c_base")), vl::T({{"playing_card", i}, {"viewed_back", true}}));
        card->sprite_facing = "back";
        card->facing = "back";
        area->emplace(card);
        if (i == 52) {
            G.sticker_card = card;
            card->sticker = get_deck_win_sticker(viewed_center());
        }
    }
    return node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0}}), A({node(UIT_O, vl::T({{"object", obj(area)}}))}));
}
// the deck's name and description, k larger
Value collection_deck_text(double k, double w) {
    return node(UIT_C, vl::T({{"align", "tm"}, {"minw", w}, {"r", 0.1}, {"colour", col("L_BLACK")}, {"padding", 0.1}}), A({name_slot(k), deck_desc(k, w - 0.2)}));
}
void change_deck_to(int i) {
    auto it = G.FUNCS_T.find("change_viewed_back");
    if (it != G.FUNCS_T.end()) it->second(vl::T({{"to_key", (double)i}, {"to_val", fld(G.P_CENTER_POOLS->get(K("Back")).get(i), "name")}}));
}
}  // namespace

// the layout variants of the collection's decks: B: the text larger; C: the picture | the text, a
// "page" cycle below; D: a list of the decks + the chosen one
TableRef your_collection_decks_variant() {
    const int v = G.ui_variant("collection_decks");
    Table *backs = G.P_CENTER_POOLS->get(K("Back")).table();
    Value contents;
    if (v == 2) {
        TableRef ordered_names = new_table();
        for (int i = 1; i <= backs->len(); i++) ordered_names->push(fld(backs->get(i), "name"));
        Value mid = node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.15}, {"r", 0.1}, {"colour", col("BLACK")}, {"emboss", 0.05}}),
                         A({collection_deck_pic(1.0f), collection_deck_text(1.7, 7)}));
        contents = Value(create_option_cycle(vl::T({{"options", Value(ordered_names)}, {"opt_callback", "change_viewed_back"}, {"current_option", 1}, {"colour", col("RED")},
                                                    {"w", 4.5}, {"focus_args", Value(vl::T({{"snap_to", true}}))}, {"mid", mid}, {"pip_scale", 1.8}})));
    } else if (v == 3) {
        TableRef pages = new_table();
        for (int i = 1; i <= backs->len(); i++) pages->push(Value(localize("k_page").to_string() + " " + std::to_string(i) + "/" + std::to_string(backs->len())));
        Value box = node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.15}, {"r", 0.1}, {"colour", col("BLACK")}, {"emboss", 0.05}}),
                         A({collection_deck_pic(1.35f), collection_deck_text(1.5, 6.4)}));
        contents = node(UIT_C, vl::T({{"align", "cm"}}),
                        A({node(UIT_R, vl::T({{"align", "cm"}}), A({box})),
                           node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.1}}),
                                A({Value(create_option_cycle(vl::T({{"options", Value(pages)}, {"opt_callback", "vl_collection_deck"}, {"current_option", 1}, {"colour", col("RED")},
                                                                    {"w", 4}, {"scale", 0.95}, {"no_pips", true}, {"cycle_shoulders", true},
                                                                    {"focus_args", Value(vl::T({{"snap_to", true}}))}})))}))}));
    } else {
        TableRef c1 = new_table(), c2 = new_table();
        const int half = (backs->len() + 1) / 2;
        for (int i = 1; i <= backs->len(); i++) {
            const Value b = backs->get(i);
            const Value label = fld(b, "unlocked").truthy() ? localize(vl::T({{"type", "name_text"}, {"set", "Back"}, {"key", fld(b, "key")}})) : localize("k_locked");
            (i <= half ? c1 : c2)
                ->push(vl_list_item("collection_decks", i, A({node(UIT_T, vl::T({{"text", label}, {"scale", 0.42}, {"colour", ui_col("TEXT_LIGHT")}, {"shadow", true}}))}), 3.4,
                                    0.5, fld(b, "unlocked").truthy() ? col("RED") : col("GREY"), i == 1));
        }
        Value lists = node(UIT_C, vl::T({{"align", "cm"}, {"colour", col("BLACK")}, {"r", 0.1}, {"padding", 0.08}}),
                           A({node(UIT_R, vl::T({{"align", "cm"}}),
                                   A({node(UIT_C, vl::T({{"align", "tm"}, {"padding", 0.04}}), c1), node(UIT_C, vl::T({{"align", "tm"}, {"padding", 0.04}}), c2)}))}));
        Value detail = vl_detail_slot(
            "collection_decks",
            [](int i) {
                change_deck_to(i);
                return TableRef(node(UIT_ROOT, vl::T({{"align", "cm"}, {"colour", col("BLACK")}, {"r", 0.1}, {"padding", 0.15}}),
                                     A({node(UIT_R, vl::T({{"align", "cm"}}), A({collection_deck_pic(1.1f)})),
                                        node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}}), A({collection_deck_text(1.45, 6)}))}))
                                    .table());
            },
            1);
        contents = node(UIT_R, vl::T({{"align", "cm"}}), A({lists, node(UIT_C, vl::T({{"align", "cm"}, {"minw", 0.15}}), new_table()), node(UIT_C, vl::T({{"align", "cm"}}), A({detail}))}));
    }
    return create_UIBox_generic_options(vl::T({{"back_func", "your_collection"}, {"contents", Value(A({contents}))}}));
}

// create_UIBox_your_collection_decks()
TableRef create_UIBox_your_collection_decks() {
    G.GAME->set("viewed_back", Value((Object *)new Back(G.P_CENTERS->get(K("b_red")))));
    if (G.ui_variant("collection_decks") >= 2) return your_collection_decks_variant();  // (Vitalatro: the layout variants)

    CardArea *area = new CardArea(G.ROOM->T->x + 0.2f * G.ROOM->T->w / 2, G.ROOM->T->h, 1.2f * G.CARD_W, 1.2f * G.CARD_H,
                                  vl::T({{"card_limit", 52}, {"type", "deck"}, {"highlight_limit", 0}}));
    for (int i = 1; i <= 52; i++) {
        Card *card = new Card(G.ROOM->T->x + 0.2f * G.ROOM->T->w / 2, G.ROOM->T->h, G.CARD_W * 1.2f, G.CARD_H * 1.2f, pseudorandom_element(Value(G.P_CARDS)),
                              G.P_CENTERS->get(K("c_base")), vl::T({{"playing_card", i}, {"viewed_back", true}}));
        card->sprite_facing = "back";
        card->facing = "back";
        area->emplace(card);
        if (i == 52) {
            G.sticker_card = card;
            card->sticker = get_deck_win_sticker(viewed_center());
        }
    }

    TableRef ordered_names = new_table();
    Table *backs = G.P_CENTER_POOLS->get(K("Back")).table();
    for (int k = 1; k <= backs->len(); k++) ordered_names->push(fld(backs->get(k), "name"));

    Value mid = node(
        UIT_R, vl::T({{"align", "cm"}, {"minw", 2.5}, {"padding", 0.1}, {"r", 0.1}, {"colour", col("BLACK")}, {"emboss", 0.05}}),
        A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.2}, {"colour", col("BLACK")}, {"r", 0.2}}),
                A({node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0}}), A({node(UIT_O, vl::T({{"object", obj(area)}}))})),
                   node(UIT_C, vl::T({{"align", "tm"}, {"minw", 3.7}, {"minh", 2.1}, {"r", 0.1}, {"colour", col("L_BLACK")}, {"padding", 0.1}}),
                        A({node(UIT_R, vl::T({{"align", "cm"}, {"emboss", 0.1}, {"r", 0.1}, {"minw", 4}, {"maxw", 4}, {"minh", 0.6}}),
                                A({node(UIT_O, vl::T({{"func", "RUN_SETUP_check_back_name"}, {"object", obj(new Moveable(0, 0, 0, 0))}}))})),
                           node(UIT_R, vl::T({{"align", "cm"}, {"colour", col("WHITE")}, {"emboss", 0.1}, {"minh", 2.2}, {"r", 0.1}}),
                                A({node(UIT_O, vl::T({{"id", Value(viewed_back()->name)},
                                                      {"func", "RUN_SETUP_check_back"},
                                                      {"object", obj(new UIBox(viewed_back()->generate_UI(), vl::T({{"offset", Value(vl::T({{"x", 0}, {"y", 0}}))}})))}}))}))}))}))}));
    return create_UIBox_generic_options(vl::T(
        {{"back_func", "your_collection"},
         {"contents", Value(A({Value(create_option_cycle(vl::T({{"options", Value(ordered_names)}, {"opt_callback", "change_viewed_back"}, {"current_option", 1},
                                                                 {"colour", col("RED")}, {"w", 4.5}, {"focus_args", Value(vl::T({{"snap_to", true}}))}, {"mid", mid}})))}))}}));
}

void register_run_setup_callbacks() {
    auto &F = G.FUNCS;
    F["your_collection_decks"] = [](UIElement *) {
        G.SETTINGS->set("paused", true);
        overlay_menu(create_UIBox_your_collection_decks());
    };
    auto &FT = G.FUNCS_T;
    // (Vitalatro layout variants) the pager's page cycle; a list entry focused/hovered or pressed
    FT["vl_pager_page"] = [](const TableRef &args) {
        const Value cc = args ? args->get(K("cycle_config")) : Value();
        const std::string id = fld(cc, "vl_pager_id").to_string();
        auto it = pager_fns().find(id);
        UIElement *slot = overlay_uie(id);
        if (!slot || it == pager_fns().end()) return;
        fill_slot(slot, it->second((int)fld(cc, "current_option").num()));
    };
    F["vl_list_pick"] = [](UIElement *e) { list_pick(e); };
    FT["vl_collection_deck"] = [](const TableRef &args) { change_deck_to((int)args->get(K("to_key")).num()); };
    F["vl_list_check"] = [](UIElement *e) {
        UIElement *slot = detail_slot(e->config->get(K("vl_list")).to_string());
        const bool chosen = slot && slot->config->get(K("vl_cur")) == e->config->get(K("vl_idx"));
        if (chosen != e->config->get(K("chosen")).truthy()) e->config->set("chosen", chosen ? Value("vert") : Value());
        // (the controller's cursor on it, or a finger held on it; a tap presses it)
        if (G.CONTROLLER->focused.target.get() == e || (e->states.hover.is && G.CONTROLLER->HID.touch && G.CONTROLLER->is_cursor_down)) list_pick(e);
    };
    F["setup_run"] = [](UIElement *e) {
        const Value id = e ? e->config->get(K("id")) : Value();
        open_run_setup(id.equals("from_game_over") || id.equals("from_game_won") || id.equals("challenge_list") ? id.to_string() : std::string());
    };
    FT["change_viewed_back"] = [](const TableRef &args) {
        if (!gget("viewed_stake").truthy()) gset("viewed_stake", 1);
        viewed_back()->change_to(G.P_CENTER_POOLS->get(K("Back")).get(args->get(K("to_key"))));
        if (G.sticker_card) G.sticker_card->sticker = get_deck_win_sticker(viewed_center());
        gset("viewed_stake", (double)std::min(viewed_stake(), max_stake_of_viewed() + 1));
        memory()->set("deck", args->get(K("to_val")));
    };
    FT["change_stake"] = [](const TableRef &args) {
        gset("viewed_stake", args->get(K("to_key")));
        memory()->set("stake", args->get(K("to_key")));
    };
    F["RUN_SETUP_check_back"] = [](UIElement *e) {
        if (e->config->get(K("id")).equals(viewed_back()->name)) return;
        TableRef ui = viewed_back()->generate_UI();
        if (elem_k(e) != 1) scale_ui(Value(ui), elem_k(e));  // (the texts and their boxes: maxw too)
        replace_object(e, ui, "cm");
        e->config->set("id", Value(viewed_back()->name));
    };
    F["RUN_SETUP_check_back_name"] = [](UIElement *e) {
        if (!e->config->get(K("object")).truthy() || e->config->get(K("id")).equals(viewed_back()->name)) return;
        const double k = elem_k(e);
        auto *dt = new DynaText(vl::T({{"string", viewed_back()->get_name()}, {"maxw", 4 * k}, {"colours", Value(A({col("WHITE")}))}, {"shadow", true}, {"bump", true},
                                       {"scale", 0.5 * k}, {"pop_in", 0}, {"silent", true}}));
        replace_object(e,
                       TableRef(node(UIT_ROOT, vl::T({{"align", "cm"}, {"colour", col("CLEAR")}}),
                                     A({node(UIT_O, vl::T({{"id", Value(viewed_back()->name)}, {"func", "RUN_SETUP_check_back_name"}, {"object", obj(dt)}}))}))
                                    .table()),
                       "cm");
        e->config->set("id", Value(viewed_back()->name));
    };
    F["RUN_SETUP_check_stake"] = [](UIElement *e) {
        if (e->config->get(K("id")).equals(viewed_back()->name)) return;
        replace_object(e, stake_option(G.SETTINGS->get(K("current_setup")).to_string()), "tmi");
        e->config->set("id", Value(viewed_back()->name));
    };
    F["RUN_SETUP_check_stake2"] = [](UIElement *e) {
        if (e->config->get(K("id")) == gget("viewed_stake")) return;
        replace_object(e, viewed_stake_option(), "cm");
        e->config->set("id", gget("viewed_stake"));
    };
    F["RUN_SETUP_check_back_stake_column"] = [](UIElement *e) {
        if (e->config->get(K("id")).equals(viewed_back()->name)) return;
        replace_object(e, deck_stake_column(fld(viewed_center(), "key")), "cm");
        e->config->set("id", Value(viewed_back()->name));
    };
    F["RUN_SETUP_check_back_stake_highlight"] = [](UIElement *e) {
        const double outline = e->config->get(K("outline")).num();
        const bool is = e->config->get(K("id")) == gget("viewed_stake");
        if (is && outline < 0.1) e->config->set("outline", 0.8);
        else if (!is && outline > 0.1) e->config->set("outline", 0);
    };
    F["can_start_run"] = [](UIElement *e) {
        const bool unlocked = fld(viewed_center(), "unlocked").truthy();
        e->config->set("colour", unlocked ? col("BLUE") : ui_col("BACKGROUND_INACTIVE"));
        e->config->set("button", unlocked ? Value("start_setup_run") : Value());
    };
    F["can_continue"] = [](UIElement *e) { can_continue(e); };
    F["start_setup_run"] = [](UIElement *e) {
        if (G.OVERLAY_MENU) exit_overlay_menu();
        const std::string setup = G.SETTINGS->get(K("current_setup")).to_string();
        const Value saved = G.G_TABLE->get(K("SAVED_GAME"));
        if (setup == "New Run") {
            if (!G.GAME || (!G.GAME->get(K("won")).truthy() && !G.GAME->get(K("seeded")).truthy())) {
                if (saved.truthy()) {
                    if (!fld(fld(saved, "GAME"), "won").truthy())
                        profile()->get(K("high_scores")).get(K("current_streak")).table()->set("amt", 0);
                    G.save_settings();
                }
            }
            Value seed = gget("run_setup_seed").truthy() ? gget("setup_seed") : gget("forced_seed");
            Value stake = gget("forced_stake").truthy() ? gget("forced_stake") : memory()->get(K("stake")).truthy() ? memory()->get(K("stake")) : Value(1);
            TableRef args = vl::T({{"stake", stake}, {"seed", seed}, {"challenge", gget("challenge_tab")}});
            start_run_with(e, args);
        } else if (setup == "Continue") {
            if (saved.truthy()) start_run_with(nullptr, vl::T({{"savetext", copy_table(saved)}}));
        }
    };
    F["toggle_seeded_run"] = [](UIElement *e) {
        const bool on = gget("run_setup_seed").truthy();
        Node *o = e->config->get(K("object")).as<Node>();
        if (o && !on) {
            o->remove();
            e->config->set("object", Value());
        } else if (!o && on) {
            TableRef def = TableRef(
                node(UIT_ROOT, vl::T({{"align", "cm"}, {"colour", col("CLEAR")}}),
                     A({node(UIT_C, vl::T({{"align", "cm"}, {"minw", 2.5}, {"padding", 0.05}}),
                             A({simple_text_container("ml_disabled_seed", vl::T({{"colour", ui_col("TEXT_LIGHT")}, {"scale", 0.26}, {"shadow", true}}))})),
                        node(UIT_C, vl::T({{"align", "cm"}, {"minw", 0.1}}),
                             A({Value(create_text_input(vl::T({{"max_length", 8}, {"all_caps", true}, {"ref_table", Value(G.G_TABLE)}, {"ref_value", "setup_seed"},
                                                               {"prompt_text", localize("k_enter_seed")}}))),
                                node(UIT_C, vl::T({{"align", "cm"}, {"minw", 0.1}}), new_table()),
                                Value(UIBox_button(vl::T({{"label", localize("ml_paste_seed")}, {"minw", 1}, {"minh", 0.6}, {"button", "paste_seed"},
                                                          {"colour", col("BLUE")}, {"scale", 0.3}, {"col", true}})))})),
                        node(UIT_C, vl::T({{"align", "cm"}, {"minw", 2.5}}), new_table())}))
                    .table());
            auto *box = new UIBox(def, vl::T({{"offset", Value(vl::T({{"x", 0}, {"y", 0}}))}, {"parent", obj(e)}, {"type", "cm"}}));
            e->config->set("object", obj(box));
            box->recalculate();
        }
    };
    // (the Vita has no system clipboard: G.F_LOCAL_CLIPBOARD's in-game one, set by copy_seed)
    F["paste_seed"] = [](UIElement *) {
        const Value clip = G.G_TABLE->get(K("CLIPBOARD"));
        if (clip.truthy()) gset("setup_seed", clip);
    };
}

}  // namespace vl
