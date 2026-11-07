// The trophy pack for NoTrpDrm (sce_sys/trophy/<npcommid>/TROPHY.TRP): Balatro's 31 achievements as
// Vita trophies. Unencrypted TRP (the plugin turns off its signature check): a header with the
// file's SHA-1, an entry table and the files, each 16-byte aligned:
//   TROPCONF.SFM  ids, grades (from the achievements' tiers); trophy 0 is the platinum, BAL_nn is nn
//   TROP.SFM      English names and descriptions (the default), TROP_XX.SFM per Vita language
//   ICON0.PNG     320x176, the trophy set's icon
//   TROPnnn.PNG   240x240, one per trophy (TROP000: the platinum)
// Names and descriptions come from the user's own copy (data/loc_*.lua, misc.achievement_names /
// achievement_descriptions); the icons are passed in (the page fetches them from Steam's CDN).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "builder.h"

namespace vlab {

constexpr int TROPHY_COUNT = 31;
// "VLTR00001_00": the release build's title id + "_00" (what the game reads as its NP comm id)
extern const char *const TROPHY_NPCOMMID;

// The pack, from the built data/loc_*.lua files in `assets`, TROPHY_COUNT + 1 trophy icons (PNG
// 240x240: the platinum, then BAL_01..BAL_31) and the set's icon (PNG 320x176).
std::vector<uint8_t> make_trp(const std::vector<OutFile> &assets, const std::vector<std::vector<uint8_t>> &icons,
                              const std::vector<uint8_t> &icon0, const std::string &npcommid = TROPHY_NPCOMMID);

// The path of the pack inside the VPK.
std::string trp_path(const std::string &npcommid = TROPHY_NPCOMMID);

// SHA-1 (FIPS 180-1) of data.
void sha1(const uint8_t *data, size_t size, uint8_t out[20]);

}  // namespace vlab
