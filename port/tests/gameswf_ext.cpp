// OG-131: the Gameloft GameSWF extensions in gameswf_ext against unicorn runs of the retail
// libsanangeles.so (fixtures: port/build/reviews/OG-131/og131_*.py, numbers only).
//
//   gameswf_ext_test                 hit test, mouse flags, enabled byte, world-matrix cache,
//                                    search index and html_reader over synthetic strings
//   gameswf_ext_test --assets <dir>  also checks that the html field attributes come from the
//                                    retail newmenu.swf

#include "gameswf_ext.h"

#include "base/tu_file.h"
#include "gameswf/gameswf_player.h"
#include "gameswf/gameswf_root.h"
#include "gameswf/gameswf_sprite.h"
#include "gameswf/gameswf_text.h"

#include <zlib.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <set>
#include <string>
#include <vector>

#include "gameswf_ext_fixtures.inc"

// The game-side loaders the fork patches in cmake/GameSWF.cmake call (not used here).
namespace gameswf {
struct font;
struct player;
struct bitmap_info;
bitmap_info* load_opengangstar_bitmap(unsigned short) { return nullptr; }
}  // namespace gameswf
gameswf::font* load_opengangstar_font(gameswf::player*) { return nullptr; }

namespace {

int failures = 0;
int checks = 0;

void expect(bool ok, const char* what, int a = 0, int b = 0) {
    ++checks;
    if (!ok) {
        if (++failures < 40) std::printf("FAIL %s (%d, %d)\n", what, a, b);
    }
}

uint32_t bits(float f) {
    uint32_t u;
    std::memcpy(&u, &f, 4);
    return u;
}
float fromBits(uint32_t u) {
    float f;
    std::memcpy(&f, &u, 4);
    return f;
}

const char* const kNames[] = {"", "btn", "hitzone", "mybtn1", "panel", "hitzone2"};
enum { kSprite = 0, kShape = 1, kEdit = 2 };

struct Node {
    int kind, parent, visible, mouse, enabled, name, readonly, chme, canHandle;
    float rect[4];
    gameswf_ext::Matrix local, world;
    bool dirty = true;
    std::vector<int> children;
};

gameswf_ext::Matrix matrixFrom(const uint32_t* w) {
    gameswf_ext::Matrix m;
    m.m00 = fromBits(w[0]); m.m01 = fromBits(w[1]); m.tx = fromBits(w[2]);
    m.m10 = fromBits(w[3]); m.m11 = fromBits(w[4]); m.ty = fromBits(w[5]);
    return m;
}

struct Tree {
    using Node = int;
    std::vector<::Node> nodes;
    int null() const { return -1; }
    bool isSprite(int n) const { return nodes[n].kind == kSprite; }
    const char* name(int n) const { return kNames[nodes[n].name]; }
    bool visible(int n) const { return nodes[n].visible != 0; }
    gameswf_ext::Matrix matrix(int n) const { return nodes[n].local; }
    uint8_t mouseFlag(int n) const { return static_cast<uint8_t>(nodes[n].mouse); }
    uint8_t enabledByte(int n) const { return static_cast<uint8_t>(nodes[n].enabled); }
    // sprite_instance::is_enabled 0x3d4bc1: own +0x2a4, then the parent's is_enabled.
    bool isEnabled(int n) const {
        if (!nodes[n].enabled) return false;
        return nodes[n].parent < 0 ? true : isEnabled(nodes[n].parent);
    }
    int childCount(int n) const { return static_cast<int>(nodes[n].children.size()); }
    int child(int n, int i) const { return nodes[n].children[i]; }
    bool canHandle(int n) const {
        switch (nodes[n].kind) {
        case kSprite: return gameswf_ext::spriteCanHandleMouseEvent(*this, n);
        case kEdit: return !nodes[n].readonly;  // edit_text_character 0x3d878d: !def+0x47
        default: return false;                  // character::can_handle_mouse_event 0x3a96c1
        }
    }
    int topmost(int n, float x, float y) {
        const ::Node& d = nodes[n];
        if (d.kind == kSprite) return gameswf_ext::spriteTopmostMouseEntity(*this, n, x, y);
        if (d.kind == kEdit && !d.visible) return -1;  // edit_text 0x3d873d tests visibility
        const gameswf_ext::Point p = gameswf_ext::transformByInverse(d.local, gameswf_ext::Point{x, y});
        if (d.kind == kShape) {
            // the oracle's shape_character_def::point_test_local endpoint (inclusive rect)
            return (d.rect[0] <= p.x && p.x <= d.rect[1] && d.rect[2] <= p.y && p.y <= d.rect[3]) ? n : -1;
        }
        // gameswf::rect::point_test 0x3de710
        if (d.rect[0] > p.x || p.x > d.rect[1]) return -1;
        if (d.rect[2] > p.y) return -1;
        return (p.y > d.rect[3]) ? -1 : n;
    }
    // world matrix cache
    int parent(int n) const { return nodes[n].parent; }
    gameswf_ext::Matrix local(int n) const { return nodes[n].local; }
    void setLocal(int n, const gameswf_ext::Matrix& m) { nodes[n].local = m; }
    gameswf_ext::Matrix world(int n) const { return nodes[n].world; }
    void setWorld(int n, const gameswf_ext::Matrix& m) { nodes[n].world = m; }
    bool dirty(int n) const { return nodes[n].dirty; }
    void setDirty(int n, bool v) { nodes[n].dirty = v; }
};

void testHitCases(int& hitCount, int& nonNull, int& collectCount, int& worldCount) {
    const int caseCount = static_cast<int>(sizeof(kHitCases) / sizeof(kHitCases[0]) / 8);
    for (int c = 0; c < caseCount; ++c) {
        const int* hc = kHitCases + 8 * c;
        Tree tree;
        for (int i = 0; i < hc[1]; ++i) {
            const int* d = kHitNodes + 13 * (hc[0] + i);
            ::Node n;
            n.kind = d[0]; n.parent = d[1]; n.visible = d[2]; n.mouse = d[3]; n.enabled = d[4]; n.name = d[5];
            n.readonly = d[6]; n.chme = d[7]; n.canHandle = d[8];
            for (int k = 0; k < 4; ++k) n.rect[k] = static_cast<float>(d[9 + k]);
            n.local = matrixFrom(kHitMatrices + 6 * (hc[0] + i));
            n.world = gameswf_ext::Matrix{12345.0f, 12345.0f, 12345.0f, 12345.0f, 12345.0f, 12345.0f};
            tree.nodes.push_back(n);
        }
        for (int i = 1; i < hc[1]; ++i) tree.nodes[tree.nodes[i].parent].children.push_back(i);

        for (int i = 0; i < hc[1]; ++i) {
            expect(gameswf_ext::canHandleMouseEvent(tree, i) == (tree.nodes[i].chme != 0), "CanHandleMouseEvent", c, i);
            if (tree.nodes[i].kind == kSprite) {
                expect(gameswf_ext::spriteCanHandleMouseEvent(tree, i) == (tree.nodes[i].canHandle != 0),
                       "sprite can_handle_mouse_event", c, i);
            }
        }
        for (int h = 0; h < hc[3]; ++h) {
            const uint32_t* row = kHits + 3 * (hc[2] + h);
            const int got = tree.topmost(0, fromBits(row[0]), fromBits(row[1]));
            const int want = static_cast<int>(row[2]);
            expect(got == want, "get_topmost_mouse_entity", c, h);
            ++hitCount;
            if (want >= 0) ++nonNull;
        }
        for (int k = 0; k < hc[5]; ++k) {
            const int* row = kCollect + 4 * (hc[4] + k);
            const char* name = row[0] < 0 ? nullptr : kNames[row[0]];
            const std::vector<int> got = gameswf_ext::findCharacters(tree, 0, name, row[1]);
            bool same = static_cast<int>(got.size()) == row[3];
            for (int j = 0; same && j < row[3]; ++j) same = got[j] == kCollectResults[row[2] + j];
            expect(same, "FindCharacters order", c, k);
            ++collectCount;
        }
        for (int s = 0; s < hc[7]; ++s) {
            const uint32_t* row = kWorld + 7 * (hc[6] + s);
            if (row[0] >= 0x80000000u) {
                gameswf_ext::setLocalMatrix(tree, static_cast<int>(0xffffffffu - row[0]), matrixFrom(row + 1));
                continue;
            }
            const gameswf_ext::Matrix m = gameswf_ext::worldMatrix(tree, static_cast<int>(row[0]));
            const uint32_t got[6] = {bits(m.m00), bits(m.m01), bits(m.tx), bits(m.m10), bits(m.m11), bits(m.ty)};
            expect(std::memcmp(got, row + 1, sizeof(got)) == 0, "get_world_matrix bits", c, s);
            ++worldCount;
        }
    }
}

// ----------------------------------------------------------------------------------------------
// html_reader

struct Lcg {
    uint32_t s;
    uint32_t next() {
        s = s * 1103515245u + 12345u;
        return (s >> 16) & 0x7fff;
    }
    uint32_t pick(uint32_t n) { return next() % n; }
};

const char* const kWords[] = {"ab", "c d", "xyz", "Q", "12", " ", "k&amp;l", "Mn"};
const char* const kFaces[] = {"fa", "fb", "Fc"};

// gen() in og131_html.py.
std::string generateHtml(uint32_t seed) {
    Lcg r{seed};
    const char* hexd = "0123456789abcdefABCDEF";
    char buf[128];
    std::string out;
    const uint32_t count = 4 + r.pick(14);
    for (uint32_t t = 0; t < count; ++t) {
        const uint32_t k = r.pick(24);
        if (k < 6) out += kWords[r.pick(8)];
        else if (k == 6) out += "<p>";
        else if (k == 7) out += "</p>";
        else if (k == 8) out += "<b>";
        else if (k == 9) out += "<i>";
        else if (k == 10) out += "<u>";
        else if (k == 11) out += "</font>";
        else if (k == 12) {
            out += "<font color=\"#";
            const uint32_t n = r.pick(9);
            for (uint32_t i = 0; i < n; ++i) out += hexd[r.pick(22)];
            out += "\">";
        } else if (k == 13) {
            snprintf(buf, sizeof(buf), "<font size=\"%u\">", r.pick(40));
            out += buf;
        } else if (k == 14) {
            const char sign = "+-"[r.pick(2)];
            const uint32_t v = r.pick(12);
            snprintf(buf, sizeof(buf), "<font size=\"%c%u\">", sign, v);
            out += buf;
        } else if (k == 15) {
            snprintf(buf, sizeof(buf), "<font size=\"%u%%\">", r.pick(300));
            out += buf;
        } else if (k == 16) {
            snprintf(buf, sizeof(buf), "<font face='%s'>", kFaces[r.pick(3)]);
            out += buf;
        } else if (k == 17) {
            const uint32_t v = r.pick(30000);
            const char* face = kFaces[r.pick(3)];
            snprintf(buf, sizeof(buf), "<FONT COLOR=\"%u\" face=\"%s\">", v, face);
            out += buf;
        } else if (k == 18) {
            const uint32_t a = r.pick(9), b = r.pick(64), c = r.pick(64);
            snprintf(buf, sizeof(buf), "<img src=\"im%u\" width=\"%u\" height=\"%u\">", a, b, c);
            out += buf;
        } else if (k == 19) out += "<br>";
        else if (k == 20) {
            snprintf(buf, sizeof(buf), "<font name=\"%c\">", "biu"[r.pick(3)]);
            out += buf;
        } else if (k == 21) {
            const uint32_t a = r.pick(30), b = r.pick(0x1000000);
            snprintf(buf, sizeof(buf), "<font size = \"%u\" color='#%x'>", a, b);
            out += buf;
        } else if (k == 22) {
            snprintf(buf, sizeof(buf), "</%c>", "bip"[r.pick(3)]);
            out += buf;
        } else out += "<P>";
    }
    if (r.pick(4) == 0) out += "<font";
    return out;
}

void testHtml(int& eventCount, int& fontCount, std::set<std::vector<int>>& attributes) {
    const int caseCount = static_cast<int>(sizeof(kHtmlCases) / sizeof(kHtmlCases[0]) / 11);
    for (int c = 0; c < caseCount; ++c) {
        const int* hc = kHtmlCases + 11 * c;
        const std::string text = generateHtml(static_cast<uint32_t>(hc[0]));
        const uint8_t color[4] = {static_cast<uint8_t>(hc[2]), static_cast<uint8_t>(hc[3]), static_cast<uint8_t>(hc[4]),
                                  static_cast<uint8_t>(hc[5])};
        attributes.insert({hc[1], hc[2], hc[3], hc[4], hc[5]});
        const gameswf_ext::HtmlParse parse = gameswf_ext::htmlParse(text, color, static_cast<float>(hc[1]));
        expect(parse.finalStackSize == hc[6], "html_reader stack", c);
        expect(static_cast<int>(parse.fonts.size()) == hc[8], "html_reader font copies", c);
        for (int f = 0; f < hc[8] && f < static_cast<int>(parse.fonts.size()); ++f) {
            const int* row = kHtmlFonts + 4 * (hc[7] + f);
            const gameswf_ext::HtmlFont& got = parse.fonts[f];
            const std::string face = row[1] < 0 ? std::string() : kFaces[row[1]];
            expect(got.base == row[0] && got.face == face && got.italic == (row[2] != 0) && got.bold == (row[3] != 0),
                   "html_reader font copy", c, f);
            ++fontCount;
        }
        expect(static_cast<int>(parse.events.size()) == hc[10], "html_reader event count", c);
        for (int e = 0; e < hc[10] && e < static_cast<int>(parse.events.size()); ++e) {
            const int* row = kHtmlEvents + 12 * (hc[9] + e);
            const gameswf_ext::HtmlEvent& got = parse.events[e];
            const std::string want = row[1] < 0 ? std::string("\n") : text.substr(row[1], row[2]);
            bool ok = static_cast<int>(got.kind) == row[0] && got.text == want;
            if (row[0] == 0) {
                const gameswf_ext::HtmlAttributes& a = got.attributes;
                ok = ok && a.font == row[3] && a.size == row[4] && a.color[0] == row[5] && a.color[1] == row[6] &&
                     a.color[2] == row[7] && a.color[3] == row[8] && a.underline == row[9];
            } else {
                ok = ok && got.width == row[10] && got.height == row[11];
            }
            expect(ok, "html_reader event", c, e);
            ++eventCount;
        }
    }
}

// The html DefineEditText fields of the retail newmenu.swf: (text height, colour) pairs.
bool newmenuAttributes(const std::string& dir, std::set<std::vector<int>>& out, int& htmlFields) {
    std::ifstream in(dir + "/newmenu.swf", std::ios::binary);
    if (!in) return false;
    std::vector<unsigned char> file((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (file.size() < 8) return false;
    std::vector<unsigned char> data(file.begin(), file.begin() + 8);
    const uint32_t total = file[4] | (file[5] << 8) | (file[6] << 16) | (static_cast<uint32_t>(file[7]) << 24);
    if (file[0] == 'C') {
        data.resize(total);
        uLongf size = total - 8;
        if (uncompress(data.data() + 8, &size, file.data() + 8, static_cast<uLong>(file.size() - 8)) != Z_OK) return false;
    } else {
        data = file;
    }
    size_t pos = 8;
    const int nbits = data[pos] >> 3;
    pos += (5 + nbits * 4 + 7) / 8 + 4;
    struct Walker {
        std::vector<unsigned char>& d;
        std::set<std::vector<int>>& out;
        int& count;
        void tags(size_t pos, size_t end) {
            while (pos + 2 <= end) {
                const int hdr = d[pos] | (d[pos + 1] << 8);
                pos += 2;
                const int code = hdr >> 6;
                size_t len = hdr & 0x3f;
                if (len == 0x3f) {
                    len = d[pos] | (d[pos + 1] << 8) | (d[pos + 2] << 16) | (static_cast<size_t>(d[pos + 3]) << 24);
                    pos += 4;
                }
                const unsigned char* body = d.data() + pos;
                if (code == 39) tags(pos + 4, pos + len);
                if (code == 37) {
                    size_t p = 2;
                    const int nb = body[p] >> 3;
                    p += (5 + nb * 4 + 7) / 8;
                    const int f1 = body[p], f2 = body[p + 1];
                    p += 2;
                    int height = -1;
                    std::vector<int> color;
                    if (f1 & 0x01) {
                        height = body[p + 2] | (body[p + 3] << 8);
                        p += 4;
                    }
                    if (f1 & 0x04) color = {body[p], body[p + 1], body[p + 2], body[p + 3]};
                    if ((f2 & 0x02) && height >= 0 && !color.empty()) {
                        out.insert({height, color[0], color[1], color[2], color[3]});
                        ++count;
                    }
                }
                pos += len;
                if (code == 0) break;
            }
        }
    } walker{data, out, htmlFields};
    walker.tags(pos, data.size());
    return true;
}

// The patched fork over the retail newmenu.swf: the search index, the hit test and
// set_text_value(text, html) on the live characters.
std::vector<unsigned char> menuBytes;

int glyphCount(gameswf::edit_text_character* edit) {
    int n = 0;
    for (int i = 0; i < edit->m_text_glyph_records.size(); ++i) n += edit->m_text_glyph_records[i].m_glyphs.size();
    return n;
}

void testForkMenu(const std::string& dir) {
    std::ifstream in(dir + "/newmenu.swf", std::ios::binary);
    menuBytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    gameswf::register_file_opener_callback([](const char*) -> tu_file* {
        return new tu_file(tu_file::memory_buffer, static_cast<int>(menuBytes.size()), menuBytes.data());
    });
    gameswf::set_use_cache_files(false);
    gameswf::player player;
    gameswf::gc_ptr<gameswf::root> root = player.load_file("newmenu.swf");
    expect(root.get_ptr() != nullptr, "fork loads newmenu.swf");
    if (!root.get_ptr()) return;
    root->set_display_viewport(0, 0, 480, 320);
    root->advance(1.f / 30);
    gameswf::character* movie = root->get_root_movie();

    std::vector<gameswf::character*> buttons, all;
    gameswf::gameloft_find_characters(movie, "btn", 3, buttons);
    gameswf::gameloft_find_characters(movie, nullptr, 0, all);
    bool named = !buttons.empty();
    for (gameswf::character* ch : buttons) named = named && std::strstr(ch->get_name().c_str(), "btn") && ch->get_visible();
    expect(named, "FindCharacters(\"btn\", 3) over newmenu.swf", static_cast<int>(buttons.size()));

    // Every live character's world matrix equals the fork's own uncached product up to rounding of
    // the association order; the translation must agree to a twip.
    int worldChecked = 0;
    for (gameswf::character* ch : all) {
        const gameswf::matrix a = ch->get_world_matrix(), b = ch->get_world_matrix_fork();
        expect(std::fabs(a.m_[0][2] - b.m_[0][2]) < 1.0f && std::fabs(a.m_[1][2] - b.m_[1][2]) < 1.0f, "world matrix",
               worldChecked);
        ++worldChecked;
    }

    // A point inside a visible "btn" sprite reaches a mouse target through the original hit test.
    int targets = 0;
    for (gameswf::character* ch : buttons) {
        gameswf::rect bound;
        ch->get_bound(&bound);
        const gameswf::matrix m = ch->get_parent() ? ch->get_parent()->get_world_matrix() : gameswf::matrix();
        gameswf::point centre((bound.m_x_min + bound.m_x_max) / 2, (bound.m_y_min + bound.m_y_max) / 2), world;
        m.transform(&world, centre);
        gameswf::character* te = nullptr;
        if (movie->get_topmost_mouse_entity(te, world.m_x, world.m_y) && te) ++targets;
    }

    int fields = 0, laidOut = 0, htmlSmaller = 0;
    for (gameswf::character* ch : all) {
        auto* edit = gameswf::cast_to<gameswf::edit_text_character>(ch);
        if (!edit) continue;
        ++fields;
        const tu_string text("<font color=\"#FFFF33\">ab</font>Q");
        edit->set_text_value(text, true);
        const int html = glyphCount(edit);
        // set_text 0x3dbd4d: a case-insensitively equal text is not formatted again.
        edit->set_text_value(tu_string("<FONT COLOR=\"#ffff33\">AB</FONT>q"), false);
        expect(glyphCount(edit) == html, "set_text ignores a case-insensitively equal text", fields);
        edit->set_text_value(tu_string("x"), true);
        edit->set_text_value(text, false);
        const int plain = glyphCount(edit);
        if (html > 0) ++laidOut;
        if (html > 0 && html < plain) ++htmlSmaller;
    }
    expect(laidOut > 0 && htmlSmaller == laidOut, "set_text_value(text, html) lays out html runs", laidOut, htmlSmaller);
    std::printf("fork over newmenu.swf: %zu characters, %zu \"btn\" (flags 3), %d hit targets, %d world matrices, "
                "%d text fields, %d laid out with html\n",
                all.size(), buttons.size(), targets, worldChecked, fields, laidOut);
}

}  // namespace

int main(int argc, char** argv) {
    std::string assets;
    for (int i = 1; i + 1 < argc; ++i) {
        if (std::strcmp(argv[i], "--assets") == 0) assets = argv[i + 1];
    }

    // The +0x133 member names.
    expect(gameswf_ext::isMouseEventMemberName("onRelease"), "FN_NAMES onRelease");
    expect(gameswf_ext::isMouseEventMemberName("onrollover"), "FN_NAMES case-insensitive");
    expect(!gameswf_ext::isMouseEventMemberName("onMouseMove"), "FN_NAMES has no onMouseMove");
    expect(!gameswf_ext::isMouseEventMemberName("onEnterFrame"), "FN_NAMES has no onEnterFrame");

    int hits = 0, nonNull = 0, collects = 0, worlds = 0;
    testHitCases(hits, nonNull, collects, worlds);
    int events = 0, fonts = 0;
    std::set<std::vector<int>> attributes;
    testHtml(events, fonts, attributes);
    std::printf("hit tests %d (%d non-null), FindCharacters %d, world matrices %d, html events %d, font copies %d\n", hits,
                nonNull, collects, worlds, events, fonts);

    if (!assets.empty()) {
        std::set<std::vector<int>> retail;
        int htmlFields = 0;
        expect(newmenuAttributes(assets, retail, htmlFields), "newmenu.swf readable");
        expect(retail == attributes, "html field attributes are newmenu.swf's", static_cast<int>(retail.size()),
               static_cast<int>(attributes.size()));
        std::printf("newmenu.swf html fields %d, unique attributes %zu\n", htmlFields, retail.size());
        testForkMenu(assets);
    }

    std::printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
