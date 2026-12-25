// OG-714 / OG-715: every string of the retail string tables, in the six languages, in the fields of newmenu.swf.
// Coverage: each character the layout produces has a glyph image, whatever font name the field carries, and the face
// that draws a caption outside the menu (RetailCaptionFont) has it too. Drawing: a text shows whole, also above and
// below its field. Measuring: each field with every string the game can put into it; the fields whose text is larger than
// the field are listed below, and the original draws those the same way (GAMESWF.md).
// --list prints each text that is larger than its field; --shots <directory> writes the About page and the longest
// questions as BMP files.
#include "menu_font.h"
#include "menu_runtime.h"
#include "menu_runtime_fx.h"

#include "game_assets.h"
#include "script_program.h"
#include "filesystem.h"
#include "IFileStream.h"
#include "menu_swf.h"
#include "retail_achievements.h"
#include "retail_menu.h"
#include "retail_script_vm.h"
#include "retail_text.h"

#include "gameswf_ext.h"
#include "gameswf/gameswf_font.h"
#include "gameswf/gameswf_text.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <process.h>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
int checks = 0;

void require(bool condition, const std::string& message)
{
    if (!condition) throw std::runtime_error(message);
    ++checks;
}

std::string hex(uint32_t value)
{
    char text[16];
    sprintf_s(text, "0x%x", value);
    return text;
}

std::map<uint16_t, std::string> menuExports(ResourceFileSystem& files)
{
    const std::unique_ptr<IFileStream> stream(files.openResource("newmenu.swf"));
    if (!stream) throw std::runtime_error("Missing newmenu.swf");
    return readSwfSplash(*stream).exports;
}

gameswf::edit_text_character& edit(RetailMenuHost& host, const std::string& path)
{
    auto* character = reinterpret_cast<gameswf::character*>(host.findText(path.c_str()));
    require(character && character->is(gameswf::AS_EDIT_TEXT), path + " is an edit text of newmenu.swf");
    return *static_cast<gameswf::edit_text_character*>(character);
}

// The extent of the drawn glyph images in the field's own coordinates (twips), as display_glyph_records places them.
struct Ink {
    float left = 1e9f, top = 1e9f, right = -1e9f, bottom = -1e9f;
    int glyphs = 0, lines = 0;
    std::set<int> missing; // the positions of the characters without a glyph image
    bool empty() const { return right < left; }
};

Ink inkOf(const gameswf::edit_text_character& field)
{
    Ink ink;
    float x = 0, y = 0, line = -1e9f;
    for (int i = 0; i < field.m_text_glyph_records.size(); ++i) {
        const auto& record = field.m_text_glyph_records[i];
        const float height = record.m_style.m_text_height;
        if (record.m_style.m_has_x_offset) x = record.m_style.m_x_offset;
        if (record.m_style.m_has_y_offset) y = record.m_style.m_y_offset;
        for (int j = 0; j < record.m_glyphs.size(); ++j) {
            const auto& glyph = record.m_glyphs[j];
            ++ink.glyphs;
            auto* image = glyph.m_bitmap_info.get_ptr();
            if (!image) {
                ink.missing.insert(ink.glyphs);
            } else {
                const int w = image->get_width(), h = image->get_height();
                const auto* data = image->get_data();
                bool drawn = false;
                for (int p = 0; p < w * h && !drawn; ++p) drawn = data[p * 4 + 3] != 0;
                if (drawn) {
                    if (y > line + 1) {
                        ++ink.lines;
                        line = y;
                    }
                    const float pixel = height / glyph.m_fontsize;
                    const float x0 = x - glyph.m_bounds.m_x_min * w * pixel, y0 = y - glyph.m_bounds.m_y_min * h * pixel;
                    ink.left = std::min(ink.left, x0);
                    ink.top = std::min(ink.top, y0);
                    ink.right = std::max(ink.right, x0 + w * pixel);
                    ink.bottom = std::max(ink.bottom, y0 + h * pixel);
                }
            }
            x += glyph.m_glyph_advance;
        }
    }
    return ink;
}

struct Menu {
    ResourceFileSystem files;
    RetailStringManager strings;
    std::unique_ptr<MenuRuntime> runtime;

    Menu(const std::filesystem::path& root, const std::filesystem::path& saves, unsigned pack)
        : files(root, saves), strings(files)
    {
        strings.loadPack(pack);
        strings.switchPack(pack);
        runtime = std::make_unique<MenuRuntime>(files, menuExports(files), strings);
    }
    RetailMenuHost& host() { return runtime->menuHost(); }
    void set(const std::string& path, const char* text)
    {
        const RetailFxRef field = host().findText(path.c_str());
        require(field != nullptr, path + " is in newmenu.swf");
        host().setMenuText(field, text, true);
    }
};

const char* packName(unsigned pack) { return retailLanguageName(retailLanguagePacks[pack]); }

// ---- OG-714 ----

// The characters of `text` that the GDI face `family` has no glyph for.
std::set<uint16_t> absent(HDC dc, const wchar_t* family, const std::set<uint16_t>& codes)
{
    const HFONT font = CreateFontW(-32, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_TT_ONLY_PRECIS,
                                   CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, family);
    const auto previous = SelectObject(dc, font);
    wchar_t name[LF_FACESIZE]{};
    GetTextFaceW(dc, LF_FACESIZE, name);
    std::set<uint16_t> out;
    for (const uint16_t code : codes) {
        const wchar_t text = code;
        WORD index = 0xffff;
        if (GetGlyphIndicesW(dc, &text, 1, &index, GGI_MARK_NONEXISTING_GLYPHS) == GDI_ERROR || index == 0xffff)
            out.insert(code);
    }
    SelectObject(dc, previous);
    DeleteObject(font);
    require(_wcsicmp(name, family) == 0, "the caption face is installed");
    return out;
}

void coverage(const std::filesystem::path& root, const std::filesystem::path& saves)
{
    // One field of each of the three fonts of newmenu.swf: Arial, GROBOLDpro and Times New Roman (bold, no glyphs).
    const std::vector<std::pair<const char*, const char*>> fields{
        {"widgetTutoBlock.group.btnScroll.txtContent", "Arial"},
        {"widgetObjective.text", "GROBOLDpro Regular"},
        {"widgetAbout.anim.btnTexts.txtAbout0", "Times New Roman"}};
    for (unsigned pack = 0; pack < retailStringPackCount; ++pack) {
        Menu menu(root, saves, pack);
        for (const auto& [path, font] : fields)
            require(std::string(edit(menu.host(), path).m_font->get_name().c_str()) == font,
                    std::string(path) + " carries the font " + font + ", not " +
                        edit(menu.host(), path).m_font->get_name().c_str());
        float em = 0, height = 0;
        for (const auto& [path, font] : fields) {
            require(retailMenuFontMetrics(font, true, true, &em, &height) && em == 1000 && height == 1242,
                    std::string(font) + ": units_per_EM 1000 and ascender - descender 1242 of font01.ttf / font02.ttf");
        }
        std::set<uint16_t> codes;
        int strings = 0;
        for (unsigned sheet = 0; sheet < retailStringSheets.size(); ++sheet) {
            const auto raw = readRetailStrings(menu.files, std::string(retailStringSheets[sheet]) + "." + packName(pack));
            for (size_t i = 0; i < raw.size(); ++i) {
                const int32_t id = static_cast<int32_t>(sheet << 12 | i);
                const char* text = menu.strings.getString(static_cast<unsigned>(id));
                require(text != nullptr, std::string(packName(pack)) + " " + hex(id) + " is a string");
                ++strings;
                const std::string plain = [&] {
                    std::string out;
                    bool tag = false;
                    for (const char* c = text; *c; ++c) {
                        if (*c == '<') tag = true;
                        else if (*c == '>') tag = false;
                        else if (!tag) out += *c;
                    }
                    for (size_t at; (at = out.find("&nbsp;")) != std::string::npos;) out.replace(at, 6, " ");
                    return out;
                }();
                std::wstring wide(plain.size(), 0);
                wide.resize(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, plain.data(), int(plain.size()),
                                                wide.data(), int(wide.size())));
                require(plain.empty() || !wide.empty(), std::string(packName(pack)) + " " + hex(id) + " is UTF-8");
                for (const wchar_t c : wide)
                    if (c >= 32) codes.insert(static_cast<uint16_t>(c));
            }
        }
        require(strings > 1700, "all string sheets were read");
        // Every character in each of the three fonts, a line's worth at a time.
        for (auto code = codes.begin(); code != codes.end();) {
            std::string text;
            for (int i = 0; i < 16 && code != codes.end(); ++i, ++code) {
                char bytes[4];
                const wchar_t c = *code;
                text.append(bytes, size_t(WideCharToMultiByte(CP_UTF8, 0, &c, 1, bytes, sizeof bytes, nullptr, nullptr)));
            }
            for (const auto& [path, font] : fields) {
                menu.host().setMenuText(menu.host().findText(path), text.c_str(), false);
                const Ink ink = inkOf(edit(menu.host(), path));
                require(ink.glyphs >= 1 && ink.missing.empty(),
                        std::string(packName(pack)) + " \"" + text + "\" in " + path + " (" + font + "): " +
                            std::to_string(ink.missing.size()) + " of " + std::to_string(ink.glyphs) +
                            " characters have no glyph");
            }
        }
        const HDC dc = CreateCompatibleDC(nullptr);
        const auto unifont = absent(dc, L"GROBOLDpro", codes);
        RetailCaptionFont caption(menu.files, retailLanguagePacks[pack]);
        const auto captions = absent(dc, caption.family(), codes);
        DeleteDC(dc);
        std::cout << packName(pack) << ": " << strings << " strings, " << codes.size() << " characters, not in font02.ttf:";
        for (const auto code : unifont) std::cout << ' ' << hex(code);
        std::cout << '\n';
        require(unifont.size() == (pack == 5 ? 5u : 0u),
                "only five characters of the Japanese tables need Unifont (GAMESWF.md)");
        require(captions.empty(), std::string(packName(pack)) + ": the caption face has every character");
    }
}

// ---- OG-715 ----

struct Case {
    std::string path;
    std::vector<int32_t> ids;
    const char* suffix = "";
};

// Every field that shows strings of the tables, with every string it can get (menu_runtime_fx.cpp's UpdateLocalization
// functions, the MenuManager texts, the script programs, Missions.gmap and Achievements.gmap).
std::vector<Case> fieldCases(ResourceFileSystem& files)
{
    std::set<int32_t> dialogs, objectives{0x1055, 0x3059, 0x60b0, 0x30ea, 0x30eb, 0x30ee, 0x30ef, 0x30f2, 0x30f3};
    std::set<int32_t> tutorialTitles, tutorialBodies, warnings{0x304f, 0x3052, 0x3053, 0x3054, 0x3050, 0x3051};
    for (const auto& script : decodeRetailScriptProgram(loadCityScriptProgram(files))) {
        for (const auto& command : script) {
            if (command.opcode == 56) dialogs.insert(command.number(3));
            if (command.opcode == 66) objectives.insert(command.number(1));
            if (command.opcode == 47 || command.opcode == 112) {
                tutorialTitles.insert(command.number(2));
                tutorialBodies.insert(command.number(1));
            }
        }
    }
    std::set<int32_t> titles{0x3049, 0x304a, 0x304e, 0x30f4, 0x30f5, 0x30f6}, objective, location, type;
    for (const auto& mission : loadCityMissions(files)) {
        titles.insert(mission.completionTextId);
        titles.insert(mission.field28);
        objective.insert(mission.field28);
        location.insert(mission.field20);
        type.insert(mission.field32);
    }
    const auto achievements = readRetailAchievements(files);
    std::set<int32_t> names, descriptions, stats;
    for (const auto& entry : achievements.achievements) {
        names.insert(entry.textId1);
        descriptions.insert(entry.textId2);
    }
    for (const auto& stat : achievements.stats) stats.insert(stat.textId);
    const auto list = [](const std::set<int32_t>& ids) {
        std::vector<int32_t> out;
        for (const int32_t id : ids)
            if (id > 0) out.push_back(id);
        return out;
    };
    const auto range = [](int32_t first, int32_t last) {
        std::vector<int32_t> out;
        for (; first <= last; ++first) out.push_back(first);
        return out;
    };
    const std::vector<int32_t> buttons{0x102d, 0x102e, 0x102f, 0x1009, 0x1011, 0x100d, 0x1000, 0x1017, 0x103d, 0x1039,
                                       0x103a, 0x103c, 0x105e, 0x105f, 0x1060, 0x100e};
    std::vector<Case> cases{
        {"widgetConfirm.txtMessage", {0x1020, 0x1021, 0x1023, 0x1024, 0x101e}},
        // ConfirmPayment appends the amount: the car repair, the bribe, the taxi, ambulance and delivery offers.
        {"widgetConfirm.txtMessage", {0x302b, 0x305f}, " <font color=\"#00CC66\">$100,000</font>"},
        {"widgetConfirm.txtMessage", {0x30e8, 0x30ec, 0x30f0}},
        {"widgetConfirm.btnYes.text", {0x1029}},
        {"widgetConfirm.btnNo.text", {0x102a}},
        {"widgetMoney.group.txtMoney", {0x105d}},
        {"widgetTutoBlock.group.btnOk.text", {0x102b}},
        {"widgetTutoBlock.group.txtTitle", list(tutorialTitles)},
        {"widgetTutoBlock.group.btnScroll.txtContent", list(tutorialBodies)},
        {"widgetTutorial.group.txtTitle", list(tutorialTitles)},
        {"widgetTutorial.group.btnScroll.txtContent", list(tutorialBodies)},
        {"widgetObjective.btnObjective.text", {0x1038}},
        {"widgetObjective.text", list(objectives)},
        {"widgetMapLegend.btnLegend.text", {0x1052}},
        {"widgetVolumes.txtSFX", {0x1013}},
        {"widgetVolumes.txtMusic", {0x1012}},
        {"widgetVolumes.playlist.txtTitle", {0x1014}},
        {"widgetVolumes.playlist.txtValue", {0x1015, 0x1016}},
        {"widgetMainMenu.btnMain0.text", {0x1025}},
        {"widgetMainMenu.btnMain1.text", {0x1022}},
        {"widgetMainMenu.btnMain2.text", {0x102e}},
        {"widgetMainMenu.btnMain3.text", {0x101d}},
        {"widgetMainMenu.btnMore.text", {0x1010}},
        {"widgetMainMenu.btnTwitter.text", {0x1080}},
        {"widgetLanguage.txtTitle", {0x1001}},
        {"widgetLanguage.txtValue", range(0x1002, 0x1007)},
        {"widgetLanguage.btnOk.text", {0x102b}},
        {"widgetIGMenu.txtTitle.text", {0x1051, 0x1036, 0x1035, 0x1037, 0x103a, 0x3020}},
        {"widgetIGMenu.btnBack.text", {0x1026, 0x1027}},
        {"widgetMission.btnStartMission.text", {0x103e}},
        {"widgetMission.txtMessage", {0x104b}},
        {"widgetMission.txtObjective", list(objective)},
        {"widgetMission.txtLocationTitle", {0x103f}},
        {"widgetMission.txtLocationValue", list(location)},
        {"widgetMission.txtTypeTitle", {0x1040}},
        {"widgetMission.txtTypeValue", list(type)},
        {"widgetMission.txtCashRewardTitle", {0x1043}},
        {"widgetControls.steering.txtTitle", {0x1018}},
        {"widgetControls.steering.txtValue", {0x101b, 0x101a, 0x1018}},
        {"widgetControls.throttle.txtTitle", {0x1019}},
        {"widgetControls.throttle.txtValue", {0x101b, 0x101c, 0x1018}},
        {"widgetGameSetting.txtTitle", {0x100b}},
        {"widgetGameSetting.txtValue", {0x1029, 0x102a}},
        {"widgetGameSetting.btnOk.text", {0x102b}},
        {"widgetCorruption.btnCorrupt.text", {0x1050}},
        {"widgetCorruption.badges.txtWantedLevel0", {0x104d}},
        {"widgetCorruption.txtTitle", {0x104c}},
        {"widgetCorruption.txtPrice", {0x104e}},
        {"widgetCorruption.txtPerBadge", {0x104f}},
        {"widgetAchievement.anim.txtAchievement", {0x308c}},
        {"widgetAchievement.anim.txtName", list(names)},
        {"widgetAchievements.content.anim.btnScroll.entry0.txtTitle", list(names)},
        {"widgetAchievements.content.anim.btnScroll.entry0.txtDescription", list(descriptions)},
        {"widgetTitle.text", {0x308d, 0x309a, 0x30a1, 0x1061, 0x1064, 0x1069, 0x106e, 0x1071, 0x107b, 0x104a}},
        {"widgetStatistics.anim.btnScroll.entry0", list(stats)},
        {"widgetHelp.text", {0x1062, 0x1065, 0x1066, 0x1067, 0x106a, 0x106b, 0x106c, 0x106f, 0x1072, 0x1073, 0x107c}},
        {"widgetShop.btnItem0.txtName", range(0x302f, 0x3046)},
        {"widgetShop.btnItem0.txtAvailability", {0x103b, 0x104a}},
        {"widgetCarRepair.txtTitle", {0x302b, 0x302d}},
        {"widgetCarRepair.txtCash", {0x302c}},
        {"widgetAbout.anim.btnTexts.txtAbout0", range(0xb000, 0xb000 + 279)},
        {retailMenuTextFields[0], range(0x302f, 0x303d)},
        {retailMenuTextFields[2], list(dialogs)},
        {retailMenuTextFields[3], {0x1028}},
        {retailMenuTextFields[4], {0x305a, 0x305d, 0x304d}},
        {retailMenuTextFields[5], {0x3050, 0x3051, 0x3053, 0x3054}},
        {retailMenuTextFields[6], {0x5001}},
        {retailMenuTextFields[7], {0x5000}},
        {retailMenuTextFields[9], list(objectives)},
        {retailMenuTextFields[10], list(titles)},
        {retailMenuTextFields[11], list(titles)},
        {retailMenuTextFields[12], {0x30f7}},
        {retailMenuTextFields[13], {0x5001}},
        {retailMenuTextFields[16], list(warnings)},
    };
    for (int row = 0; row < 8; ++row) {
        constexpr int32_t legend[] = {0x105c, 0x105b, 0x1054, 0x1056, 0x1057, 0x105a, 0x1059, 0x1058};
        cases.push_back({"widgetMapLegend.group.txt" + std::to_string(row), {legend[row]}});
    }
    for (int button = 0; button < 4; ++button)
        cases.push_back({"widgetIGMenu.groupBoutons.btnMenu" + std::to_string(button) + ".text", buttons});
    return cases;
}

struct Measured {
    Ink ink;
    float width, height; // the field's rect from (0, 0), twips
};

Measured measure(Menu& menu, const std::string& path, const std::string& text)
{
    menu.set(path, text.c_str());
    const auto& field = edit(menu.host(), path);
    return {inkOf(field), field.m_def->m_rect.m_x_max, field.m_def->m_rect.m_y_max};
}

std::map<std::string, std::map<std::string, int>> measureAll(const std::filesystem::path& root,
                                                             const std::filesystem::path& saves, bool print)
{
    std::map<std::string, std::map<std::string, int>> larger;
    int measured = 0;
    for (unsigned pack = 0; pack < retailStringPackCount; ++pack) {
        Menu menu(root, saves, pack);
        for (const auto& test : fieldCases(menu.files)) {
            if (test.ids.empty()) throw std::runtime_error(test.path + " has no string to show");
            for (const int32_t id : test.ids) {
                const char* source = menu.strings.getString(static_cast<unsigned>(id));
                require(source != nullptr, test.path + " shows string " + hex(id));
                const auto [ink, width, height] = measure(menu, test.path, std::string(source) + test.suffix);
                ++measured;
                if (ink.empty()) continue;
                // The rect has the 2 pixel margin of the authoring tool on every side: a text inside it is in its field.
                std::string sides;
                if (ink.top < -40 - 10) sides += 'T';
                if (ink.bottom > height + 10) sides += 'B';
                if (ink.left < -40 - 10) sides += 'L';
                if (ink.right > width + 10) sides += 'R';
                if (sides.empty()) continue;
                ++larger[test.path][packName(pack)];
                if (print)
                    std::printf("%s %s %s %s lines %d ink %.1f %.1f %.1f %.1f field %.1f %.1f px\n", test.path.c_str(),
                                packName(pack), hex(id).c_str(), sides.c_str(), ink.lines, ink.left / 20, ink.top / 20,
                                ink.right / 20, ink.bottom / 20, width / 20, height / 20);
            }
        }
    }
    std::cout << measured << " texts measured\n";
    return larger;
}

void writeImage(const std::filesystem::path& path, const Image& image)
{
    BITMAPFILEHEADER file{0x4d42, DWORD(54 + image.bgra.size() * 4), 0, 0, 54};
    BITMAPINFOHEADER info{sizeof info, LONG(image.width), -LONG(image.height), 1, 32, BI_RGB};
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(&file), sizeof file);
    out.write(reinterpret_cast<const char*>(&info), sizeof info);
    out.write(reinterpret_cast<const char*>(image.bgra.data()), std::streamsize(image.bgra.size() * 4));
    if (!out) throw std::runtime_error("Cannot write " + path.string());
}

// The fields with at least one text that is larger than the field, in the original as in the port (measured with the
// retail FreeType's advances and glyph extents: GAMESWF.md). The original draws these texts whole.
const std::set<std::string> largerInOriginal{
    "Texts.txtCutsceneDialog", "Texts.txtCutsceneSkipButton", "Texts.txtMissionCompleted", "Texts.txtMissionObjective",
    "Texts.txtMissionTitle", "widgetAchievement.anim.txtName",
    "widgetAchievements.content.anim.btnScroll.entry0.txtTitle", "widgetCarRepair.txtCash", "widgetCarRepair.txtTitle",
    "widgetConfirm.txtMessage", "widgetHelp.text", "widgetMission.txtObjective", "widgetObjective.text",
    "widgetShop.btnItem0.txtName", "widgetTutoBlock.group.btnScroll.txtContent",
    "widgetTutorial.group.btnScroll.txtContent"};
// One glyph of txtRaceTimer (the Spanish 0x30f7, 48 pixels high) is half a pixel taller in GDI than in FreeType.
const char* const largerInPortOnly = "Texts.txtRaceTimer";

struct Changed {
    int top, bottom = -1, left, right = -1;
};

Changed changed(const Image& with, const Image& without)
{
    Changed out{int(with.height), -1, int(with.width), -1};
    for (int y = 0; y < int(with.height); ++y) {
        for (int x = 0; x < int(with.width); ++x) {
            if (with.bgra[size_t(y) * with.width + x] == without.bgra[size_t(y) * with.width + x]) continue;
            out.top = std::min(out.top, y);
            out.bottom = std::max(out.bottom, y + 1);
            out.left = std::min(out.left, x);
            out.right = std::max(out.right, x + 1);
        }
    }
    return out;
}

// The question of a Confirm dialog as the frame shows it: the rows and columns the text changes. The About page: its
// list's own clip layer still cuts the line that scrolls out at the top.
void questions(const std::filesystem::path& root, const std::filesystem::path& saves,
               const std::filesystem::path& shots, uint32_t frameWidth, uint32_t frameHeight)
{
    const std::string size = "-" + std::to_string(frameWidth) + "x" + std::to_string(frameHeight) + ".bmp";
    for (unsigned pack = 0; pack < retailStringPackCount; ++pack) {
        Menu menu(root, saves, pack);
        RetailMenuFX& fx = menu.host().menuFXStack();
        const auto settle = [&] {
            for (int i = 0; i < 90; ++i) menu.runtime->advance(1000.0 / 30);
        };
        const Image black{frameWidth, frameHeight,
                          std::vector<uint32_t>(size_t(frameWidth) * frameHeight, 0xff000000u)};
        settle();
        // The stage is 480 x 320 over the drawn image.
        const float sx = frameWidth / 480.0f, sy = frameHeight / 320.0f;
        const std::string before = menu.host().currentStateName();
        menu.runtime->menuManager().push("InfoAbout", true);
        settle();
        const Image about = menu.runtime->draw(black);
        if (!shots.empty()) {
            writeImage(shots / (std::string("about-") + packName(pack) + size), about);
        } else {
            float above = 1e9f;
            for (int line = 0; line < 12; ++line) {
                const std::string path = "widgetAbout.anim.btnTexts.txtAbout" + std::to_string(line);
                auto& field = edit(menu.host(), path);
                const Ink ink = inkOf(field);
                if (!ink.empty()) {
                    gameswf::point top;
                    field.get_world_matrix().transform(&top, {ink.left, ink.top});
                    above = std::min(above, top.m_y / 20 * sy);
                }
                menu.set(path, "");
            }
            const Changed shown = changed(about, menu.runtime->draw(black));
            require(shown.bottom > shown.top && float(shown.top) > above + 2,
                    std::string(packName(pack)) + ": the About list clips its first line, which starts at y " +
                        std::to_string(above) + " (shown from " + std::to_string(shown.top) + ")");
        }
        menu.runtime->menuManager().pop(true);
        settle();
        require(menu.host().currentStateName() == before, "the About page was popped");
        retailMenuDialogSetMessage(fx, fx.getState("Confirm"), 0x1021);
        menu.runtime->menuManager().push("Confirm", false);
        settle();
        const std::string path = "widgetConfirm.txtMessage";
        for (const int32_t id : {0x1021, 0x1023, 0x305f}) {
            const std::string text = menu.strings.getString(static_cast<unsigned>(id));
            menu.set(path, "");
            const Image without = menu.runtime->draw(black);
            menu.set(path, text.c_str());
            const Image with = menu.runtime->draw(black);
            if (!shots.empty())
                writeImage(shots / ("confirm-" + hex(id) + "-" + packName(pack) + size), with);
            auto& field = edit(menu.host(), path);
            const Ink ink = inkOf(field);
            gameswf::point a, b;
            field.get_world_matrix().transform(&a, {ink.left, ink.top});
            field.get_world_matrix().transform(&b, {ink.right, ink.bottom});
            const auto [top, bottom, left, right] = changed(with, without);
            if (!shots.empty()) continue;
            const auto near2 = [](float expected, int got) { return std::fabs(expected - float(got)) <= 2.5f; };
            require(near2(a.m_y / 20 * sy, top) && near2(b.m_y / 20 * sy, bottom) && near2(a.m_x / 20 * sx, left) &&
                        near2(b.m_x / 20 * sx, right),
                    std::string(packName(pack)) + " question " + hex(id) + " shows whole: the text covers y " +
                        std::to_string(a.m_y / 20 * sy) + ".." + std::to_string(b.m_y / 20 * sy) + ", the frame shows " +
                        std::to_string(top) + ".." + std::to_string(bottom) + "; x " + std::to_string(a.m_x / 20 * sx) +
                        ".." + std::to_string(b.m_x / 20 * sx) + ", shown " + std::to_string(left) + ".." +
                        std::to_string(right));
        }
    }
}
}

int wmain(int argc, wchar_t** argv)
{
    try {
        std::filesystem::path assets, shots;
        bool list = false;
        for (int i = 1; i < argc; ++i) {
            const std::wstring option = argv[i];
            if (option == L"--list") list = true;
            else if (option == L"--assets" && i + 1 < argc) assets = argv[++i];
            else if (option == L"--shots" && i + 1 < argc) shots = argv[++i];
            else throw std::runtime_error("menu_text_test --assets <directory> [--list] [--shots <directory>]");
        }
        if (assets.empty()) throw std::runtime_error("menu_text_test needs --assets <directory>");
        const auto saves =
            std::filesystem::temp_directory_path() / ("opengangstar_menu_text_saves_" + std::to_string(_getpid()));
        std::filesystem::remove_all(saves);
        std::filesystem::create_directories(saves);
        if (!shots.empty()) {
            for (const uint32_t width : {480u, 569u}) questions(assets, saves, shots, width, 320);
            questions(assets, saves, shots, 1138, 640);
            std::filesystem::remove_all(saves);
            return 0;
        }
        const auto larger = measureAll(assets, saves, list);
        for (const auto& [path, packs] : larger) {
            std::cout << path << ':';
            for (const auto& [pack, count] : packs) std::cout << ' ' << pack << ' ' << count;
            std::cout << '\n';
            require(largerInOriginal.count(path) || path == largerInPortOnly,
                    path + " has a text larger than the field, which the original has not");
        }
        for (const auto& path : largerInOriginal) require(larger.count(path), path + " has a text larger than the field");
        coverage(assets, saves);
        questions(assets, saves, shots, 480, 320);
        questions(assets, saves, shots, 569, 320); // the device screen of an 854 x 480 surface
        std::filesystem::remove_all(saves);
        std::cout << "Menu text checks passed (" << checks << ").\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAILED: " << error.what() << "\n";
        return 1;
    }
}
