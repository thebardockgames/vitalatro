// The run's info screens (UI_definitions.lua): run info (poker hands, blinds, vouchers, stake), the
// deck view (G.UIDEF.view_deck / deck_info) and the deck preview shown while hovering the deck.
#include <algorithm>
#include <cmath>
#include <functional>
#include <map>

#include "engine/random.h"
#include "engine/text.h"
#include "engine/ui.h"
#include "game/button_callbacks.h"
#include "game/card.h"
#include "game/card_factory.h"
#include "game/card_ui.h"
#include "game/functions.h"
#include "game/g.h"
#include "game/sound.h"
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
Value gv(const char *k) { return G.GAME->get(Value(intern(k))); }
Value en() { return Value((Object *)G.LANGUAGES["en-us"].get()); }
Value str(const std::string &s) { return Value(s); }
Value num_str(double v) { return Value(number_format(Value(v))); }
const char *ui_atlas() { return G.SETTINGS->get(K("colourblind_option")).truthy() ? "ui_2" : "ui_1"; }
Func *func(std::function<Value(const Value &)> f) { return new Func(std::move(f)); }
// table.sort(G.playing_cards, function(a, b) return a:get_nominal('suit') > b:get_nominal('suit') end)
std::vector<Card *> sorted_playing_cards() {
    std::vector<Card *> cards;
    for (auto &c : G.playing_cards)
        if (c) cards.push_back(c.get());
    std::stable_sort(cards.begin(), cards.end(), [](Card *a, Card *b) { return a->get_nominal("suit") > b->get_nominal("suit"); });
    return cards;
}
// a DynaText {{string = a, colour = flip_col}, {string = b, colour = BLUE}} (the base value, then the effective one)
Value two_part(const std::string &a, const Value &ca, const std::string &b) {
    return Value(A({Value(vl::T({{"string", str(a)}, {"colour", ca}})), Value(vl::T({{"string", str(b)}, {"colour", col("BLUE")}}))}));
}
const char *suit_map[] = {"Spades", "Hearts", "Clubs", "Diamonds"};

// ---- Vitalatro layout variants (G.ui_variant(screen): 2 = one column / XL, 3 = tabs / pages, 4 = list + detail)
int uiv(const char *screen) { return G.ui_variant(screen); }
// scales a node tree: its text scales and its container sizes
void scale_tree(const Value &n, double f) {
    if (!n.is_table()) return;
    const Value cfg = n.get(K("config"));
    if (Table *c = cfg.table()) {
        for (const char *k : {"scale", "minw", "maxw", "minh", "maxh"}) {
            const Value v = c->get(Value(intern(k)));
            if (v.is_num()) c->set(k, v.num() * f);
        }
        if (n.get(K("n")).num() == UIT_B)
            for (const char *k : {"w", "h"})
                if (c->get(Value(intern(k))).is_num()) c->set(k, c->get(Value(intern(k))).num() * f);
    }
    const Value kids = n.get(K("nodes"));
    if (kids.is_table())
        for (int i = 1; i <= kids.table()->len(); i++) scale_tree(kids.table()->get(i), f);
}
// the first node of a tree with that config.id
Value find_id(const Value &n, const std::string &id) {
    if (!n.is_table()) return Value();
    if (fld(n.get(K("config")), "id").equals(id)) return n;
    const Value kids = n.get(K("nodes"));
    if (kids.is_table())
        for (int i = 1; i <= kids.table()->len(); i++) {
            Value r = find_id(kids.table()->get(i), id);
            if (r.truthy()) return r;
        }
    return Value();
}
TableRef root_of(const TableRef &nodes, double padding = 0, const Value &colour = Value()) {
    return TableRef(node(UIT_ROOT, vl::T({{"align", "cm"}, {"padding", padding}, {"colour", colour.truthy() ? colour : col("CLEAR")}}), nodes).table());
}
Value text_node(const Value &text, double scale, const Value &colour, bool shadow = true) {
    return node(UIT_T, vl::T({{"text", text}, {"scale", scale}, {"colour", colour}, {"shadow", shadow}}));
}
}  // namespace

// the shared helpers of the layout variants (run_setup.cpp)
Value vl_pager(const std::string &id, int pages, std::function<TableRef(int)> page_fn, double cycle_w, double cycle_scale);
Value vl_detail_slot(const std::string &list, std::function<TableRef(int)> detail_fn, int first);
Value vl_list_item(const std::string &list, int i, const TableRef &label_nodes, double minw, double minh, const Value &colour, bool snap);

// tally_sprite(pos, value, tooltip)
Value tally_sprite(int x, int y, const Value &value_in, const Value &tooltip) {
    Value text_colour = col("BLACK");
    Value value = value_in;
    if (value.is_table() && fld(value.get(1), "string") == fld(value.get(2), "string")) {
        text_colour = fld(value.get(1), "colour").truthy() ? fld(value.get(1), "colour") : col("WHITE");
        value = fld(value.get(1), "string");
    }
    SpritePos p;
    p.x = (float)x;
    p.y = (float)y;
    auto *ts = new Sprite(0, 0, 0.5f, 0.5f, &G.ASSET_ATLAS[ui_atlas()], p);
    ts->states.drag.can = false;
    ts->states.hover.can = false;
    ts->states.collide.can = false;
    Value tip = Value(vl::T({{"text", tooltip}}));
    const double vk = G.vita_menus() ? 1.3 : 1;  // (Vitalatro, Vita menus: the counts larger)
    Value val_node = value.is_table() ? node(UIT_O, vl::T({{"object", obj(new DynaText(vl::T({{"string", value}, {"colours", Value(A({col("RED")}))}, {"scale", 0.4 * vk},
                                                                                                {"silent", true}, {"shadow", true}, {"pop_in_rate", 10}, {"pop_delay", 4}})))}}))
                                      : node(UIT_T, vl::T({{"text", value.truthy() ? value : Value("NIL")}, {"colour", text_colour}, {"scale", 0.4 * vk}, {"lang", en()}, {"shadow", true}}));
    return node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.07}, {"force_focus", true}, {"focus_args", Value(vl::T({{"type", "tally_sprite"}}))}, {"tooltip", tip}}),
                A({node(UIT_R, vl::T({{"align", "cm"}, {"r", 0.1}, {"padding", 0.04}, {"emboss", 0.05}, {"colour", col("JOKER_GREY")}}),
                        A({node(UIT_O, vl::T({{"w", 0.5}, {"h", 0.5}, {"can_collide", false}, {"object", obj(ts)}, {"tooltip", tip}}))})),
                   node(UIT_R, vl::T({{"align", "cm"}}), A({val_node}))}));
}

// ---------------------------------------------------------------- Vitalatro layout variants: the deck view
namespace {
// the deck view's counts (as view_deck computes them)
struct DeckStats {
    std::map<std::string, int> suit, mod_suit;
    int rank[13] = {}, mod_rank[13] = {};
    int face = 0, mod_face = 0, num = 0, mod_num = 0, ace = 0, mod_ace = 0, wheel = 0;
    bool modded = false;
    Value flip_col;
};
DeckStats deck_stats(const std::vector<Card *> &cards, bool unplayed_only) {
    DeckStats d;
    for (Card *v : cards) {
        if (v->ability->get(K("name")).equals("Stone Card")) continue;
        if (unplayed_only && !((v->area && v->area == G.deck.get()) || v->ability->get(K("wheel_flipped")).truthy())) continue;
        if (v->ability->get(K("wheel_flipped")).truthy() && unplayed_only) d.wheel++;
        d.suit[fld(Value(v->base), "suit").to_string()]++;
        for (const char *s : suit_map) d.mod_suit[s] += v->is_suit(Value(s)) ? 1 : 0;
        const int id = v->get_id();
        d.face += (id == 11 || id == 12 || id == 13) ? 1 : 0;
        d.mod_face += v->is_face() ? 1 : 0;
        if (id > 1 && id < 11) {
            d.num++;
            if (!v->debuff) d.mod_num++;
        }
        if (id == 14) {
            d.ace++;
            if (!v->debuff) d.mod_ace++;
        }
        if (id >= 2 && id <= 14) {
            d.rank[id - 2]++;
            if (!v->debuff) d.mod_rank[id - 2]++;
        }
    }
    d.modded = d.face != d.mod_face;
    for (const char *s : suit_map) d.modded = d.modded || d.mod_suit[s] != d.suit[s];
    d.flip_col = d.wheel > 0 ? Value(mix_colours(col("FILTER"), col("WHITE"), 0.7f)) : col("WHITE");
    return d;
}
const char *kRankName[] = {"2", "3", "4", "5", "6", "7", "8", "9", "10", "J", "Q", "K", "A"};
int suit_icon_x(const std::string &s) { return s == "Spades" ? 3 : s == "Hearts" ? 0 : s == "Clubs" ? 2 : 1; }
Sprite *suit_icon(const std::string &s, float size) {
    SpritePos p;
    p.x = (float)suit_icon_x(s);
    p.y = 1;
    auto *ts = new Sprite(0, 0, size, size, &G.ASSET_ATLAS[ui_atlas()], p);
    ts->states.drag.can = false;
    ts->states.hover.can = false;
    ts->states.collide.can = false;
    return ts;
}
// a count: "a" (or the base and effective values when they differ), at scale s
Value count_node(int a, int b, const Value &flip_col, double s) {
    if (a == b) return node(UIT_T, vl::T({{"text", str(std::to_string(a))}, {"lang", en()}, {"colour", flip_col}, {"scale", s}, {"shadow", true}}));
    return node(UIT_O, vl::T({{"object", obj(new DynaText(vl::T({{"string", two_part(std::to_string(a), flip_col, std::to_string(b))}, {"colours", Value(A({col("RED")}))},
                                                                 {"scale", s * 0.9}, {"silent", true}, {"shadow", true}, {"pop_in_rate", 10}, {"pop_delay", 4}})))}}));
}
// the tallies (aces, faces, numbers, then the four suits), with counts at scale s, laid out in rows of per_row
Value tallies(const DeckStats &d, double s, int per_row) {
    struct T {
        int x, y, a, b;
        Value tip;
    };
    auto suit_tip = [](const char *su) { return Value(A({localize(su, "suits_plural")})); };
    std::vector<T> ts = {{1, 0, d.ace, d.mod_ace, Value(A({localize("k_aces")}))},
                         {2, 0, d.face, d.mod_face, Value(A({localize("k_face_cards")}))},
                         {3, 0, d.num, d.mod_num, Value(A({localize("k_numbered_cards")}))}};
    for (const char *su : suit_map) ts.push_back({suit_icon_x(su), 1, const_cast<DeckStats &>(d).suit[su], const_cast<DeckStats &>(d).mod_suit[su], suit_tip(su)});
    TableRef rows = new_table(), row = new_table();
    for (auto &t : ts) {
        Value tn = tally_sprite(t.x, t.y, two_part(std::to_string(t.a), d.flip_col, std::to_string(t.b)), t.tip);
        // (the count's scale: its last node)
        scale_tree(tn, s / (0.4 * (G.vita_menus() ? 1.3 : 1)));
        row->push(tn);
        if (row->len() == per_row) {
            rows->push(node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}}), row));
            row = new_table();
        }
    }
    if (row->len() > 0) rows->push(node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}}), row));
    return node(UIT_C, vl::T({{"align", "cm"}}), rows);
}
// the 13 rank counts (A first), in rows of per_row, labels at scale s
Value rank_counts(const DeckStats &d, double s, int per_row) {
    TableRef rows = new_table(), row = new_table();
    for (int i = 12; i >= 0; i--) {
        row->push(node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.05}}),
                       A({node(UIT_R, vl::T({{"align", "cm"}, {"r", 0.1}, {"padding", 0.04}, {"emboss", 0.04}, {"minw", 1.4 * s}, {"colour", col("L_BLACK")}}),
                               A({node(UIT_T, vl::T({{"text", kRankName[i]}, {"lang", en()}, {"colour", col("JOKER_GREY")}, {"scale", s}, {"shadow", true}}))})),
                          node(UIT_R, vl::T({{"align", "cm"}, {"minh", 1.2 * s}}), A({count_node(d.rank[i], d.mod_rank[i], d.flip_col, s * 1.1)}))})));
        if (row->len() == per_row) {
            rows->push(node(UIT_R, vl::T({{"align", "cm"}}), row));
            row = new_table();
        }
    }
    if (row->len() > 0) rows->push(node(UIT_R, vl::T({{"align", "cm"}}), row));
    return node(UIT_C, vl::T({{"align", "cm"}}), rows);
}
Value deck_name_box(Back *back, double s, double desc_scale) {
    const std::string bname = back->loc_name.to_string();
    TableRef back_ui = back->generate_UI(Value(), 0, 0.5);
    scale_tree(Value(back_ui), desc_scale);
    return node(UIT_C, vl::T({{"align", "cm"}, {"r", 0.1}, {"colour", col("L_BLACK")}, {"emboss", 0.05}, {"padding", 0.12}}),
                A({node(UIT_R, vl::T({{"align", "cm"}}),
                        A({node(UIT_O, vl::T({{"object", obj(new DynaText(vl::T({{"string", back->loc_name}, {"colours", Value(A({col("WHITE")}))}, {"bump", true}, {"rotate", true},
                                                                                  {"shadow", true}, {"scale", s - bname.size() * 0.01}})))}}))})),
                   node(UIT_R, vl::T({{"align", "cm"}, {"r", 0.1}, {"padding", 0.1}, {"minw", 2.5}, {"minh", 1.1}, {"colour", col("WHITE")}, {"emboss", 0.05}}),
                        A({node(UIT_O, vl::T({{"object", obj(new UIBox(back_ui, vl::T({{"offset", Value(vl::T({{"x", 0}, {"y", 0}}))}})))}}))}))}));
}
Value notes_row(const DeckStats &d, double s) {
    TableRef notes = new_table();
    if (d.modded)
        notes->push(node(UIT_R, vl::T({{"align", "cm"}}),
                         A({node(UIT_C, vl::T({{"padding", 0.3}, {"r", 0.1}, {"colour", Value(mix_colours(col("BLUE"), col("WHITE"), 0.7f))}}), new_table()),
                            text_node(str(" " + localize("ph_deck_preview_effective").to_string()), s, col("WHITE"), false)})));
    if (d.wheel > 0)
        notes->push(node(UIT_R, vl::T({{"align", "cm"}}),
                         A({node(UIT_C, vl::T({{"padding", 0.3}, {"r", 0.1}, {"colour", d.flip_col}}), new_table()),
                            text_node(str(" " + localize(vl::T({{"type", "variable"}, {"key", d.wheel > 1 ? "deck_preview_wheel_plural" : "deck_preview_wheel_singular"},
                                                                 {"vars", Value(A({Value((double)d.wheel)}))}}))
                                                      .to_string()),
                                      s, col("WHITE"), false)})));
    return node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}}), notes);
}
// the cards of a suit in a card area (greyed: not in the deck any more)
Value suit_cards(const std::vector<Card *> &list, bool unplayed_only, float width_cards, float h, double card_w) {
    auto *area = new CardArea(G.ROOM->T->x + 0.2f * G.ROOM->T->w / 2, G.ROOM->T->h, width_cards * G.CARD_W, h * G.CARD_H,
                              vl::T({{"card_limit", (double)list.size()}, {"type", "title"}, {"view_deck", true}, {"highlight_limit", 0}, {"card_w", G.CARD_W * card_w},
                                     {"draw_layers", Value(A({"card"}))}}));
    for (Card *c : list) {
        const bool greyed = unplayed_only && !((c->area && c->area == G.deck.get()) || c->ability->get(K("wheel_flipped")).truthy());
        Card *copy = copy_card(c, nullptr, (float)card_w);
        copy->greyed = greyed;
        copy->T->x = area->T->x + area->T->w / 2;
        copy->T->y = area->T->y;
        copy->hard_set_T();
        area->emplace(copy);
    }
    return node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0}}), A({node(UIT_O, vl::T({{"object", obj(area)}}))}));
}
std::map<std::string, std::vector<Card *>> cards_by_suit(const std::vector<Card *> &cards) {
    std::map<std::string, std::vector<Card *>> s;
    for (Card *c : cards) s[fld(Value(c->base), "suit").to_string()].push_back(c);
    return s;
}
}  // namespace

TableRef view_deck_variant(bool unplayed_only) {
    const int v = uiv("deck_view");
    G.VIEWING_DECK = true;
    const std::vector<Card *> cards = sorted_playing_cards();
    auto SUITS = cards_by_suit(cards);
    const DeckStats d = deck_stats(cards, unplayed_only);
    Back *back = gv("selected_back").as<Back>();
    auto all_cards = [SUITS, unplayed_only](float wc, float h, double cw) mutable {
        TableRef t = new_table();
        for (const char *s : suit_map)
            if (!SUITS[s].empty()) t->push(suit_cards(SUITS[s], unplayed_only, wc, h, cw));
        return node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.1}, {"r", 0.1}, {"colour", col("BLACK")}, {"emboss", 0.05}}), t);
    };
    auto counts_page = [d, back](double s) {
        return node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.1}, {"r", 0.1}, {"colour", col("BLACK")}, {"emboss", 0.05}}),
                    A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}}),
                            A({deck_name_box(back, 0.6, 1.5), node(UIT_B, vl::T({{"w", 0.2}, {"h", 0.1}})),
                               node(UIT_C, vl::T({{"align", "cm"}, {"r", 0.1}, {"colour", col("L_BLACK")}, {"emboss", 0.05}, {"padding", 0.1}}), A({tallies(d, s, 7)}))})),
                       node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}, {"r", 0.1}, {"colour", col("L_BLACK")}}), A({rank_counts(d, s * 0.9, 13)})), notes_row(d, 0.4)}));
    };
    if (v == 2) {
        // one column: name, tallies and ranks in bands, then the cards
        return root_of(A({node(UIT_R, vl::T({{"align", "cm"}}), A({counts_page(0.55)})), node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}}), A({all_cards(6.6f, 0.42f, 0.55)}))}));
    }
    if (v == 3) {
        // tabs: the cards, the counts (larger)
        auto tab = [](const char *label, bool chosen, std::function<TableRef()> f) {
            TableRef t = vl::T({{"label", localize(label)}, {"tab_definition_function", obj(func([f](const Value &) { return Value(f()); }))}});
            if (chosen) t->set("chosen", true);
            return Value(t);
        };
        TableRef tabs = A({tab("b_deck", true, [all_cards]() mutable { return root_of(A({all_cards(7.2f, 0.6f, 0.72)})); }),
                           tab("b_stats", false, [counts_page] { return root_of(A({counts_page(0.62)})); })});
        return root_of(A({Value(create_tabs(vl::T({{"tabs", Value(tabs)}, {"no_shoulders", true}, {"text_scale", 0.45}, {"scale", 1}, {"padding", 0.05}})))}));
    }
    // D: a list (the deck, then each suit with its count) + the selection, big
    TableRef list = A({vl_list_item("deck_view", 1, A({text_node(localize("b_deck"), 0.45, ui_col("TEXT_LIGHT"))}), 3, 0.75, Value(), true)});
    std::vector<std::string> suits;
    for (const char *s : suit_map)
        if (!SUITS[s].empty()) suits.push_back(s);
    DeckStats dd = d;
    for (size_t i = 0; i < suits.size(); i++)
        list->push(vl_list_item("deck_view", (int)i + 2,
                                A({node(UIT_C, vl::T({{"align", "cm"}}), A({node(UIT_O, vl::T({{"can_collide", false}, {"object", obj(suit_icon(suits[i], 0.5f))}}))})),
                                   node(UIT_B, vl::T({{"w", 0.15}, {"h", 0.1}})), count_node(dd.suit[suits[i]], dd.mod_suit[suits[i]], d.flip_col, 0.55)}),
                                3, 0.75, Value(mix_colours(col("SUITS").get(Value(suits[i])), col("L_BLACK"), 0.5f)), false));
    auto detail = [=](int i) mutable {
        if (i == 1)
            return root_of(A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}}), A({deck_name_box(back, 0.65, 1.6)})),
                              node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}}), A({tallies(d, 0.62, 4)})),
                              node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}, {"r", 0.1}, {"colour", col("L_BLACK")}}), A({rank_counts(d, 0.48, 7)})), notes_row(d, 0.38)}),
                           0.12, col("BLACK"));
        const std::string s = suits[i - 2];
        // this suit's rank counts
        TableRef row = new_table();
        std::map<int, int> rc;
        for (Card *c : SUITS[s])
            if (!(unplayed_only && !((c->area && c->area == G.deck.get()) || c->ability->get(K("wheel_flipped")).truthy())) && !c->ability->get(K("name")).equals("Stone Card"))
                rc[c->get_id()]++;
        for (int id = 14; id >= 2; id--)
            row->push(node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.04}}),
                           A({node(UIT_R, vl::T({{"align", "cm"}, {"r", 0.1}, {"padding", 0.03}, {"minw", 0.62}, {"colour", col("L_BLACK")}}),
                                   A({node(UIT_T, vl::T({{"text", kRankName[id - 2]}, {"lang", en()}, {"colour", col("JOKER_GREY")}, {"scale", 0.45}, {"shadow", true}}))})),
                              node(UIT_R, vl::T({{"align", "cm"}, {"minh", 0.5}}),
                                   A({node(UIT_T, vl::T({{"text", str(std::to_string(rc[id]))}, {"lang", en()}, {"colour", rc[id] > 0 ? d.flip_col : ui_col("TRANSPARENT_LIGHT")},
                                                         {"scale", 0.5}, {"shadow", true}}))}))})));
        return root_of(A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}}),
                               A({node(UIT_O, vl::T({{"can_collide", false}, {"object", obj(suit_icon(s, 0.7f))}})), node(UIT_B, vl::T({{"w", 0.2}, {"h", 0.1}})),
                                  text_node(localize(s, "suits_plural"), 0.7, col("WHITE")), node(UIT_B, vl::T({{"w", 0.3}, {"h", 0.1}})),
                                  count_node(dd.suit[s], dd.mod_suit[s], d.flip_col, 0.7)})),
                          suit_cards(SUITS[s], unplayed_only, 7.6f, 0.9f, 0.85), node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}}), row)}),
                       0.12, col("BLACK"));
    };
    return root_of(A({node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.08}}), list), node(UIT_C, vl::T({{"align", "cm"}, {"minw", 0.15}}), new_table()),
                      node(UIT_C, vl::T({{"align", "cm"}}), A({vl_detail_slot("deck_view", detail, 1)}))}),
                   0.05);
}

// G.UIDEF.view_deck(unplayed_only)
TableRef view_deck(bool unplayed_only) {
    if (uiv("deck_view") >= 2) return view_deck_variant(unplayed_only);  // (Vitalatro: the layout variants)
    // (Vitalatro, A: the texts larger, the cards' rows a bit narrower to make room for them)
    const bool a = uiv("deck_view") == 1;
    TableRef deck_tables = new_table();
    G.VIEWING_DECK = true;
    const std::vector<Card *> cards = sorted_playing_cards();
    std::map<std::string, std::vector<Card *>> SUITS;
    for (Card *c : cards) SUITS[fld(Value(c->base), "suit").to_string()].push_back(c);
    for (const char *suit : suit_map) {
        const auto &list = SUITS[suit];
        if (list.empty()) continue;
        auto *area = new CardArea(G.ROOM->T->x + 0.2f * G.ROOM->T->w / 2, G.ROOM->T->h, (a ? 6.1f : 6.5f) * G.CARD_W, 0.6f * G.CARD_H,
                                  vl::T({{"card_limit", (double)list.size()}, {"type", "title"}, {"view_deck", true}, {"highlight_limit", 0}, {"card_w", G.CARD_W * 0.7},
                                         {"draw_layers", Value(A({"card"}))}}));
        deck_tables->push(node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0}}), A({node(UIT_O, vl::T({{"object", obj(area)}}))})));
        for (Card *c : list) {
            const bool greyed = unplayed_only && !((c->area && c->area == G.deck.get()) || c->ability->get(K("wheel_flipped")).truthy());
            Card *copy = copy_card(c, nullptr, 0.7);
            copy->greyed = greyed;
            copy->T->x = area->T->x + area->T->w / 2;
            copy->T->y = area->T->y;
            copy->hard_set_T();
            area->emplace(copy);
        }
    }

    Value flip_col = col("WHITE");
    std::map<std::string, int> suit_t, mod_suit_t;
    int rank_t[13] = {}, mod_rank_t[13] = {};
    const char *rank_name[] = {"2", "3", "4", "5", "6", "7", "8", "9", "10", "J", "Q", "K", "A"};
    int face = 0, mod_face = 0, num = 0, mod_num = 0, ace = 0, mod_ace = 0, wheel = 0;
    for (Card *v : cards) {
        if (v->ability->get(K("name")).equals("Stone Card")) continue;
        if (unplayed_only && !((v->area && v->area == G.deck.get()) || v->ability->get(K("wheel_flipped")).truthy())) continue;
        if (v->ability->get(K("wheel_flipped")).truthy() && unplayed_only) wheel++;
        suit_t[fld(Value(v->base), "suit").to_string()]++;
        for (const char *s : suit_map) mod_suit_t[s] += v->is_suit(Value(s)) ? 1 : 0;
        const int id = v->get_id();
        face += (id == 11 || id == 12 || id == 13) ? 1 : 0;
        mod_face += v->is_face() ? 1 : 0;
        if (id > 1 && id < 11) {
            num++;
            if (!v->debuff) mod_num++;
        }
        if (id == 14) {
            ace++;
            if (!v->debuff) mod_ace++;
        }
        if (id >= 2 && id <= 14) {
            rank_t[id - 2]++;
            if (!v->debuff) mod_rank_t[id - 2]++;
        }
    }
    bool modded = face != mod_face;
    for (const char *s : suit_map) modded = modded || mod_suit_t[s] != suit_t[s];
    if (wheel > 0) flip_col = Value(mix_colours(col("FILTER"), col("WHITE"), 0.7f));

    TableRef rank_cols = new_table();
    for (int i = 12; i >= 0; i--) {
        const bool delta = mod_rank_t[i] != rank_t[i];
        Value count = delta ? node(UIT_O, vl::T({{"object", obj(new DynaText(vl::T({{"string", two_part(std::to_string(rank_t[i]), flip_col, std::to_string(mod_rank_t[i]))},
                                                                                      {"colours", Value(A({col("RED")}))},
                                                                                      {"scale", a ? 0.5 : 0.4},
                                                                                      {"y_offset", -2},
                                                                                      {"silent", true},
                                                                                      {"shadow", true},
                                                                                      {"pop_in_rate", 10},
                                                                                      {"pop_delay", 4}})))}}))
                            : node(UIT_T, vl::T({{"text", str(std::to_string(rank_t[i]))}, {"lang", en()}, {"colour", flip_col}, {"scale", a ? 0.54 : 0.45}, {"shadow", true}}));
        rank_cols->push(node(UIT_R, vl::T({{"align", "cm"}, {"padding", a ? 0.04 : 0.07}}),
                             A({node(UIT_C, vl::T({{"align", "cm"}, {"r", 0.1}, {"padding", 0.04}, {"emboss", 0.04}, {"minw", a ? 0.62 : 0.5}, {"colour", col("L_BLACK")}}),
                                     A({node(UIT_T, vl::T({{"text", rank_name[i]}, {"lang", en()}, {"colour", col("JOKER_GREY")}, {"scale", a ? 0.44 : 0.35}, {"shadow", true}}))})),
                                node(UIT_C, vl::T({{"align", "cr"}, {"minw", a ? 0.5 : 0.4}}), A({count}))})));
    }

    Back *back = gv("selected_back").as<Back>();
    const std::string bname = back->loc_name.to_string();
    auto tally = [&](int x, int y, int a, int b, const Value &tip) { return tally_sprite(x, y, two_part(std::to_string(a), flip_col, std::to_string(b)), tip); };
    TableRef base_parts = A({Value(vl::T({{"string", localize("k_base_cards")}, {"colour", col("RED")}}))});
    if (modded) base_parts->push(Value(vl::T({{"string", localize("k_effective")}, {"colour", col("BLUE")}})));
    auto suit_tip = [](const char *s) { return Value(A({localize(s, "suits_plural")})); };
    TableRef notes = new_table();
    if (modded)
        notes->push(node(UIT_R, vl::T({{"align", "cm"}}),
                         A({node(UIT_C, vl::T({{"padding", 0.3}, {"r", 0.1}, {"colour", Value(mix_colours(col("BLUE"), col("WHITE"), 0.7f))}}), new_table()),
                            node(UIT_T, vl::T({{"text", str(" " + localize("ph_deck_preview_effective").to_string())}, {"colour", col("WHITE")}, {"scale", a ? 0.38 : 0.3}}))})));
    if (wheel > 0)
        notes->push(node(UIT_R, vl::T({{"align", "cm"}}),
                         A({node(UIT_C, vl::T({{"padding", 0.3}, {"r", 0.1}, {"colour", flip_col}}), new_table()),
                            node(UIT_T, vl::T({{"text", str(" " + localize(vl::T({{"type", "variable"}, {"key", wheel > 1 ? "deck_preview_wheel_plural" : "deck_preview_wheel_singular"},
                                                                                   {"vars", Value(A({Value((double)wheel)}))}}))
                                                                      .to_string())},
                                                 {"colour", col("WHITE")},
                                                 {"scale", a ? 0.38 : 0.3}}))})));
    TableRef back_ui = a ? back->generate_UI(Value(), 0.9, 0.5) : nullptr;  // (otherwise built in its place, as the original)
    if (a) scale_tree(Value(back_ui), 1.3);
    return TableRef(node(
        UIT_ROOT, vl::T({{"align", "cm"}, {"colour", col("CLEAR")}}),
        A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}}), new_table()),
           node(UIT_R, vl::T({{"align", "cm"}}),
                A({node(UIT_C, vl::T({{"align", "cm"}, {"minw", 1.5}, {"minh", 2}, {"r", 0.1}, {"colour", col("BLACK")}, {"emboss", 0.05}}),
                        A({node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.1}}),
                                A({node(UIT_R, vl::T({{"align", "cm"}, {"r", 0.1}, {"colour", col("L_BLACK")}, {"emboss", 0.05}, {"padding", 0.15}}),
                                        A({node(UIT_R, vl::T({{"align", "cm"}}),
                                                A({node(UIT_O, vl::T({{"object", obj(new DynaText(vl::T({{"string", back->loc_name}, {"colours", Value(A({col("WHITE")}))}, {"bump", true},
                                                                                                          {"rotate", true}, {"shadow", true},
                                                                                                          {"scale", (0.6 - bname.size() * 0.01) * (a ? 1.2 : 1)}})))}}))})),
                                           node(UIT_R, vl::T({{"align", "cm"}, {"r", 0.1}, {"padding", 0.1}, {"minw", 2.5}, {"minh", 1.3}, {"colour", col("WHITE")}, {"emboss", 0.05}}),
                                                A({node(UIT_O, vl::T({{"object", obj(new UIBox(a ? back_ui : back->generate_UI(Value(), G.vita_menus() ? 0.9 : 0.7, 0.5),
                                                                                               vl::T({{"offset", Value(vl::T({{"x", 0}, {"y", 0}}))}})))}}))}))})),
                                   node(UIT_R, vl::T({{"align", "cm"}, {"r", 0.1}, {"outline_colour", col("L_BLACK")}, {"line_emboss", 0.05}, {"outline", 1.5}}),
                                        A({node(UIT_R, vl::T({{"align", "cm"}, {"minh", 0.05}, {"padding", 0.07}}),
                                                A({node(UIT_O, vl::T({{"object", obj(new DynaText(vl::T({{"string", Value(base_parts)}, {"colours", Value(A({col("RED")}))},
                                                                                                          {"silent", true}, {"scale", a ? 0.6 : G.vita_menus() ? 0.5 : 0.4}, {"pop_in_rate", 10},
                                                                                                          {"pop_delay", 4}})))}}))})),
                                           node(UIT_R, vl::T({{"align", "cm"}, {"minh", 0.05}, {"padding", 0.1}}),
                                                A({tally(1, 0, ace, mod_ace, Value(A({localize("k_aces")}))), tally(2, 0, face, mod_face, Value(A({localize("k_face_cards")}))),
                                                   tally(3, 0, num, mod_num, Value(A({localize("k_numbered_cards")})))})),
                                           node(UIT_R, vl::T({{"align", "cm"}, {"minh", 0.05}, {"padding", 0.1}}),
                                                A({tally(3, 1, suit_t["Spades"], mod_suit_t["Spades"], suit_tip("Spades")),
                                                   tally(0, 1, suit_t["Hearts"], mod_suit_t["Hearts"], suit_tip("Hearts"))})),
                                           node(UIT_R, vl::T({{"align", "cm"}, {"minh", 0.05}, {"padding", 0.1}}),
                                                A({tally(2, 1, suit_t["Clubs"], mod_suit_t["Clubs"], suit_tip("Clubs")),
                                                   tally(1, 1, suit_t["Diamonds"], mod_suit_t["Diamonds"], suit_tip("Diamonds"))}))}))})),
                           node(UIT_C, vl::T({{"align", "cm"}}), rank_cols), node(UIT_B, vl::T({{"w", 0.1}, {"h", 0.1}}))})),
                   node(UIT_B, vl::T({{"w", 0.2}, {"h", 0.1}})),
                   node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.1}, {"r", 0.1}, {"colour", col("BLACK")}, {"emboss", 0.05}}), deck_tables)})),
           node(UIT_R, vl::T({{"align", "cm"}, {"minh", 0.8}, {"padding", 0.05}}), notes)}))
                        .table());
}

// G.UIDEF.deck_info(_show_remaining)
TableRef deck_info(bool show_remaining) {
    auto tab = [](const char *label, bool chosen, const Value &arg) {
        TableRef t = vl::T({{"label", localize(label)}, {"tab_definition_function", obj(func([](const Value &a) { return Value(view_deck(a.truthy())); }))},
                            {"tab_definition_function_args", arg}});
        if (chosen) t->set("chosen", true);
        return Value(t);
    };
    TableRef tabs = show_remaining ? A({tab("b_remaining", true, Value(true)), tab("b_full_deck", false, Value())}) : A({tab("b_full_deck", true, Value())});
    return create_UIBox_generic_options(vl::T({{"contents", Value(A({Value(create_tabs(vl::T({{"tabs", Value(tabs)}, {"tab_h", uiv("deck_view") >= 2 ? 0 : 8}, {"snap_to_nav", true}})))}))}}));
}

// ---------------------------------------------------------------- Vitalatro layout variants: the deck preview
// B: the grid in two halves (A-8 over 7-2), large; C: ranks as rows, two tables side by side;
// D: the suit totals large on the left, the rank totals and the grid on the right
TableRef deck_preview_variant() {
    const int v = uiv("deck_peek");
    std::map<std::string, int> suit_counts, mod_suit_counts;
    std::map<std::string, std::map<int, int>> SUITS;
    std::map<int, int> rank_counts;
    int wheel = 0, stones = 0;
    bool has_stones = false;
    for (Card *c : sorted_playing_cards()) {
        if (c->ability->get(K("effect")).equals("Stone Card")) has_stones = true;
        if (!((c->area && c->area == G.deck.get()) || c->ability->get(K("wheel_flipped")).truthy())) continue;
        if (c->ability->get(K("wheel_flipped")).truthy()) wheel++;
        if (c->ability->get(K("effect")).equals("Stone Card")) {
            stones++;
            continue;
        }
        const std::string suit = fld(Value(c->base), "suit").to_string();
        for (const char *s : suit_map) {
            if (suit == s) suit_counts[s]++;
            if (c->is_suit(Value(s))) mod_suit_counts[s]++;
        }
        const int id = (int)fld(Value(c->base), "id").num();
        if (id >= 1 && id <= 14) SUITS[suit][id]++;
        rank_counts[id]++;
    }
    const Value flip_col = wheel > 0 ? Value(mix_colours(col("FILTER"), col("WHITE"), 0.7f)) : col("WHITE");
    const Value bg = col("JOKER_GREY");
    bool mod_diff = false;
    for (const char *s : suit_map) mod_diff = mod_diff || mod_suit_counts[s] != suit_counts[s];
    auto rank_name = [](int id) { return std::string(kRankName[id - 2]); };
    auto num = [&](int n, double s, double zero_s) {
        return node(UIT_T, vl::T({{"text", str(std::to_string(n))}, {"colour", n > 0 ? flip_col : ui_col("TRANSPARENT_LIGHT")}, {"scale", n > 0 ? s : zero_s}, {"shadow", true},
                                  {"lang", en()}}));
    };
    auto rank_label = [&](int id, double s, double minw, double minh) {
        const std::string r = rank_name(id);
        Value rc = Value(mix_colours((r == "K" || r == "Q" || r == "J") ? col("WHITE") : bg, bg, 0.8f));
        return node(UIT_C, vl::T({{"align", "cm"}, {"r", 0.1}, {"minw", minw}, {"minh", minh}, {"colour", rc}, {"emboss", 0.04}, {"padding", 0.03}}),
                    A({node(UIT_T, vl::T({{"text", str(r)}, {"colour", col("BLACK")}, {"lang", en()}, {"scale", s}}))}));
    };
    auto suit_bg = [](const char *s) { return Value(mix_colours(col("SUITS").get(Value(s)), col("L_BLACK"), 0.7f)); };
    // a suit's total (and its effective count when different)
    auto suit_total = [&](const char *s, double sc, double icon, double minw) {
        TableRef cnt = A({num(suit_counts[s], sc, sc)});
        if (mod_suit_counts[s] != suit_counts[s])
            cnt->push(node(UIT_T, vl::T({{"text", str(" (" + std::to_string(mod_suit_counts[s]) + ")")}, {"colour", Value(mix_colours(col("BLUE"), col("WHITE"), 0.7f))},
                                         {"scale", sc * 0.9}, {"shadow", true}, {"lang", en()}})));
        return node(UIT_R, vl::T({{"align", "cm"}, {"r", 0.1}, {"padding", 0.04}, {"colour", col("JOKER_GREY")}}),
                    A({node(UIT_C, vl::T({{"align", "cm"}, {"minw", icon + 0.1}}), A({node(UIT_O, vl::T({{"can_collide", false}, {"object", obj(suit_icon(s, (float)icon))}}))})),
                       node(UIT_C, vl::T({{"align", "cm"}, {"minw", minw}, {"minh", icon}, {"colour", col("L_BLACK")}, {"r", 0.1}}), cnt)}));
    };
    auto stones_row = [&](double s) {
        if (!has_stones) return Value();
        return node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.04}}),
                    A({text_node(str(localize("ph_deck_preview_stones").to_string() + ": "), s * 0.8, col("WHITE")), num(stones, s, s)}));
    };
    TableRef inner = new_table();
    if (v == 2) {
        // one table across the screen, larger
        const double s = 0.46, minw = 0.74, minh = 0.5;
        TableRef head = A({node(UIT_C, vl::T({{"align", "cm"}, {"minw", 1.75}}), new_table())});
        for (int id = 14; id >= 2; id--)
            head->push(node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.02}}),
                            A({node(UIT_R, vl::T({{"align", "cm"}}), A({rank_label(id, s * 1.05, minw, minh)})),
                               node(UIT_R, vl::T({{"align", "cm"}, {"minw", minw + 0.04}, {"minh", minh}, {"colour", col("L_BLACK")}, {"r", 0.1}}), A({num(rank_counts[id], s, s)}))})));
        inner->push(node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.03}}), head));
        for (const char *su : suit_map) {
            TableRef row = A({node(UIT_C, vl::T({{"align", "cm"}, {"minw", 1.75}}), A({suit_total(su, s, 0.42, 1.05)}))});
            for (int id = 14; id >= 2; id--)
                row->push(node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.02}, {"minw", minw + 0.04}, {"minh", minh}}), A({num(SUITS[su][id], s, s * 0.85)})));
            inner->push(node(UIT_R, vl::T({{"align", "cm"}, {"r", 0.1}, {"padding", 0.03}, {"colour", suit_bg(su)}}), row));
        }
        if (has_stones) inner->push(stones_row(s));
    } else if (v == 3) {
        const double s = 0.46, minw = 0.72, minh = 0.5;
        auto table = [&](int from, int to, bool totals) {
            TableRef head = A({node(UIT_C, vl::T({{"align", "cm"}, {"minw", minw}}), new_table())});
            for (const char *su : suit_map)
                head->push(node(UIT_C, vl::T({{"align", "cm"}, {"minw", minw + 0.06}, {"minh", minh}, {"r", 0.1}, {"colour", suit_bg(su)}}),
                                A({node(UIT_O, vl::T({{"can_collide", false}, {"object", obj(suit_icon(su, 0.42f))}}))})));
            head->push(node(UIT_C, vl::T({{"align", "cm"}, {"minw", minw + 0.06}}), new_table()));
            TableRef rows = A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.03}}), head)});
            for (int id = from; id >= to; id--) {
                TableRef row = A({rank_label(id, s * 1.05, minw, minh)});
                for (const char *su : suit_map) row->push(node(UIT_C, vl::T({{"align", "cm"}, {"minw", minw + 0.06}, {"minh", minh}}), A({num(SUITS[su][id], s, s * 0.85)})));
                row->push(node(UIT_C, vl::T({{"align", "cm"}, {"minw", minw + 0.06}, {"minh", minh}, {"colour", col("L_BLACK")}, {"r", 0.1}}), A({num(rank_counts[id], s, s)})));
                rows->push(node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.03}, {"r", 0.1}, {"colour", Value(darken(col("L_BLACK"), 0.1f))}}), row));
            }
            if (totals) {
                TableRef row = A({node(UIT_C, vl::T({{"align", "cm"}, {"minw", minw}}), new_table())});
                for (const char *su : suit_map)
                    row->push(node(UIT_C, vl::T({{"align", "cm"}, {"minw", minw + 0.06}, {"minh", minh}, {"colour", col("JOKER_GREY")}, {"r", 0.1}}),
                                   A({num(suit_counts[su], s * 1.05, s)})));
                row->push(node(UIT_C, vl::T({{"align", "cm"}, {"minw", minw + 0.06}}), new_table()));
                rows->push(node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.03}}), row));
            }
            return node(UIT_C, vl::T({{"align", "tm"}, {"padding", 0.06}}), rows);
        };
        inner->push(node(UIT_R, vl::T({{"align", "cm"}}), A({table(14, 8, false), table(7, 2, true)})));
        if (has_stones) inner->push(stones_row(s));
    } else {
        // D
        TableRef left = new_table();
        for (const char *su : suit_map) left->push(node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.04}}), A({suit_total(su, 0.62, 0.6, 1.6)})));
        if (has_stones) left->push(stones_row(0.5));
        const double s = 0.4, minw = 0.6, minh = 0.42;
        TableRef head = new_table();
        for (int id = 14; id >= 2; id--)
            head->push(node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.02}}),
                            A({node(UIT_R, vl::T({{"align", "cm"}}), A({rank_label(id, 0.5, minw, 0.5)})),
                               node(UIT_R, vl::T({{"align", "cm"}, {"minw", minw + 0.04}, {"minh", 0.5}, {"colour", col("L_BLACK")}, {"r", 0.1}}), A({num(rank_counts[id], 0.5, 0.5)}))})));
        TableRef grid = A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.03}}), head)});
        for (const char *su : suit_map) {
            TableRef row = new_table();
            for (int id = 14; id >= 2; id--)
                row->push(node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.02}, {"minw", minw + 0.04}, {"minh", minh}}), A({num(SUITS[su][id], s, s * 0.85)})));
            grid->push(node(UIT_R, vl::T({{"align", "cm"}, {"r", 0.1}, {"padding", 0.03}, {"colour", suit_bg(su)}}), row));
        }
        inner->push(node(UIT_R, vl::T({{"align", "cm"}}),
                         A({node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.05}}), left), node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.05}}), grid)})));
    }
    if (mod_diff)
        inner->push(node(UIT_R, vl::T({{"align", "cm"}}),
                         A({node(UIT_C, vl::T({{"padding", 0.3}, {"r", 0.1}, {"colour", Value(mix_colours(col("BLUE"), col("WHITE"), 0.7f))}}), new_table()),
                            text_node(str(" " + localize("ph_deck_preview_effective").to_string()), 0.4, col("WHITE"), false)})));
    if (wheel > 0)
        inner->push(node(UIT_R, vl::T({{"align", "cm"}}),
                         A({node(UIT_C, vl::T({{"padding", 0.3}, {"r", 0.1}, {"colour", flip_col}}), new_table()),
                            text_node(str(" " + localize(vl::T({{"type", "variable"}, {"key", wheel > 1 ? "deck_preview_wheel_plural" : "deck_preview_wheel_singular"},
                                                                 {"vars", Value(A({Value((double)wheel)}))}}))
                                                      .to_string()),
                                      0.4, col("WHITE"), false)})));
    return TableRef(node(UIT_ROOT, vl::T({{"align", "cm"}, {"colour", col("JOKER_GREY")}, {"r", 0.1}, {"emboss", 0.05}, {"padding", 0.07}}),
                         A({node(UIT_R, vl::T({{"align", "cm"}, {"r", 0.1}, {"emboss", 0.05}, {"colour", col("BLACK")}, {"padding", 0.1}}), inner)}))
                        .table());
}

// G.UIDEF.deck_preview(): the counts of the cards left in the deck, by suit and rank
TableRef deck_preview() {
    if (uiv("deck_peek") >= 2) return deck_preview_variant();  // (Vitalatro: the layout variants)
    const double minh = 0.35, minw = 0.5;
    std::map<std::string, int> suit_counts, mod_suit_counts;
    std::map<std::string, std::map<int, int>> SUITS;
    std::map<int, int> rank_counts;
    int wheel = 0;
    bool has_stones = false;
    int stones = 0;
    for (Card *v : sorted_playing_cards()) {
        if (v->ability->get(K("effect")).equals("Stone Card")) has_stones = true;
        if (!((v->area && v->area == G.deck.get()) || v->ability->get(K("wheel_flipped")).truthy())) continue;
        if (v->ability->get(K("wheel_flipped")).truthy()) wheel++;
        if (v->ability->get(K("effect")).equals("Stone Card")) {
            stones++;
            continue;
        }
        const std::string suit = fld(Value(v->base), "suit").to_string();
        for (const char *s : suit_map) {
            if (suit == s) suit_counts[s]++;
            if (v->is_suit(Value(s))) mod_suit_counts[s]++;
        }
        const int id = (int)fld(Value(v->base), "id").num();
        if (id >= 1 && id <= 14) SUITS[suit][id]++;
        rank_counts[id]++;
    }
    const bool flipped = wheel > 0;
    const Value flip_col = flipped ? Value(mix_colours(col("FILTER"), col("WHITE"), 0.7f)) : col("WHITE");
    TableRef suit_labels = new_table();
    TableRef stone_nodes = new_table();
    if (has_stones) {
        stone_nodes->push(node(UIT_T, vl::T({{"text", str(localize("ph_deck_preview_stones").to_string() + ": ")}, {"colour", col("WHITE")}, {"scale", 0.25}, {"shadow", true}})));
        stone_nodes->push(node(UIT_T, vl::T({{"text", str(std::to_string(stones))}, {"colour", stones > 0 ? col("WHITE") : ui_col("TRANSPARENT_LIGHT")}, {"scale", 0.4},
                                             {"shadow", true}})));
    }
    suit_labels->push(node(UIT_R, vl::T({{"align", "cm"}, {"r", 0.1}, {"padding", 0.04}, {"minw", minw}, {"minh", 2 * minh + 0.25}}), stone_nodes));

    TableRef deck_tables = new_table();
    const char *rank_names[] = {"A", "K", "Q", "J", "10", "9", "8", "7", "6", "5", "4", "3", "2"};
    const Value bg = col("JOKER_GREY");
    TableRef row = new_table();
    for (int k = 1; k <= 13; k++) {
        const std::string v = rank_names[k - 1];
        Value rank_col = (v == "K" || v == "Q" || v == "J") ? col("WHITE") : bg;
        rank_col = Value(mix_colours(rank_col, bg, 0.8f));
        row->push(node(UIT_C, vl::T({{"align", "cm"}}),
                       A({node(UIT_C, vl::T({{"align", "cm"}, {"r", 0.1}, {"minw", minw}, {"minh", minh}, {"colour", rank_col}, {"emboss", 0.04}, {"padding", 0.03}}),
                               A({node(UIT_R, vl::T({{"align", "cm"}}),
                                       A({node(UIT_T, vl::T({{"text", str(v)}, {"colour", col("BLACK")}, {"lang", en()}, {"scale", 1.6 * 0.3}}))})),
                                  node(UIT_R, vl::T({{"align", "cm"}, {"minw", minw + 0.04}, {"minh", minh}, {"colour", col("L_BLACK")}, {"r", 0.1}}),
                                       A({node(UIT_T, vl::T({{"text", str(std::to_string(rank_counts[15 - k]))}, {"lang", en()}, {"colour", flip_col}, {"scale", 0.3},
                                                             {"shadow", true}}))}))}))})));
    }
    deck_tables->push(node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.04}}), row));
    for (const char *s : suit_map) {
        row = new_table();
        const Value sbg = Value(mix_colours(col("SUITS").get(Value(s)), col("L_BLACK"), 0.7f));
        for (int i = 14; i >= 2; i--) {
            const int n = SUITS[s][i];
            row->push(node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.05}, {"minw", minw + 0.098}, {"minh", minh}}),
                           A({node(UIT_T, vl::T({{"text", str(std::to_string(n))}, {"colour", n > 0 ? flip_col : ui_col("TRANSPARENT_LIGHT")}, {"scale", n > 0 ? 0.3 : 0.25},
                                                 {"shadow", true}, {"lang", en()}}))})));
        }
        deck_tables->push(node(UIT_R, vl::T({{"align", "cm"}, {"r", 0.1}, {"padding", 0.04}, {"minh", 0.4}, {"colour", sbg}}), row));
    }
    bool mod_diff = false;
    for (const char *s : suit_map) {
        const std::string sv(s);
        const int x = sv == "Spades" ? 3 : sv == "Hearts" ? 0 : sv == "Clubs" ? 2 : 1;
        SpritePos p;
        p.x = (float)x;
        p.y = 1;
        auto *ts = new Sprite(0, 0, 0.3f, 0.3f, &G.ASSET_ATLAS[ui_atlas()], p);
        ts->states.drag.can = false;
        ts->states.hover.can = false;
        ts->states.collide.can = false;
        if (mod_suit_counts[s] != suit_counts[s]) mod_diff = true;
        TableRef cnt = A({node(UIT_T, vl::T({{"text", str(std::to_string(suit_counts[s]))}, {"colour", flip_col}, {"scale", 0.3}, {"shadow", true}, {"lang", en()}}))});
        if (mod_suit_counts[s] != suit_counts[s])
            cnt->push(node(UIT_T, vl::T({{"text", str(" (" + std::to_string(mod_suit_counts[s]) + ")")}, {"colour", Value(mix_colours(col("BLUE"), col("WHITE"), 0.7f))},
                                         {"scale", 0.28}, {"shadow", true}, {"lang", en()}})));
        suit_labels->push(node(UIT_R, vl::T({{"align", "cm"}, {"r", 0.1}, {"padding", 0.03}, {"colour", col("JOKER_GREY")}}),
                               A({node(UIT_C, vl::T({{"align", "cm"}, {"minw", minw}, {"minh", minh}}), A({node(UIT_O, vl::T({{"can_collide", false}, {"object", obj(ts)}}))})),
                                  node(UIT_C, vl::T({{"align", "cm"}, {"minw", minw * 2.4}, {"minh", minh}, {"colour", col("L_BLACK")}, {"r", 0.1}}), cnt)})));
    }
    TableRef inner = A({node(UIT_R, vl::T({{"align", "cm"}}),
                             A({node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.04}}), suit_labels), node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.02}}), deck_tables)}))});
    if (mod_diff)
        inner->push(node(UIT_R, vl::T({{"align", "cm"}}),
                         A({node(UIT_C, vl::T({{"padding", 0.3}, {"r", 0.1}, {"colour", Value(mix_colours(col("BLUE"), col("WHITE"), 0.7f))}}), new_table()),
                            node(UIT_T, vl::T({{"text", str(" " + localize("ph_deck_preview_effective").to_string())}, {"colour", col("WHITE")}, {"scale", 0.3}}))})));
    if (flipped)
        inner->push(node(UIT_R, vl::T({{"align", "cm"}}),
                         A({node(UIT_C, vl::T({{"padding", 0.3}, {"r", 0.1}, {"colour", flip_col}}), new_table()),
                            node(UIT_T, vl::T({{"text", str(" " + localize(vl::T({{"type", "variable"}, {"key", wheel > 1 ? "deck_preview_wheel_plural" : "deck_preview_wheel_singular"},
                                                                                   {"vars", Value(A({Value((double)wheel)}))}}))
                                                                      .to_string())},
                                                 {"colour", col("WHITE")},
                                                 {"scale", 0.3}}))})));
    return TableRef(node(UIT_ROOT, vl::T({{"align", "cm"}, {"colour", col("JOKER_GREY")}, {"r", 0.1}, {"emboss", 0.05}, {"padding", 0.07}}),
                         A({node(UIT_R, vl::T({{"align", "cm"}, {"r", 0.1}, {"emboss", 0.05}, {"colour", col("BLACK")}, {"padding", 0.1}}), inner)}))
                        .table());
}

// create_UIBox_hand_tip(handname): the hand's example cards
Value create_UIBox_hand_tip(const Value &handname) {
    const Value ex = fld(gv("hands").get(handname), "example");
    if (!ex.truthy()) return node(UIT_R, vl::T({{"align", "cm"}}), new_table());
    auto *area = new CardArea(2, 2, 3.5f * G.CARD_W, 0.75f * G.CARD_H, vl::T({{"card_limit", 5}, {"type", "title"}, {"highlight_limit", 0}}));
    Table *e = ex.table();
    for (int k = 1; k <= e->len(); k++) {
        const Value v = e->get(k);
        Card *card = new Card(0, 0, 0.5f * G.CARD_W, 0.5f * G.CARD_H, G.P_CARDS->get(v.get(1)), G.P_CENTERS->get(K("c_base")));
        if (v.get(2).truthy()) {
            float r = 0.2f;
            card->juice_up_card(0.3f, &r);
        }
        if (k == 1) play_sound("paper1", (float)(0.95 + lua_math.random() * 0.1), 0.3f);
        static const EventTimer real = EventTimer::REAL;
        ease_value(ValueRef::of(&card->T->scale, card), v.get(2).truthy() ? 0.25 : -0.15, false, &real, 0.2);
        area->emplace(card);
    }
    return node(UIT_R, vl::T({{"align", "cm"}, {"colour", col("WHITE")}, {"r", 0.1}}),
                A({node(UIT_C, vl::T({{"align", "cm"}}), A({node(UIT_O, vl::T({{"object", obj(area)}}))}))}));
}

// create_UIBox_current_hand_row(handname, simple)
Value create_UIBox_current_hand_row(const char *handname, bool simple) {
    const Value h = gv("hands").get(Value(handname));
    if (!fld(h, "visible").truthy()) return Value();
    const Value tip = Value(vl::T({{"text", localize(handname, "poker_hand_descriptions")},
                                   {"filler", Value(vl::T({{"func", obj(func([](const Value &a) { return create_UIBox_hand_tip(a); }))}, {"args", Value(handname)}}))}}));
    if (simple)
        return node(UIT_R,
                    vl::T({{"align", "cm"}, {"padding", 0.05}, {"r", 0.1}, {"colour", Value(darken(col("JOKER_GREY"), 0.1f))}, {"force_focus", true}, {"emboss", 0.05}, {"hover", true},
                           {"on_demand_tooltip", tip}, {"focus_args", Value(vl::T({{"snap_to", std::string(handname) == "Straight Flush"}}))}}),
                    A({node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0}, {"minw", 5}}),
                            A({node(UIT_T, vl::T({{"text", localize(handname, "poker_hands")}, {"scale", 0.5}, {"colour", ui_col("TEXT_LIGHT")}, {"shadow", true}}))}))}));
    const int level = (int)fld(h, "level").num();
    auto num_txt = [&](const char *k, const Value &colour, bool shadow, double scale) {
        TableRef c = vl::T({{"text", fld(h, k)}, {"scale", scale}, {"lang", en()}, {"colour", colour}});
        if (shadow) c->set("shadow", true);
        return node(UIT_T, c);
    };
    return node(UIT_R,
                vl::T({{"align", "cm"}, {"padding", 0.05}, {"r", 0.1}, {"colour", Value(darken(col("JOKER_GREY"), 0.1f))}, {"emboss", 0.05}, {"hover", true}, {"force_focus", true},
                       {"on_demand_tooltip", tip}}),
                A({node(UIT_C, vl::T({{"align", "cl"}, {"padding", 0}, {"minw", 5}}),
                        A({node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.01}, {"r", 0.1}, {"colour", col("HAND_LEVELS").get(std::min(7, level))}, {"minw", 1.5},
                                              {"outline", 0.8}, {"outline_colour", col("WHITE")}}),
                                A({node(UIT_T, vl::T({{"text", str(localize("k_level_prefix").to_string() + number_format(fld(h, "level")))}, {"scale", 0.5},
                                                      {"colour", ui_col("TEXT_DARK")}}))})),
                           node(UIT_C, vl::T({{"align", "cm"}, {"minw", 4.5}, {"maxw", 4.5}}),
                                A({node(UIT_T, vl::T({{"text", str(" " + localize(handname, "poker_hands").to_string())}, {"scale", 0.45}, {"colour", ui_col("TEXT_LIGHT")},
                                                      {"shadow", true}}))}))})),
                   node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.05}, {"colour", col("BLACK")}, {"r", 0.1}}),
                        A({node(UIT_C, vl::T({{"align", "cr"}, {"padding", 0.01}, {"r", 0.1}, {"colour", col("CHIPS")}, {"minw", 1.1}}),
                                A({num_txt("chips", ui_col("TEXT_LIGHT"), false, 0.45), node(UIT_B, vl::T({{"w", 0.08}, {"h", 0.01}}))})),
                           node(UIT_T, vl::T({{"text", "X"}, {"scale", 0.45}, {"lang", en()}, {"colour", col("MULT")}})),
                           node(UIT_C, vl::T({{"align", "cl"}, {"padding", 0.01}, {"r", 0.1}, {"colour", col("MULT")}, {"minw", 1.1}}),
                                A({node(UIT_B, vl::T({{"w", 0.08}, {"h", 0.01}})), num_txt("mult", ui_col("TEXT_LIGHT"), false, 0.45)}))})),
                   node(UIT_C, vl::T({{"align", "cm"}}), A({node(UIT_T, vl::T({{"text", "  #"}, {"scale", 0.45}, {"colour", ui_col("TEXT_LIGHT")}, {"shadow", true}}))})),
                   node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.05}, {"colour", col("L_BLACK")}, {"r", 0.1}, {"minw", 0.9}}),
                        A({num_txt("played", col("FILTER"), true, 0.45)}))}));
}

// create_UIBox_current_hands(simple)
TableRef create_UIBox_current_hands(bool simple) {
    TableRef hands = new_table();
    for (const char *h : {"Flush Five", "Flush House", "Five of a Kind", "Straight Flush", "Four of a Kind", "Full House", "Flush", "Straight", "Three of a Kind",
                          "Two Pair", "Pair", "High Card"}) {
        Value r = create_UIBox_current_hand_row(h, simple);
        if (r.truthy()) hands->push(r);
    }
    return TableRef(node(UIT_ROOT, vl::T({{"align", "cm"}, {"minw", 3}, {"padding", 0.1}, {"r", 0.1}, {"colour", col("CLEAR")}}),
                         A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.04}}), hands)}))
                        .table());
}

// G.UIDEF.current_blinds()
TableRef current_blinds() {
    TableRef cols = new_table();
    const Value bs = fld(gv("round_resets"), "blind_states");
    for (const char *t : {"Small", "Big", "Boss"})
        if (!bs.get(Value(t)).equals("Hide"))
            cols->push(node(UIT_C, vl::T({{"align", "tm"}, {"padding", 0.1}, {"outline", 2}, {"r", 0.1}, {"line_emboss", 0.2}, {"outline_colour", col("BLACK")}}),
                            A({Value(create_UIBox_blind_choice(t, true))})));
    return TableRef(node(UIT_ROOT, vl::T({{"align", "cm"}, {"colour", col("CLEAR")}, {"padding", 0.2}}), cols).table());
}

// G.UIDEF.current_stake()
// (Vitalatro: f, the current stake's sprite, name and description that much larger; 1 the original)
TableRef current_stake(double f = 1) {
    const int stake = (int)gv("stake").num();
    auto desc_rows = [](int s) {
        const Value sc = G.P_CENTER_POOLS->get(K("Stake")).get(s);
        TableRef d = new_table();
        localize(vl::T({{"type", "descriptions"}, {"key", fld(sc, "key")}, {"set", fld(sc, "set")}, {"nodes", Value(d)}}));
        TableRef full = new_table();
        for (int k = 1; k <= d->len(); k++) full->push(node(UIT_R, vl::T({{"align", "cm"}}), TableRef(d->get(k).table())));
        if (full->len() > 0) full->set(full->len(), Value());  // (_full_desc[#_full_desc] = nil: the last line goes)
        return full;
    };
    Value other_col;
    if (stake > 2) {
        TableRef rows = A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}}),
                                A({node(UIT_T, vl::T({{"text", localize("k_also_applied")}, {"scale", 0.4}, {"colour", col("WHITE")}}))}))});
        for (int i = stake - 1; i >= 2; i--)
            rows->push(node(UIT_R, vl::T({{"align", "cm"}}),
                            A({node(UIT_C, vl::T({{"align", "cm"}}),
                                    A({node(UIT_C, vl::T({{"align", "cm"}, {"colour", get_stake_col(i)}, {"r", 0.1}, {"minh", 0.35}, {"minw", 0.35}, {"emboss", 0.05}}), new_table()),
                                       node(UIT_B, vl::T({{"w", 0.1}, {"h", 0.1}}))})),
                               node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.03}, {"colour", col("WHITE")}, {"r", 0.1}, {"minh", 0.7}, {"minw", 4.8}}), desc_rows(i))})));
        other_col = node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}, {"r", 0.1}, {"colour", col("L_BLACK")}}), rows);
    }
    Sprite *stake_sprite = get_stake_sprite(stake, 0.8f * (float)f);
    const Value sc = G.P_CENTER_POOLS->get(K("Stake")).get(stake);
    Value current = node(
        UIT_R, vl::T({{"align", "cm"}}),
        A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.1}, {"minw", 4}}),
                A({node(UIT_O, vl::T({{"colour", col("BLUE")}, {"object", obj(stake_sprite)}, {"hover", true}, {"can_collide", false}})),
                   node(UIT_T, vl::T({{"text", localize(vl::T({{"type", "name_text"}, {"key", fld(sc, "key")}, {"set", "Stake"}}))}, {"scale", 0.45}, {"colour", col("WHITE")}}))})),
           node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}, {"colour", get_stake_col(stake)}, {"r", 0.05}}),
                A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}, {"colour", col("WHITE")}, {"r", 0.05}}),
                        A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.03}, {"minh", 0.7}, {"minw", 3.8}}), desc_rows(stake))}))}))}));
    if (f != 1) scale_tree(current, f);
    return TableRef(node(UIT_ROOT, vl::T({{"align", "cm"}, {"colour", col("BLACK")}, {"r", 0.1}, {"padding", 0.1}}), A({current, other_col})).table());
}

// G.UIDEF.used_vouchers()
TableRef used_vouchers() {
    bool silent = false;
    Table *pool = G.P_CENTER_POOLS->get(K("Voucher")).table();
    const Value used = gv("used_vouchers");
    std::vector<std::vector<Value>> keys_used((pool->len() + 1) / 2 + 1);
    for (int k = 1; k <= pool->len(); k++) {
        const Value v = pool->get(k);
        const int key = 1 + (int)std::floor((k - 0.1) / 2);
        if (used.get(fld(v, "key")).truthy()) keys_used[key].push_back(v);
    }
    int area_count = 0;
    for (auto &v : keys_used)
        if (!v.empty()) area_count++;
    TableRef rows = new_table(), tables = new_table();
    int areas = 0;
    for (auto &v : keys_used) {
        if (v.empty()) continue;
        if (areas == 5 || areas == 10) {
            rows->push(node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0}, {"no_fill", true}}), tables));
            tables = new_table();
        }
        auto *area = new CardArea(G.ROOM->T->x + 0.2f * G.ROOM->T->w / 2, G.ROOM->T->h, (v.size() == 1 ? 1.0f : 1.33f) * G.CARD_W,
                                  (area_count >= 10 ? 0.75f : 1.07f) * G.CARD_H, vl::T({{"card_limit", 2}, {"type", "voucher"}, {"highlight_limit", 0}}));
        areas++;
        for (const Value &vv : v) {
            Card *card = new Card(area->T->x + area->T->w / 2, area->T->y, G.CARD_W, G.CARD_H, Value(), G.P_CENTERS->get(fld(vv, "key")),
                                  vl::T({{"bypass_discovery_center", true}, {"bypass_discovery_ui", true}, {"bypass_lock", true}}));
            card->ability->set("order", fld(vv, "order"));
            card->start_materialize(nullptr, silent);
            silent = true;
            area->emplace(card);
        }
        tables->push(node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0}, {"no_fill", true}}), A({node(UIT_O, vl::T({{"object", obj(area)}}))})));
    }
    rows->push(node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0}, {"no_fill", true}}), tables));
    if (!silent)
        return TableRef(node(UIT_ROOT, vl::T({{"align", "cm"}, {"colour", col("CLEAR")}}),
                             A({node(UIT_O, vl::T({{"object", obj(new DynaText(vl::T({{"string", Value(A({localize("ph_no_vouchers")}))}, {"colours", Value(A({ui_col("TEXT_LIGHT")}))},
                                                                                       {"bump", true}, {"scale", 0.6}})))}}))}))
                            .table());
    return TableRef(node(UIT_ROOT, vl::T({{"align", "cm"}, {"colour", col("CLEAR")}}),
                         A({node(UIT_R, vl::T({{"align", "cm"}}),
                                 A({node(UIT_O, vl::T({{"object", obj(new DynaText(vl::T({{"string", Value(A({localize("ph_vouchers_redeemed")}))},
                                                                                           {"colours", Value(A({ui_col("TEXT_LIGHT")}))}, {"bump", true}, {"scale", 0.6}})))}}))})),
                            node(UIT_R, vl::T({{"align", "cm"}, {"minh", 0.5}}), new_table()),
                            node(UIT_R, vl::T({{"align", "cm"}, {"colour", col("BLACK")}, {"r", 1}, {"padding", 0.15}, {"emboss", 0.05}}),
                                 A({node(UIT_R, vl::T({{"align", "cm"}}), rows)}))}))
                        .table());
}

// ---------------------------------------------------------------- Vitalatro layout variants: run info tabs
namespace {
const char *kHandOrder[] = {"Flush Five", "Flush House", "Five of a Kind", "Straight Flush", "Four of a Kind", "Full House", "Flush", "Straight", "Three of a Kind",
                            "Two Pair", "Pair", "High Card"};
std::vector<const char *> visible_hands() {
    std::vector<const char *> r;
    for (const char *h : kHandOrder)
        if (fld(gv("hands").get(Value(h)), "visible").truthy()) r.push_back(h);
    return r;
}
Value hand_tip_of(const char *handname) {
    return Value(vl::T({{"text", localize(handname, "poker_hand_descriptions")},
                        {"filler", Value(vl::T({{"func", obj(func([](const Value &a) { return create_UIBox_hand_tip(a); }))}, {"args", Value(handname)}}))}}));
}
// the level box, the chips X mult boxes and the played count of a hand, at text scale s
Value level_box(const Value &h, double s) {
    const int level = (int)fld(h, "level").num();
    return node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.03}, {"r", 0.1}, {"colour", col("HAND_LEVELS").get(std::min(7, level))}, {"minw", 3 * s},
                              {"outline", 0.8}, {"outline_colour", col("WHITE")}}),
                A({node(UIT_T, vl::T({{"text", str(localize("k_level_prefix").to_string() + number_format(fld(h, "level")))}, {"scale", s}, {"colour", ui_col("TEXT_DARK")}}))}));
}
Value chips_mult_box(const Value &h, double s) {
    auto num = [&](const char *k) { return node(UIT_T, vl::T({{"text", fld(h, k)}, {"scale", s}, {"lang", en()}, {"colour", ui_col("TEXT_LIGHT")}})); };
    return node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.05}, {"colour", col("BLACK")}, {"r", 0.1}}),
                A({node(UIT_C, vl::T({{"align", "cr"}, {"padding", 0.02}, {"r", 0.1}, {"colour", col("CHIPS")}, {"minw", 2.6 * s}}), A({num("chips"), node(UIT_B, vl::T({{"w", 0.08}, {"h", 0.01}}))})),
                   node(UIT_T, vl::T({{"text", "X"}, {"scale", s}, {"lang", en()}, {"colour", col("MULT")}})),
                   node(UIT_C, vl::T({{"align", "cl"}, {"padding", 0.02}, {"r", 0.1}, {"colour", col("MULT")}, {"minw", 2.6 * s}}), A({node(UIT_B, vl::T({{"w", 0.08}, {"h", 0.01}})), num("mult")}))}));
}
Value played_box(const Value &h, double s) {
    return node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.05}, {"colour", col("L_BLACK")}, {"r", 0.1}, {"minw", 2.2 * s}}),
                A({node(UIT_T, vl::T({{"text", str("# " + fld(h, "played").to_string())}, {"scale", s}, {"lang", en()}, {"colour", col("FILTER")}, {"shadow", true}}))}));
}
// C: a hand as a two-line tile (its name, then level / chips X mult / played)
Value hand_tile(const char *hn) {
    const Value h = gv("hands").get(Value(hn));
    return node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.08}, {"r", 0.1}, {"colour", Value(darken(col("JOKER_GREY"), 0.1f))}, {"emboss", 0.05}, {"hover", true},
                              {"force_focus", true}, {"on_demand_tooltip", hand_tip_of(hn)}, {"minw", 6.6}}),
                A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.04}, {"minw", 6.4}, {"maxw", 6.4}}), A({text_node(localize(hn, "poker_hands"), 0.62, ui_col("TEXT_LIGHT"))})),
                   node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.04}}),
                        A({level_box(h, 0.48), node(UIT_B, vl::T({{"w", 0.12}, {"h", 0.1}})), chips_mult_box(h, 0.48), node(UIT_B, vl::T({{"w", 0.12}, {"h", 0.1}})),
                           played_box(h, 0.48)}))}));
}
// D: the selected hand, big: name, level, chips X mult, times played, description and example
TableRef hand_detail(const char *hn) {
    const Value h = gv("hands").get(Value(hn));
    TableRef desc = new_table();
    const Value d = localize(hn, "poker_hand_descriptions");
    if (Table *dt = d.table())
        for (int k = 1; k <= dt->len(); k++) desc->push(node(UIT_R, vl::T({{"align", "cm"}}), A({text_node(dt->get(k), 0.42, col("WHITE"))})));
    return TableRef(node(UIT_ROOT, vl::T({{"align", "cm"}, {"colour", col("BLACK")}, {"r", 0.1}, {"padding", 0.15}, {"minw", 8.8}, {"minh", 6.9}, {"emboss", 0.05}}),
                         A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}, {"maxw", 8.4}}), A({text_node(localize(hn, "poker_hands"), 0.85, col("WHITE"))})),
                            node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.08}}), A({level_box(h, 0.6), node(UIT_B, vl::T({{"w", 0.3}, {"h", 0.1}})), played_box(h, 0.6)})),
                            node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.08}}), A({chips_mult_box(h, 0.75)})),
                            node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.08}, {"maxw", 8.4}}), desc),
                            node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}}), A({create_UIBox_hand_tip(Value(hn))}))}))
                        .table());
}

TableRef hands_tab() {
    const int v = uiv("run_info_hands");
    if (v == 0) return create_UIBox_current_hands(false);
    const std::vector<const char *> hs = visible_hands();
    if (v == 1) {
        // A (A and B fused): every hand on one page, as A, the rows as large as B's while they fit
        const double f = hs.size() <= 9 ? 1.3 : 1.3 * 9 / hs.size();
        TableRef rows = new_table();
        for (const char *h : hs) {
            Value r = create_UIBox_current_hand_row(h, false);
            scale_tree(r, f);
            rows->push(r);
        }
        return TableRef(node(UIT_ROOT, vl::T({{"align", "cm"}, {"colour", col("CLEAR")}, {"padding", 0.05}}),
                             A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.04}}), rows)}))
                            .table());
    }
    if (v == 4) {
        TableRef list = new_table();
        for (int i = 0; i < (int)hs.size(); i++)
            list->push(vl_list_item("hands", i + 1, A({text_node(localize(hs[i], "poker_hands"), 0.48, ui_col("TEXT_LIGHT"))}), 4.4, 0.58,
                                    Value(darken(col("JOKER_GREY"), 0.1f)), i == 0));
        return root_of(A({node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.05}}), list), node(UIT_C, vl::T({{"align", "cm"}, {"minw", 0.15}}), new_table()),
                          node(UIT_C, vl::T({{"align", "cm"}}), A({vl_detail_slot("hands", [hs](int i) { return hand_detail(hs[i - 1]); }, 1)}))}),
                       0.1);
    }
    const int per = 6, pages = std::max(1, (int)std::ceil(hs.size() / (double)per));
    auto page = [hs, v, per](int p) {
        TableRef rows = new_table();
        for (int i = (p - 1) * per; i < std::min((int)hs.size(), p * per); i++) {
            if (v == 2) {
                Value r = create_UIBox_current_hand_row(hs[i], false);
                scale_tree(r, 1.3);
                rows->push(r);
            } else if ((i - (p - 1) * per) % 2 == 0) {
                TableRef pair = A({hand_tile(hs[i])});
                if (i + 1 < std::min((int)hs.size(), p * per)) pair->push(hand_tile(hs[i + 1]));
                rows->push(node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.1}}), pair));
            }
        }
        return TableRef(node(UIT_ROOT, vl::T({{"align", "tm"}, {"colour", col("CLEAR")}, {"padding", 0.05}, {"minh", v == 2 ? 5.0 : 5.2}}),
                             A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.06}}), rows)}))
                            .table());
    };
    return root_of(A({vl_pager("vl_hands", pages, page, 4, 0.85)}));
}

// the parts of a blind's run info column (create_UIBox_blind_choice), scaled by f
struct BlindParts {
    Value top, name, desc, score, extras;
};
BlindParts blind_parts(const char *type, double f) {
    TableRef t = create_UIBox_blind_choice(type, true);
    BlindParts p;
    p.top = node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.1}}), A({find_id(Value(t), "select_blind_button")}));
    p.name = find_id(Value(t), "blind_name");
    const Value bd = find_id(Value(t), "blind_desc");
    p.desc = bd.get(K("nodes")).get(1);
    p.score = bd.get(K("nodes")).get(2);
    p.extras = find_id(Value(t), "blind_extras");
    for (Value *v : {&p.top, &p.name, &p.desc, &p.score, &p.extras}) scale_tree(*v, f);
    return p;
}
Value blind_frame(const TableRef &nodes) {
    return node(UIT_R, vl::T({{"align", "cm"}, {"colour", Value(mix_colours(col("BLACK"), col("L_BLACK"), 0.5f))}, {"r", 0.1}, {"outline", 1}, {"outline_colour", col("L_BLACK")},
                              {"padding", 0.1}}),
                nodes);
}
Value cm_col(const TableRef &nodes, double padding = 0.05) { return node(UIT_C, vl::T({{"align", "cm"}, {"padding", padding}}), nodes); }
// B: a blind as a row (state + name | chip + text | score | tag)
Value blind_row(const char *type, double f) {
    BlindParts p = blind_parts(type, f);
    return blind_frame(A({cm_col(A({p.top, p.name})), cm_col(A({p.desc})), cm_col(A({p.score})), cm_col(A({p.extras}))}));
}
// C / D: a blind as a 2 x 2 grid (state + name | chip + text, score | tag)
Value blind_grid(const char *type, double f) {
    BlindParts p = blind_parts(type, f);
    return blind_frame(A({node(UIT_R, vl::T({{"align", "cm"}}), A({cm_col(A({p.top, p.name})), cm_col(A({p.desc}))})),
                          node(UIT_R, vl::T({{"align", "cm"}}), A({cm_col(A({p.score})), cm_col(A({p.extras}))}))}));
}
std::vector<const char *> visible_blinds() {
    std::vector<const char *> r;
    const Value bs = fld(gv("round_resets"), "blind_states");
    for (const char *t : {"Small", "Big", "Boss"})
        if (!bs.get(Value(t)).equals("Hide")) r.push_back(t);
    return r;
}
Value blind_name_of(const char *type) {
    const Value key = fld(gv("round_resets"), "blind_choices").get(Value(type));
    return localize(vl::T({{"type", "name_text"}, {"key", fld(G.P_BLINDS->get(key), "key")}, {"set", "Blind"}}));
}
int current_blind_index(const std::vector<const char *> &bs) {
    const Value states = fld(gv("round_resets"), "blind_states");
    for (int i = 0; i < (int)bs.size(); i++)
        if (states.get(Value(bs[i])).equals("Current") || states.get(Value(bs[i])).equals("Select")) return i + 1;
    return 1;
}

TableRef blinds_tab() {
    const int v = uiv("run_info_blinds");
    if (v <= 1) return current_blinds();
    const std::vector<const char *> bs = visible_blinds();
    if (v == 2) {
        TableRef rows = new_table();
        for (const char *t : bs) rows->push(blind_row(t, 1.22));
        return root_of(A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.08}}), rows)}));
    }
    const int cur = current_blind_index(bs);
    if (v == 3) {
        TableRef tabs = new_table();
        for (int i = 0; i < (int)bs.size(); i++) {
            const char *t = bs[i];
            TableRef tab = vl::T({{"label", blind_name_of(t)},
                                  {"tab_definition_function", obj(func([t](const Value &) { return Value(root_of(A({blind_grid(t, 1.55)}))); }))}});
            if (i + 1 == cur) tab->set("chosen", true);
            tabs->push(Value(tab));
        }
        return root_of(A({Value(create_tabs(vl::T({{"tabs", Value(tabs)}, {"no_shoulders", true}, {"text_scale", 0.45}, {"scale", 1.1}, {"padding", 0.05}})))}));
    }
    TableRef list = new_table();
    const Value states = fld(gv("round_resets"), "blind_states");
    for (int i = 0; i < (int)bs.size(); i++) {
        const Value st = states.get(Value(bs[i]));
        list->push(vl_list_item("blinds", i + 1,
                                A({node(UIT_R, vl::T({{"align", "cm"}, {"maxw", 3.4}}), A({text_node(blind_name_of(bs[i]), 0.45, ui_col("TEXT_LIGHT"))})),
                                   node(UIT_R, vl::T({{"align", "cm"}}),
                                        A({text_node(localize(st.equals("Select") ? std::string("Current") : st.to_string(), "blind_states"), 0.35, ui_col("TEXT_LIGHT"))}))}),
                                3.6, 1.1, Value(get_blind_main_colour(Value(bs[i]))), i + 1 == cur));
    }
    return root_of(A({node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.12}}), list), node(UIT_C, vl::T({{"align", "cm"}, {"minw", 0.15}}), new_table()),
                      node(UIT_C, vl::T({{"align", "cm"}}), A({vl_detail_slot("blinds", [bs](int i) { return root_of(A({blind_grid(bs[i - 1], 1.45)})); }, cur)}))}),
                   0.1);
}

// the redeemed vouchers (in pool order) and a card of one
std::vector<Value> redeemed_vouchers() {
    std::vector<Value> r;
    Table *pool = G.P_CENTER_POOLS->get(K("Voucher")).table();
    for (int k = 1; k <= pool->len(); k++)
        if (gv("used_vouchers").get(fld(pool->get(k), "key")).truthy()) r.push_back(pool->get(k));
    return r;
}
Card *voucher_card(const Value &vv, float s) {
    Card *card = new Card(0, 0, G.CARD_W * s, G.CARD_H * s, Value(), G.P_CENTERS->get(fld(vv, "key")),
                          vl::T({{"bypass_discovery_center", true}, {"bypass_discovery_ui", true}, {"bypass_lock", true}}));
    card->ability->set("order", fld(vv, "order"));
    return card;
}
Value card_slot(const std::vector<Value> &vs, float s) {
    auto *area = new CardArea(0, 0, (vs.size() == 1 ? 1.0f : 1.33f) * G.CARD_W * s, 1.07f * G.CARD_H * s,
                              vl::T({{"card_limit", 2}, {"type", "voucher"}, {"highlight_limit", 0}, {"card_w", G.CARD_W * s}}));
    for (const Value &v : vs) area->emplace(voucher_card(v, s));
    return node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0}, {"no_fill", true}}), A({node(UIT_O, vl::T({{"object", obj(area)}}))}));
}
// a card's description box (its hover popup), texts scaled by f
Value card_desc_box(const Value &vv, double f) {
    Card *c = voucher_card(vv, 1);
    c->ability_UIBox_table = c->generate_UIBox_ability_table();
    TableRef pop = card_h_popup(c);
    c->remove();
    if (!pop) return Value();
    scale_tree(Value(pop), f);
    return node(UIT_O, vl::T({{"object", obj(new UIBox(pop, vl::T({{"offset", Value(vl::T({{"x", 0}, {"y", 0}}))}})))}}));
}
Value voucher_title(double s) {
    return node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}}),
                A({node(UIT_O, vl::T({{"object", obj(new DynaText(vl::T({{"string", Value(A({localize("ph_vouchers_redeemed")}))}, {"colours", Value(A({ui_col("TEXT_LIGHT")}))},
                                                                         {"bump", true}, {"scale", s}})))}}))}));
}

TableRef vouchers_tab() {
    const int v = uiv("run_info_vouchers");
    if (v <= 1) return used_vouchers();
    const std::vector<Value> vs = redeemed_vouchers();
    if (vs.empty()) return used_vouchers();
    if (v == 4) {
        TableRef list = new_table();
        for (int i = 0; i < (int)vs.size(); i++)
            list->push(vl_list_item("vouchers", i + 1,
                                    A({text_node(localize(vl::T({{"type", "name_text"}, {"key", fld(vs[i], "key")}, {"set", "Voucher"}})), 0.4, ui_col("TEXT_LIGHT"))}), 4.2,
                                    0.5, Value(), i == 0));
        auto detail = [vs](int i) {
            return root_of(A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.1}}), A({card_slot({vs[i - 1]}, 1.3f)})),
                              node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}}), A({card_desc_box(vs[i - 1], 1.45)}))}),
                           0.15, col("BLACK"));
        };
        // (long lists: two columns of entries)
        Value lists;
        if (vs.size() > 9) {
            TableRef a = new_table(), b = new_table();
            for (int i = 1; i <= list->len(); i++) (i <= (list->len() + 1) / 2 ? a : b)->push(list->get(i));
            lists = node(UIT_C, vl::T({{"align", "tm"}}), A({node(UIT_R, vl::T({{"align", "tm"}}), A({cm_col(a, 0.06), cm_col(b, 0.06)}))}));
        } else {
            lists = node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.06}}), list);
        }
        return root_of(A({lists, node(UIT_C, vl::T({{"align", "cm"}, {"minw", 0.15}}), new_table()),
                          node(UIT_C, vl::T({{"align", "cm"}, {"minw", 6}, {"minh", 7}}), A({vl_detail_slot("vouchers", detail, 1)}))}),
                       0.1);
    }
    // B: 4 cards a row, 2 rows a page, larger; C: 3 a page, each with its description
    const int per = v == 2 ? 8 : 3, pages = std::max(1, (int)std::ceil(vs.size() / (double)per));
    auto page = [vs, v, per](int p) {
        TableRef rows = new_table(), row = new_table();
        for (int i = (p - 1) * per; i < std::min((int)vs.size(), p * per); i++) {
            if (v == 2) {
                row->push(card_slot({vs[i]}, 1.25f));
                if (row->len() == 4) {
                    rows->push(node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}, {"no_fill", true}}), row));
                    row = new_table();
                }
            } else {
                row->push(node(UIT_C, vl::T({{"align", "tm"}, {"padding", 0.1}, {"minw", 4.4}}),
                               A({node(UIT_R, vl::T({{"align", "cm"}}), A({card_slot({vs[i]}, 1.0f)})),
                                  node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}}), A({card_desc_box(vs[i], 1.25)}))})));
            }
        }
        if (row->len() > 0) rows->push(node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.05}, {"no_fill", true}}), row));
        return TableRef(node(UIT_ROOT, vl::T({{"align", "tm"}, {"colour", col("CLEAR")}, {"minh", v == 2 ? 7.2 : 6.6}}),
                             A({node(UIT_R, vl::T({{"align", "cm"}, {"colour", col("BLACK")}, {"r", 0.3}, {"padding", 0.15}, {"emboss", 0.05}}), rows)}))
                            .table());
    };
    return root_of(A({voucher_title(v == 2 ? 0.7 : 0.6), vl_pager("vl_vouchers", pages, page, 4, 0.85)}));
}

// the stake tab: the current stake and the ones it also applies
TableRef stake_desc_rows(int s, double scale_f) {
    const Value sc = G.P_CENTER_POOLS->get(K("Stake")).get(s);
    TableRef d = new_table();
    localize(vl::T({{"type", "descriptions"}, {"key", fld(sc, "key")}, {"set", fld(sc, "set")}, {"nodes", Value(d)}}));
    TableRef full = new_table();
    for (int k = 1; k <= d->len(); k++) {
        Value r = node(UIT_R, vl::T({{"align", "cm"}}), TableRef(d->get(k).table()));
        scale_tree(r, scale_f);
        full->push(r);
    }
    if (full->len() > 0) full->set(full->len(), Value());
    return full;
}
Value stake_name(int s) { return localize(vl::T({{"type", "name_text"}, {"key", fld(G.P_CENTER_POOLS->get(K("Stake")).get(s), "key")}, {"set", "Stake"}})); }
// a stake, big: sprite, name and description
Value stake_head(int s, double f) {
    return node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.1}}),
                A({node(UIT_O, vl::T({{"object", obj(get_stake_sprite(s, (float)(0.8 * f)))}, {"can_collide", false}})), node(UIT_B, vl::T({{"w", 0.2}, {"h", 0.1}})),
                   text_node(stake_name(s), 0.5 * f, col("WHITE"))}));
}
Value stake_body(int s, double f) {
    return node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.06}, {"colour", get_stake_col(s)}, {"r", 0.1}}),
                A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.08}, {"colour", col("WHITE")}, {"r", 0.1}, {"minw", 5 * f}, {"minh", 0.8 * f}}), stake_desc_rows(s, f))}));
}
TableRef stake_detail(int s, double f) { return root_of(A({stake_head(s, f), stake_body(s, f)}), 0.15, col("BLACK")); }

TableRef stake_tab() {
    const int v = uiv("run_info_stake");
    if (v <= 1) return current_stake(v == 1 ? (gv("stake").num() > 5 ? 1.6 : 1.9) : 1);  // (A: the current stake larger)
    const int stake = (int)gv("stake").num();
    std::vector<int> all = {stake};
    for (int i = stake - 1; i >= 2; i--) all.push_back(i);
    if (v == 4) {
        TableRef list = new_table();
        for (int i = 0; i < (int)all.size(); i++)
            list->push(vl_list_item("stakes", i + 1,
                                    A({node(UIT_C, vl::T({{"align", "cm"}, {"colour", get_stake_col(all[i])}, {"r", 0.1}, {"minh", 0.4}, {"minw", 0.4}, {"emboss", 0.05}}), new_table()),
                                       node(UIT_B, vl::T({{"w", 0.12}, {"h", 0.1}})), text_node(stake_name(all[i]), 0.42, ui_col("TEXT_LIGHT"))}),
                                    4, 0.6, i == 0 ? col("RED") : col("L_BLACK"), i == 0));
        return root_of(A({node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.06}}), list), node(UIT_C, vl::T({{"align", "cm"}, {"minw", 0.15}}), new_table()),
                          node(UIT_C, vl::T({{"align", "cm"}}), A({vl_detail_slot("stakes", [all](int i) { return stake_detail(all[i - 1], 1.5); }, 1)}))}),
                       0.1);
    }
    if (v == 3) return root_of(A({vl_pager("vl_stakes", (int)all.size(), [all](int p) { return stake_detail(all[p - 1], 1.6); }, 4, 0.85)}));
    // B: one column, the current stake big, the others below
    TableRef rows = A({stake_head(stake, 1.4), stake_body(stake, 1.4)});
    if (all.size() > 1) {
        rows->push(node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.08}}), A({text_node(localize("k_also_applied"), 0.5, col("WHITE"))})));
        for (size_t i = 1; i < all.size(); i++)
            rows->push(node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.04}}),
                            A({node(UIT_C, vl::T({{"align", "cm"}, {"colour", get_stake_col(all[i])}, {"r", 0.1}, {"minh", 0.45}, {"minw", 0.45}, {"emboss", 0.05}}), new_table()),
                               node(UIT_B, vl::T({{"w", 0.12}, {"h", 0.1}})),
                               node(UIT_C, vl::T({{"align", "cm"}, {"padding", 0.04}, {"colour", col("WHITE")}, {"r", 0.1}, {"minw", 8}}), stake_desc_rows(all[i], 1.3))})));
    }
    return root_of(A({node(UIT_R, vl::T({{"align", "cm"}, {"padding", 0.1}, {"colour", col("BLACK")}, {"r", 0.1}}), rows)}));
}
}  // namespace

// G.UIDEF.run_info()
TableRef run_info() {
    auto tab = [](const char *label, bool chosen, std::function<TableRef()> f) {
        TableRef t = vl::T({{"label", localize(label)}, {"tab_definition_function", obj(func([f](const Value &) { return Value(f()); }))}});
        if (chosen) t->set("chosen", true);
        return Value(t);
    };
    TableRef tabs = A({tab("b_poker_hands", true, hands_tab), tab("b_blinds", false, blinds_tab), tab("b_vouchers", false, vouchers_tab)});
    if (gv("stake").num() > 1) tabs->push(tab("b_stake", false, stake_tab));
    // (the layout variants: each tab as tall as it needs, the menu is zoomed to fit)
    return create_UIBox_generic_options(
        vl::T({{"contents", Value(A({Value(create_tabs(vl::T({{"tabs", Value(tabs)}, {"tab_h", uiv("run_info") >= 2 ? 0 : 8}, {"snap_to_nav", true}})))}))}}));
}

void register_run_info_callbacks() {
    auto &F = G.FUNCS;
    F["run_info"] = [](UIElement *) {
        G.SETTINGS->set("paused", true);
        overlay_menu(run_info());
    };
    F["deck_info"] = [](UIElement *) {
        G.SETTINGS->set("paused", true);
        if (G.deck_preview) {
            G.deck_preview->remove();
            G.deck_preview = nullptr;
        }
        overlay_menu(deck_info(G.STATE == SELECTING_HAND || G.STATE == HAND_PLAYED || G.STATE == DRAW_TO_HAND));
    };
}

}  // namespace vl
