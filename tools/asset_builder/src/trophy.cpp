#include "trophy.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#include <stdexcept>

namespace vlab {

const char *const TROPHY_NPCOMMID = "VLTR00001_00";

namespace {

// The achievements in BAL_01..BAL_31 order and their tiers (fetch_achievements in the game):
// tier 1 -> gold, 2 -> silver, 3 -> bronze
struct Ach { const char *key; int tier; };
const Ach ACHS[TROPHY_COUNT] = {
    {"ante_up", 3},      {"ante_upper", 3},       {"heads_up", 2},     {"low_stakes", 2},
    {"mid_stakes", 2},   {"high_stakes", 2},      {"card_player", 3},  {"card_discarder", 3},
    {"nest_egg", 2},     {"flushed", 3},          {"speedrunner", 2},  {"roi", 3},
    {"shattered", 3},    {"royale", 3},           {"retrograde", 2},   {"_10k", 3},
    {"_1000k", 2},       {"_100000k", 1},         {"tiny_hands", 2},   {"big_hands", 2},
    {"you_get_what_you_get", 3}, {"rule_bender", 3}, {"rule_breaker", 1}, {"legendary", 3},
    {"astronomy", 3},    {"cartomancy", 3},       {"clairvoyance", 2}, {"extreme_couponer", 1},
    {"completionist", 1}, {"completionist_plus", 1}, {"completionist_plus_plus", 1}};

// The game's languages -> the Vita's trophy language files (TROP_XX.SFM; TROP.SFM is English), with
// the platinum's name and description (ours: the game has no text for it)
struct Lang { const char *loc; const char *vita[2]; const char *plat_name, *plat_detail; };
const Lang LANGS[] = {
    {"ja", {"00", nullptr}, "プラチナ", "Balatroのプラチナトロフィー"},
    {"en-us", {"01", "18"}, "Platinum", "Balatro platinum trophy"},
    {"fr", {"02", nullptr}, "Platine", "Trophée platine de Balatro"},
    {"es_ES", {"03", nullptr}, "Platino", "Trofeo de platino de Balatro"},
    {"de", {"04", nullptr}, "Platin", "Balatro-Platin-Trophäe"},
    {"it", {"05", nullptr}, "Platino", "Trofeo di platino di Balatro"},
    {"nl", {"06", nullptr}, "Platina", "Balatro-platinatrofee"},
    {"pt_BR", {"07", "17"}, "Platina", "Troféu de platina de Balatro"},
    {"ru", {"08", nullptr}, "Платина", "Платиновый трофей Balatro"},
    {"ko", {"09", nullptr}, "플래티넘", "Balatro 플래티넘 트로피"},
    {"zh_TW", {"10", nullptr}, "白金", "Balatro 白金獎盃"},
    {"zh_CN", {"11", nullptr}, "白金", "Balatro 白金奖杯"},
    {"pl", {"16", nullptr}, "Platyna", "Platynowe trofeum Balatro"}};

const char SIGNATURE_LINE_HEAD[] = "<!--Sce-Np-Trophy-Signature: ";

// table[key] = "text" pairs of the flat table `name` in a data/loc_*.lua file (STR_PACK text:
// ["key"]="value", strings quoted like %q)
std::map<std::string, std::string> loc_table(const std::string &src, const std::string &name) {
    std::map<std::string, std::string> out;
    const std::string head = "[\"" + name + "\"]={";
    size_t p = src.find(head);
    if (p == std::string::npos) return out;
    p += head.size();
    auto read_str = [&](size_t &i, std::string &s) {
        if (i >= src.size() || src[i] != '"') return false;
        i++;
        while (i < src.size() && src[i] != '"') {
            char c = src[i++];
            if (c == '\\' && i < src.size()) {
                char e = src[i++];
                if (e >= '0' && e <= '9') {
                    int v = e - '0';
                    for (int k = 0; k < 2 && i < src.size() && src[i] >= '0' && src[i] <= '9'; k++) v = v * 10 + (src[i++] - '0');
                    s += char(v);
                } else if (e == 'n') s += '\n';
                else if (e == 'r') s += '\r';
                else if (e == 't') s += '\t';
                else s += e;  // \" \\ and the escaped newline
            } else {
                s += c;
            }
        }
        if (i >= src.size()) return false;
        i++;
        return true;
    };
    while (p < src.size() && src[p] != '}') {
        if (src.compare(p, 2, "[\"") != 0) break;
        p++;
        std::string k, v;
        if (!read_str(p, k) || src.compare(p, 2, "]=") != 0) break;
        p += 2;
        if (!read_str(p, v)) break;
        out[k] = v;
        if (p < src.size() && src[p] == ',') p++;
    }
    return out;
}

std::string xml(const std::string &s) {
    std::string o;
    for (char c : s) {
        if (c == '&') o += "&amp;";
        else if (c == '<') o += "&lt;";
        else if (c == '>') o += "&gt;";
        else if (c == '"') o += "&quot;";
        else if (c == '\n' || c == '\r') o += ' ';
        else o += c;
    }
    return o;
}

const char *grade(int tier) { return tier == 1 ? "G" : tier == 2 ? "S" : "B"; }

std::string sfm_head(const std::string &npcommid) {
    std::string s = SIGNATURE_LINE_HEAD + std::string(320, 'x') + "-->\n";
    s += "<trophyconf version=\"1.1\" platform=\"psp2\" policy=\"large\">\n";
    s += " <npcommid>" + npcommid + "</npcommid>\n";
    s += " <trophyset-version>01.00</trophyset-version>\n";
    s += " <parental-level license-area=\"default\">0</parental-level>\n";
    return s;
}

std::string id3(int i) {
    char b[8];
    std::snprintf(b, sizeof b, "%03d", i);
    return b;
}

std::string tropconf(const std::string &npcommid) {
    std::string s = sfm_head(npcommid);
    s += " <trophy id=\"000\" hidden=\"no\" ttype=\"P\" pid=\"-1\"/>\n";
    for (int i = 0; i < TROPHY_COUNT; i++)
        s += " <trophy id=\"" + id3(i + 1) + "\" hidden=\"no\" ttype=\"" + grade(ACHS[i].tier) + "\" pid=\"000\"/>\n";
    return s + "</trophyconf>\n";
}

std::string trop(const std::string &npcommid, const Lang &lang, const std::map<std::string, std::string> &names,
                 const std::map<std::string, std::string> &details, const std::map<std::string, std::string> &en_names,
                 const std::map<std::string, std::string> &en_details) {
    std::string s = sfm_head(npcommid);
    s += " <title-name>Vitalatro</title-name>\n";
    s += " <title-detail>Balatro on PS Vita (fan port)</title-detail>\n";
    s += " <trophy id=\"000\" hidden=\"no\" ttype=\"P\" pid=\"-1\">\n";
    s += "  <name>" + xml(lang.plat_name) + "</name>\n";
    s += "  <detail>" + xml(lang.plat_detail) + "</detail>\n";
    s += " </trophy>\n";
    for (int i = 0; i < TROPHY_COUNT; i++) {
        auto pick = [&](const std::map<std::string, std::string> &m, const std::map<std::string, std::string> &fallback) {
            auto it = m.find(ACHS[i].key);
            if (it != m.end() && !it->second.empty()) return it->second;
            it = fallback.find(ACHS[i].key);
            return it != fallback.end() ? it->second : std::string(ACHS[i].key);
        };
        s += " <trophy id=\"" + id3(i + 1) + "\" hidden=\"no\" ttype=\"" + grade(ACHS[i].tier) + "\" pid=\"000\">\n";
        s += "  <name>" + xml(pick(names, en_names)) + "</name>\n";
        s += "  <detail>" + xml(pick(details, en_details)) + "</detail>\n";
        s += " </trophy>\n";
    }
    return s + "</trophyconf>\n";
}

void be32(std::vector<uint8_t> &o, size_t at, uint32_t v) {
    for (int i = 0; i < 4; i++) o[at + i] = uint8_t(v >> (24 - 8 * i));
}
void be64(std::vector<uint8_t> &o, size_t at, uint64_t v) {
    be32(o, at, uint32_t(v >> 32));
    be32(o, at + 4, uint32_t(v));
}

}  // namespace

std::string trp_path(const std::string &npcommid) { return "sce_sys/trophy/" + npcommid + "/TROPHY.TRP"; }

std::vector<uint8_t> make_trp(const std::vector<OutFile> &assets, const std::vector<std::vector<uint8_t>> &icons,
                              const std::vector<uint8_t> &icon0, const std::string &npcommid) {
    if ((int)icons.size() != TROPHY_COUNT + 1) throw std::runtime_error("faltan iconos de trofeos");
    auto loc = [&](const std::string &lang) {
        for (const auto &f : assets)
            if (f.path == "data/loc_" + lang + ".lua") return std::string(f.data.begin(), f.data.end());
        return std::string();
    };
    const std::string en = loc("en-us");
    const auto en_names = loc_table(en, "achievement_names"), en_details = loc_table(en, "achievement_descriptions");
    if ((int)en_names.size() < TROPHY_COUNT) throw std::runtime_error("no se encontraron los logros en la localización");

    std::vector<std::pair<std::string, std::vector<uint8_t>>> files;
    auto text = [](const std::string &s) { return std::vector<uint8_t>(s.begin(), s.end()); };
    files.push_back({"TROPCONF.SFM", text(tropconf(npcommid))});
    files.push_back({"TROP.SFM", text(trop(npcommid, LANGS[1], en_names, en_details, en_names, en_details))});
    std::vector<std::pair<std::string, std::string>> per_lang;  // TROP_XX.SFM, sorted by XX
    for (const Lang &l : LANGS) {
        const std::string src = loc(l.loc);
        if (src.empty()) continue;
        const std::string sfm = trop(npcommid, l, loc_table(src, "achievement_names"), loc_table(src, "achievement_descriptions"), en_names, en_details);
        for (const char *code : l.vita)
            if (code) per_lang.push_back({std::string("TROP_") + code + ".SFM", sfm});
    }
    std::sort(per_lang.begin(), per_lang.end());
    for (auto &p : per_lang) files.push_back({p.first, text(p.second)});
    files.push_back({"ICON0.PNG", icon0});
    for (int i = 0; i <= TROPHY_COUNT; i++) files.push_back({"TROP" + id3(i) + ".PNG", icons[i]});

    // header (0x40) + entry table (0x40 each) + files, 16-byte aligned
    const size_t table = 0x40, esize = 0x40;
    size_t off = table + esize * files.size();
    std::vector<size_t> offs;
    for (auto &f : files) {
        off = (off + 15) & ~size_t(15);
        offs.push_back(off);
        off += f.second.size();
    }
    const size_t total = (off + 15) & ~size_t(15);
    std::vector<uint8_t> o(total, 0);
    be32(o, 0, 0xDCA24D00);
    be32(o, 4, 2);
    be64(o, 8, total);
    be32(o, 16, uint32_t(files.size()));
    be32(o, 20, uint32_t(esize));
    be32(o, 24, 0);  // not a dev pack
    for (size_t i = 0; i < files.size(); i++) {
        const size_t e = table + esize * i;
        std::memcpy(&o[e], files[i].first.c_str(), std::min<size_t>(files[i].first.size(), 31));
        be64(o, e + 32, offs[i]);
        be64(o, e + 40, files[i].second.size());
        std::memcpy(&o[offs[i]], files[i].second.data(), files[i].second.size());
    }
    // the SHA-1 of the whole file with its own field zeroed
    sha1(o.data(), o.size(), &o[28]);
    return o;
}

// ------------------------------------------------------------------ SHA-1
void sha1(const uint8_t *data, size_t size, uint8_t out[20]) {
    uint32_t h[5] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
    auto rol = [](uint32_t x, int n) { return (x << n) | (x >> (32 - n)); };
    std::vector<uint8_t> m(data, data + size);
    const uint64_t bits = uint64_t(size) * 8;
    m.push_back(0x80);
    while (m.size() % 64 != 56) m.push_back(0);
    for (int i = 7; i >= 0; i--) m.push_back(uint8_t(bits >> (8 * i)));
    for (size_t c = 0; c < m.size(); c += 64) {
        uint32_t w[80];
        for (int i = 0; i < 16; i++) w[i] = uint32_t(m[c + 4 * i]) << 24 | uint32_t(m[c + 4 * i + 1]) << 16 | uint32_t(m[c + 4 * i + 2]) << 8 | m[c + 4 * i + 3];
        for (int i = 16; i < 80; i++) w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        uint32_t a = h[0], b = h[1], cc = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 80; i++) {
            uint32_t f, k;
            if (i < 20) f = (b & cc) | (~b & d), k = 0x5A827999;
            else if (i < 40) f = b ^ cc ^ d, k = 0x6ED9EBA1;
            else if (i < 60) f = (b & cc) | (b & d) | (cc & d), k = 0x8F1BBCDC;
            else f = b ^ cc ^ d, k = 0xCA62C1D6;
            uint32_t t = rol(a, 5) + f + e + k + w[i];
            e = d, d = cc, cc = rol(b, 30), b = a, a = t;
        }
        h[0] += a, h[1] += b, h[2] += cc, h[3] += d, h[4] += e;
    }
    for (int i = 0; i < 5; i++)
        for (int j = 0; j < 4; j++) out[4 * i + j] = uint8_t(h[i] >> (24 - 8 * j));
}

}  // namespace vlab
