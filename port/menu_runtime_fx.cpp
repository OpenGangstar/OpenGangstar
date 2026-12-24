#include "menu_runtime_fx.h"
#include "retail_achievements.h"
#include "retail_libgcc.h"
#include "retail_weapon_shop.h"

#include <array>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <stdexcept>
#include <string>
#include <utility>

// OG-285a: see menu_runtime_fx.h. Every body below was read from the ARM ELF at the address its
// comment names; "unported" slots throw RetailMenuError naming the override.

namespace {
constexpr uint32_t menuStateBase = 0x68;   // sizeof(MenuState): the Menus:: fields start here
constexpr uint32_t menuWidgetBase = 0x14;  // sizeof(MenuWidget): the Widgets:: fields start here

const char* slotName(int32_t slot, bool state)
{
    if (state) {
        switch (slot) {
        case 0x8: return "Create";
        case 0xc: return "Show";
        case 0x10: return "Hide";
        case 0x14: return "GotFocus";
        case 0x18: return "LostFocus";
        case 0x1c: return "Update";
        case 0x20: return "Update(int)";
        case 0x24: return "OnEvent";
        case 0x28: return "OnFSCommand";
        case 0x2c: return "CanHandleEvent";
        case 0x30: return "UpdateLocalization";
        case 0x34: return "Notify";
        case 0x38: return "IsModal";
        default: return "slot";
        }
    }
    switch (slot) {
    case 0x0: return "AutoHide";
    case 0x4: return "Show";
    case 0x8: return "Hide";
    case 0xc: return "Enable";
    case 0x10: return "Disable";
    case 0x14: return "OnEvent";
    case 0x18: return "UpdateLocalization";
    default: return "slot";
    }
}

std::string hex(uint32_t value)
{
    char text[16];
    std::snprintf(text, sizeof text, "0x%x", value);
    return text;
}

void checkField(uint32_t offset, uint32_t width, uint32_t base, uint32_t size, const char* className)
{
    if (offset < base || offset + width > size)
        throw RetailMenuError(std::string(className) + " has no field at +" + hex(offset) + " (fields +" + hex(base) +
                              "..+" + hex(size) + ")");
}

int32_t readWord(const std::vector<uint8_t>& fields, uint32_t offset)
{
    int32_t value;
    std::memcpy(&value, fields.data() + offset, sizeof value);
    return value;
}

void writeWord(std::vector<uint8_t>& fields, uint32_t offset, int32_t value)
{
    std::memcpy(fields.data() + offset, &value, sizeof value);
}

int32_t floatBits(float value)
{
    int32_t bits;
    std::memcpy(&bits, &value, sizeof bits);
    return bits;
}

// gameswf::array<int>::remove(int) 0x2e9529: a one-element array is resize(0); otherwise the tail
// moves down. The constructors remove the first entry equal to the value (none: no change).
void removeFirst(std::vector<int32_t>& list, int32_t value)
{
    for (size_t i = 0; i < list.size(); ++i) {
        if (list[i] != value) continue;
        if (list.size() == 1) list.clear();
        else list.erase(list.begin() + static_cast<std::ptrdiff_t>(i));
        return;
    }
}

// Menus::InfoHelp's six (title, first page, end page) entries at 0x41a654: the constructor 0x2e8031's page count and
// Menus::InfoHelp::Notify 0x2eaa05's page walk (OG-481 review: one table for both).
constexpr int32_t helpEntries[6][3] = {{0x1061, 0x1062, 0x1063}, {0x1064, 0x1065, 0x1068}, {0x1069, 0x106a, 0x106d},
                                       {0x106e, 0x106f, 0x1070}, {0x1071, 0x1072, 0x1074}, {0x107b, 0x107c, 0x107d}};

// Menus::OptionGameSettings::OptionGameSettings 0x2e80e5: ResStream("./ScriptChapterStartup.array"),
// DataStream big-endian (endian 1), ReadInt count, then count ReadInt stored from +0x88.
std::vector<int32_t> chapterStartups(RetailMenuFXHost& host)
{
    const auto bytes = host.resource("ScriptChapterStartup.array");
    if (!bytes)
        throw RetailMenuError("Menus::OptionGameSettings::OptionGameSettings 0x2e80e5 reads ./ScriptChapterStartup.array, "
                              "which is missing (ResStream 0x34ef95).");
    size_t at = 0;
    const auto readInt = [&] {
        if (at + 4 > bytes->size())
            throw RetailMenuError("Menus::OptionGameSettings::OptionGameSettings 0x2e80e5: DataStream::ReadInt 0x34e961 "
                                  "past the end of ./ScriptChapterStartup.array.");
        const auto* b = bytes->data() + at;
        at += 4;
        return static_cast<int32_t>((uint32_t{b[0]} << 24) | (uint32_t{b[1]} << 16) | (uint32_t{b[2]} << 8) | b[3]);
    };
    const int32_t count = readInt();
    std::vector<int32_t> values;
    for (int32_t i = 0; i < count; ++i) values.push_back(readInt());
    return values;
}
} // namespace

int32_t RetailMenuState::infoHelpPages = 0;

// ---------------------------------------------------------------- tables

const std::vector<RetailMenuWidget::Kind>& retailMenuWidgetKinds()
{
    // MenuManager::setup 0x2e5904..0x2e5b0a: slot, class, MenuWidget(name), operator new size, and the
    // vtable slots the class overrides that are not ported (vtables 0x4a9868..0x4a9d20). The Show
    // overrides of Mission, Money, Arrows, ContentBox, Title and BackgroundInGame only call
    // MenuWidget::Show; Controls::Show, Dialog::Show, Tutorial::Show, BlockingTutorial::Show and
    // Achievement::AutoHide are ported (RetailMenuWidget::show / autoHide).
    static const std::vector<RetailMenuWidget::Kind> kinds{
        // OG-398: Widgets::MainMenu::OnEvent 0x2ef9fd and UpdateLocalization 0x2ed389 are ported.
        {"Widgets::MainMenu", "widgetMainMenu", 0x38, {}},
        // OG-395: Widgets::IGMenu::Show 0x2ed005, Disable 0x2ef065, OnEvent 0x2edd6d and UpdateLocalization 0x2edc7d are
        // ported.
        {"Widgets::IGMenu", "widgetIGMenu", 0x4c, {}},
        // OG-478: Widgets::Objective::Show 0x2ecf79, OnEvent 0x2ef901 and UpdateLocalization 0x2edc1d are ported.
        {"Widgets::Objective", "widgetObjective", 0x1c, {}},
        // OG-483: Widgets::Shop::OnEvent 0x2ed17d and UpdateLocalization 0x2ed6bd are ported.
        {"Widgets::Shop", "widgetShop", 0x4c, {}},
        // OG-478: Widgets::MapLegend::Show 0x2ecf0d, OnEvent 0x2ed299 and UpdateLocalization 0x2edb61 are ported.
        {"Widgets::MapLegend", "widgetMapLegend", 0x38, {}},
        // OG-481: Widgets::Corruption::OnEvent 0x2ed139 and UpdateLocalization 0x2ef0b1 are ported.
        {"Widgets::Corruption", "widgetCorruption", 0x18, {}},
        // OG-479: Widgets::Mission::OnEvent 0x2ed215 and UpdateLocalization 0x2ed8ad are ported.
        {"Widgets::Mission", "widgetMission", 0x18, {}},
        // OG-395: Widgets::Volumes::Show 0x2f01c5, Hide 0x2ecd99 and UpdateLocalization 0x2ef415 are ported.
        {"Widgets::Volumes", "widgetVolumes", 0x18, {}},
        // OG-479: Widgets::Controls::OnEvent 0x2efda5 and UpdateLocalization 0x2ee6ed are ported.
        {"Widgets::Controls", "widgetControls", 0x1c, {}},
        // OG-398: Widgets::Language::Show 0x2ed6a1, OnEvent 0x2efc31 and UpdateLocalization 0x2ed615 are ported.
        {"Widgets::Language", "widgetLanguage", 0x18, {}},
        // OG-483: Widgets::Achievement::UpdateLocalization 0x2ede5d is ported. OG-401: so are SetTitle 0x2ebe79 and
        // SetIcon 0x2ecbbd, and ScriptManager::update's popup (retailMenuScriptShowAchievement) that shows the widget.
        {"Widgets::Achievement", "widgetAchievement", 0x18, {}},
        // OG-479: Widgets::Achievements::Show 0x2ece59, Enable 0x2ed10d, Disable 0x2ef01d, OnEvent 0x2eeda1 and
        // UpdateLocalization 0x2ee489 are ported.
        {"Widgets::Achievements", "widgetAchievements", 0x90, {}},
        // OG-481: Widgets::Statistics::Show 0x2ee409, Enable 0x2ed0f1, Disable 0x2eeff9, OnEvent 0x2eec15 and
        // UpdateLocalization 0x2ee2c1, Widgets::Help::UpdateLocalization 0x2ed541 and Widgets::About::Show 0x2ece95,
        // Enable 0x2ed11d, Disable 0x2ef041, OnEvent 0x2ee811 and UpdateLocalization 0x2ed459 are ported.
        {"Widgets::Statistics", "widgetStatistics", 0x164, {}},
        {"Widgets::Help", "widgetHelp", 0x18, {}},
        {"Widgets::About", "widgetAbout", 0x58, {}},
        // OG-479: Widgets::Title::UpdateLocalization 0x2ec0dd is ported.
        {"Widgets::Title", "widgetTitle", 0x18, {}},
        // OG-481: Widgets::Money::UpdateLocalization 0x2edaf1 is ported.
        {"Widgets::Money", "widgetMoney", 0x14, {}},
        {"Widgets::ContentBox", "widgetContentBox", 0x14, {}},
        // OG-479: Widgets::Arrows::OnEvent 0x2f0249 and UpdateLocalization 0x2ecc15 are ported.
        {"Widgets::Arrows", "widgetArrows", 0x1c, {}},
        {"Widgets::BackgroundInGame", "widgetBG", 0x14, {}},
        {"Widgets::BackgroundMainMenu", "widgetBGMain", 0x14, {}},
        // OG-388: Widgets::Confirm::UpdateLocalization 0x2edec1, Widgets::ConfirmPayment::UpdateLocalization 0x2edfbd
        // and Widgets::BlockingTutorial::UpdateLocalization 0x2ef8c5 are ported. OG-392: Widgets::Dialog::OnEvent
        // 0x2ee061 (Confirm / ConfirmPayment), Widgets::BlockingTutorial::OnEvent 0x2eebc5 and Widgets::Volumes::OnEvent
        // 0x2eff19 are ported.
        {"Widgets::Confirm", "widgetConfirm", 0x1c, {}},
        {"MenuWidget", "widgetCarRepair", 0x14, {}},
        // OG-342: Widgets::Tutorial::OnEvent 0x2ee979 and UpdateLocalization 0x2ef6f5 are ported.
        {"Widgets::Tutorial", "widgetTutorial", 0x28, {}},
        {"Widgets::BlockingTutorial", "widgetTutoBlock", 0x28, {}},
        {"MenuWidget", "widgetSplash", 0x14, {}},
        // OG-479: Widgets::GameSetting::OnEvent 0x2efafd and UpdateLocalization 0x2ed575 are ported.
        {"Widgets::GameSetting", "widgetGameSetting", 0x1c, {}},
        {"Widgets::BlackBox", "widgetBlackBox", 0x18, {}},
        {"Widgets::ConfirmPayment", "widgetConfirm", 0x20, {}},
        {"MenuWidget", "widgetRetroEffect", 0x14, {}},
        // OG-483: Widgets::DemoBuy is shown only by the "DemoBuy" menu state GSUpsell::ctor 0x2e3ac1 pushes, and nothing
        // constructs GSUpsell in this library (its vtable GOT slot +0x43dc is read only by GSUpsell::GSUpsell 0x2e3b05
        // and the two destructors; no StateMachine::pushState / switchState<GSUpsell> exists), so MenuManager::setup
        // registers no "DemoBuy" state: its two slots stay unported (unreachable in the supported retail build).
        {"Widgets::DemoBuy", "widgetBuy", 0x14,
         {{0x14, "Widgets::DemoBuy::OnEvent", 0x2ed1c5}, {0x18, "Widgets::DemoBuy::UpdateLocalization", 0x2ed809}}},
        {"Widgets::BackgroundDemoBuy", "widgetBGMain", 0x14, {}},
    };
    return kinds;
}

const std::vector<RetailMenuState::Kind>& retailMenuStateKinds()
{
    // MenuManager::setup 0x2e5b70..0x2e5dc8: the RegisterState order, the operator new sizes, the
    // widget list the base constructor chain appends to +0x54 (InGameMenu {0x1b, 1}, Infos / Options /
    // Services {0x11, 0x13}; the removes of InGameCarRental / InGameWeaponShop / BlockingTutorial /
    // ConfirmPayment run in RetailMenuState::RetailMenuState), and the overrides of MenuState's slots (vtables 0x4a8fc0..0x4a97e8) that are not
    // ported. Menus::Confirm::IsModal 0x2e7349 (returns 1) is ported as `modal`; Menus::Map::OnEvent
    // 0x2e8639 is ported in RetailMenuState::onEvent. OG-388: Menus::Confirm::GotFocus 0x2e8899, Menus::Dialog::LostFocus
    // 0x2e92b1 and Menus::Confirm::Notify 0x2e7591 (the vt+0x14 / +0x18 / +0x34 of Confirm 0x4a9050, ConfirmPayment
    // 0x4a9008, CarRepair 0x4a97e8 and CopBribe 0x4a97a0) and Menus::BlockingTutorial::GotFocus 0x2e9229 / LostFocus
    // 0x2e94b9 / Notify 0x2ea3b9 (vtable 0x4a9680) are ported in RetailMenuState.
    // OG-395: Menus::OptionVolumes::GotFocus 0x2e8cc1 / LostFocus 0x2e8c95 / Notify 0x2eb085, Menus::InGameMenu::LostFocus
    // 0x2e9309 (OptionControls / OptionLanguage / InfoAbout / InfoStatistics vt+0x18) and Menus::Options::Notify 0x2eab95
    // (OptionControls / OptionLanguage vt+0x34) are ported in RetailMenuState.
    using O = RetailMenuState::Override;
    // OG-479: Menus::Infos::Update 0x2eab21 (InfoHelp / InfoAbout / InfoAchievements / InfoStatistics vt+0x1c) and
    // Menus::Infos::Notify 0x2ea7f5 (InfoAbout / InfoStatistics vt+0x34) are ported in RetailMenuState, with
    // Menus::ServiceMissions::GotFocus 0x2e8fe9 / LostFocus 0x2e92c9 / Notify 0x2eb9dd, Menus::OptionControls::GotFocus
    // 0x2e8c65, Menus::OptionGameSettings::GotFocus 0x2e8b75 / LostFocus 0x2e93ad / Notify 0x2eac65 and
    // Menus::InfoAchievements::GotFocus 0x2e89c1 / LostFocus 0x2e9335 / OnFSCommand 0x2e7a25 / Notify 0x2ea925.
    static const std::vector<RetailMenuState::Kind> kinds{
        // OG-398: Menus::MainMenu::GotFocus 0x2e87f5, LostFocus 0x2e9285, Update 0x2ea699 and Notify 0x2ea479 are
        // ported in RetailMenuState.
        {"Menus::MainMenu", "MainMenu", 0x6c, {0, 0x14}, {}},
        // OG-398: Menus::Map::Notify 0x2e78ad is ported in RetailMenuState. OG-478: so are Menus::Map::GotFocus
        // 0x2e90cd, LostFocus 0x2e92f5 and Update 0x2ebb31.
        {"Menus::Map", "Map", 0x70, {0x1b, 1, 2, 4}, {}},
        {"Menus::ServiceMissions", "ServiceMissions", 0x68, {0x1b, 1, 0x11, 0x13, 6, 0x12, 0xf}, {}},
        // OG-483: Menus::ServiceWeaponShop GotFocus 0x2e8f0d, LostFocus 0x2e9461, Update 0x2eb45d, Notify 0x2eb921 and
        // Refresh 0x2e7ac5, Menus::ServiceCarRental GotFocus 0x2e8e31, LostFocus 0x2e9435, Update 0x2eb12d and Notify
        // 0x2eb761 are ported.
        {"Menus::ServiceWeaponShop", "ServiceWeaponShop", 0x74, {0x1b, 1, 0x11, 0x13, 0x11, 0x10, 3, 0x12}, {}},
        {"Menus::ServiceCarRental", "ServiceCarRental", 0x70, {0x1b, 1, 0x11, 0x13, 0x10, 3, 0x12}, {}},
        // OG-481: Menus::ServiceCorruption::GotFocus 0x2e8dc9 / LostFocus 0x2e9409 / Notify 0x2eb6a9 are ported.
        {"Menus::ServiceCorruption", "ServiceCorruption", 0x68, {0x1b, 1, 0x11, 0x13, 0x10, 5}, {}},
        {"Menus::OptionVolumes", "OptionVolumes", 0x6c, {0x1b, 1, 0x11, 0x13, 7}, {}},
        {"Menus::OptionControls", "OptionControls", 0x68, {0x1b, 1, 0x11, 0x13, 8}, {}},
        // OG-398: Menus::OptionLanguage::GotFocus 0x2e8c15 is ported in RetailMenuState.
        {"Menus::OptionLanguage", "OptionLanguage", 0x68, {0x1b, 1, 0x11, 0x13, 9}, {}},
        {"Menus::OptionGameSettings", "OptionGameSettings", 0xa0, {0x1b, 1, 0x11, 0x13, 0x12, 0x1a}, {}},
        // OG-481: Menus::InfoHelp::GotFocus 0x2e8a55 / LostFocus 0x2e9381 / Notify 0x2eaa05, Menus::InfoAbout::GotFocus
        // 0x2e8a25 / OnFSCommand 0x2e7a75 and Menus::InfoStatistics::GotFocus 0x2e8991 / OnFSCommand 0x2e79d5 are ported
        // in RetailMenuState.
        {"Menus::InfoHelp", "InfoHelp", 0x6c, {0x1b, 1, 0x11, 0x13, 0x12, 0xf, 0xd}, {}},
        {"Menus::InfoAbout", "InfoAbout", 0x6c, {0x1b, 1, 0x11, 0x13, 0xe}, {}},
        {"Menus::InfoAchievements", "InfoAchievements", 0x6c, {0x1b, 1, 0x11, 0x13, 0xb, 0x12, 0xf}, {}},
        {"Menus::InfoStatistics", "InfoStatistics", 0x6c, {0x1b, 1, 0x11, 0x13, 0xc}, {}},
        {"Menus::Confirm", "Confirm", 0x70, {0x15}, {}, true},
        // OG-401: Menus::Achievement::Show 0x2ea2e5, GotFocus 0x2e91fd, LostFocus 0x2e948d and Update 0x2e7659 are ported
        // in RetailMenuState. No original code pushes "Achievement" (ScriptManager::update 0x33f86e only getState()s it
        // for SetAchievement), so they run only when a caller pushes it.
        {"Menus::Achievement", "Achievement", 0x6c, {0xa}, {}},
        {"Menus::BlockingTutorial", "BlockingTutorial", 0x68, {0x17}, {}},
        // OG-342: Menus::Tutorial::Show 0x2ea435 (also BlockingTutorial's vt+0xc), GotFocus 0x2e9255,
        // LostFocus 0x2e94e5 and Notify 0x2ea33d are ported in RetailMenuState.
        {"Menus::Tutorial", "Tutorial", 0x68, {0x17}, {}},
        // OG-483: Menus::InGameWeaponShop::Hide 0x2e86dd / GotFocus 0x2e8fb5 and Menus::InGameCarRental::Hide 0x2e86bd /
        // GotFocus 0x2e8ed9 are ported (their other slots are the Service shops').
        {"Menus::InGameWeaponShop", "InGameWeaponShop", 0x74, {0x1b, 1, 0x11, 0x13, 0x11, 0x10, 3, 0x12}, {}},
        {"Menus::InGameCarRental", "InGameCarRental", 0x70, {0x1b, 1, 0x11, 0x13, 0x10, 3, 0x12}, {}},
        {"Menus::CarRepair", "CarRepair", 0x70, {0x15}, {}, true},
        {"Menus::CopBribe", "CopBribe", 0x70, {0x15}, {}, true},
        {"Menus::Splash", "Splash", 0x68, {0x19}, {}},
    };
    return kinds;
}

namespace {
// OG-481
// A character pointer field of a widget (references), stored by its constructor or Show.
RetailFxRef widgetReference(const RetailMenuWidget& widget, uint32_t offset)
{
    for (const auto& [at, ref] : widget.references)
        if (at == offset) return ref;
    return nullptr;
}

void setWidgetReference(RetailMenuWidget& widget, uint32_t offset, RetailFxRef ref)
{
    for (auto& [at, stored] : widget.references)
        if (at == offset) {
            stored = ref;
            return;
        }
    widget.references.emplace_back(offset, ref);
}

// The +0x24 anim of Widgets::Statistics / Widgets::About, called through (vt+0x8c / vt+0x12c) without a NULL test.
RetailFxRef requiredAnim(const RetailMenuWidget& widget, const char* site)
{
    const RetailFxRef anim = widgetReference(widget, 0x24);
    if (!anim)
        throw RetailMenuError(std::string(site) + ": +0x24 (the " + widget.kind.character + " anim) is NULL and the "
                              "original calls its gameswf::character vtable.");
    return anim;
}
} // namespace

// ---------------------------------------------------------------- MenuWidget

RetailMenuWidget::RetailMenuWidget(RetailMenuFX& menu, const Kind& kind)
    : kind(kind), menu(menu), fields(kind.size, 0)
{
    // MenuWidget::MenuWidget 0x2ec3d1: +0x8 = MenuManager +0xbc, +0xc = NULL, +0x10 = 0, +0x11 = 1,
    // +0x4 = RenderFX::Find(name); a found character is hidden (vt+0x144 with +0x10).
    character = menu.host.find(kind.character);
    if (character) menu.host.setVisible(character, visible);

    const std::string cls = kind.className;
    if (cls == "Widgets::MainMenu") { // 0x2ec429
        setWord(0x34, 4);
        setWord(0x14, -1);
        setByte(0x18, 1);
        for (uint32_t at = 0x1c; at != 0x34; at += 8) {
            setWord(at, -1);
            setByte(at + 4, 1);
        }
        menu.setVisible("widgetMainMenu.btnTwitter", false);
        menu.setVisible("widgetMainMenu.DoubleOption", false);
    } else if (cls == "Widgets::IGMenu") { // 0x2ec8b1
        setWord(0x44, 5);
        setWord(0x3c, -1);
        setWord(0x40, -1);
        setWord(0x14, -1);
        setByte(0x18, 1);
        for (uint32_t at = 0x1c; at != 0x3c; at += 8) {
            setWord(at, -1);
            setByte(at + 4, 1);
        }
    } else if (cls == "Widgets::Objective") { // 0x2ec879
        setWord(0x14, -1);
        setByte(0x18, 0);
    } else if (cls == "Widgets::Shop") { // 0x2eef45
        for (uint32_t at = 0x14; at != 0x44; at += 0xc) {
            setWord(at, -1);
            setWord(at + 4, 0);
            setWord(at + 8, 0);
        }
        setWord(0x44, -1);
        setWord(0x48, 0x103b);
    } else if (cls == "Widgets::MapLegend") { // 0x2ec821
        setByte(0x34, 0);
        const int32_t ids[] = {0x105c, 0x105b, 0x1054, 0x1056, 0x1057, 0x105a, 0x1059, 0x1058};
        for (uint32_t i = 0; i < 8; ++i) setWord(0x14 + 4 * i, ids[i]);
    } else if (cls == "Widgets::Corruption" || cls == "Widgets::Mission" || cls == "Widgets::Language" ||
               cls == "Widgets::BlackBox") {
        setWord(0x14, 0);
    } else if (cls == "Widgets::Volumes") { // 0x2ec705
        setWord(0x14, -2);
    } else if (cls == "Widgets::Controls" || cls == "Widgets::GameSetting") { // 0x2ec6d1 / 0x2ec63d
        setWord(0x14, -1);
        setWord(0x18, -1);
    } else if (cls == "Widgets::Achievement" || cls == "Widgets::Help" || cls == "Widgets::Title") {
        setWord(0x14, -1);
    } else if (cls == "Widgets::Achievements") { // 0x2ec505
        setWord(0x14, 0);
        setWord(0x1c, 0);
        setWord(0x20, 0);
        setWord(0x18, -1);
        setWord(0x24, -1);
        setWord(0x8c, 0);
        const RetailFxRef anim = menu.host.find("widgetAchievements.content.anim");
        references.emplace_back(0x28, anim);
        menu.gotoFrame(anim, 0, false);
    } else if (cls == "Widgets::Statistics") { // 0x2ec49d
        setWord(0x14, 0);
        setWord(0x18, -1);
        setWord(0x1c, 0);
        setWord(0x20, 0);
        setWord(0x60, 0);
        std::memset(fields.data() + 0x64, 0, 0x100);
        const RetailFxRef anim = menu.host.find("widgetStatistics.anim");
        references.emplace_back(0x24, anim);
        menu.gotoFrame(anim, 0, false);
    } else if (cls == "Widgets::About") { // 0x2ec565
        setWord(0x14, 0);
        setWord(0x1c, 0);
        setWord(0x18, -1);
        setWord(0x20, 0);
        setWord(0x24, 0);
        for (uint32_t i = 0; i < 12; ++i) {
            char name[16];
            std::snprintf(name, sizeof name, "txtAbout%u", i);
            references.emplace_back(0x28 + 4 * i, menu.host.find(name));
        }
    } else if (cls == "Widgets::Arrows") { // 0x2ec7ed
        setWord(0x14, 0);
        setWord(0x18, 0);
    } else if (cls == "Widgets::Tutorial" || cls == "Widgets::BlockingTutorial") { // 0x2ec9e5
        setWord(0x14, -1);
        setWord(0x18, 0);
        setWord(0x1c, 0);
        setByte(0x20, 0);
        setWord(0x24, 0);
    } else if (cls == "Widgets::ConfirmPayment") { // 0x2ec981
        setWord(0x1c, 0);
    }
    // Dialog, Confirm, ContentBox, Money, DemoBuy and the Background widgets only set their vtable.
}

const RetailMenuWidget::Override* RetailMenuWidget::overridden(int32_t slot) const
{
    for (const auto& entry : kind.overrides)
        if (entry.slot == slot) return &entry;
    return nullptr;
}

void RetailMenuWidget::unported(int32_t slot) const
{
    const auto* entry = overridden(slot);
    throw RetailMenuError(std::string(kind.className) + " vt+" + hex(static_cast<uint32_t>(slot)) + " " +
                          slotName(slot, false) + ": " + entry->symbol + " " + hex(entry->address) +
                          " has no native owner (the Widgets:: overrides are not ported).");
}

int32_t RetailMenuWidget::word(uint32_t offset) const
{
    checkField(offset, 4, menuWidgetBase, kind.size, kind.className);
    return readWord(fields, offset);
}

void RetailMenuWidget::setWord(uint32_t offset, int32_t value)
{
    checkField(offset, 4, menuWidgetBase, kind.size, kind.className);
    writeWord(fields, offset, value);
}

uint8_t RetailMenuWidget::byte(uint32_t offset) const
{
    checkField(offset, 1, menuWidgetBase, kind.size, kind.className);
    return fields[offset];
}

void RetailMenuWidget::setByte(uint32_t offset, uint8_t value)
{
    checkField(offset, 1, menuWidgetBase, kind.size, kind.className);
    fields[offset] = value;
}

// Widgets::Achievement::AutoHide 0x2ebe7d returns 0; MenuWidget::AutoHide 0x2ebe39 returns 1.
bool RetailMenuWidget::autoHide()
{
    if (overridden(0x0)) unported(0x0);
    return std::strcmp(kind.className, "Widgets::Achievement") != 0;
}

// MenuWidget::Show 0x2ece21: +0x10 = 1, character vt+0x144(true), RenderFX::PlayAnim(character, "show").
void RetailMenuWidget::baseShow()
{
    visible = true;
    if (!character)
        throw RetailMenuError(std::string("MenuWidget::Show 0x2ece21 of ") + kind.className + " (" + kind.character +
                              "): the character is NULL (the original calls its vt+0x144).");
    menu.host.setVisible(character, true);
    menu.renderFX.playAnim(character, "show");
}

void RetailMenuWidget::show()
{
    if (overridden(0x4)) unported(0x4);
    const std::string cls = kind.className;
    if (cls == "Widgets::Volumes") {
        volumesShow();
        return;
    }
    if (cls == "Widgets::Objective") {
        objectiveShow(); // OG-478: its MenuWidget::Show is the first call there
        return;
    }
    if (cls == "Widgets::MapLegend") {
        mapLegendShow();
        return;
    }
    if (cls == "Widgets::Achievements") {
        achievementsShow(); // OG-479: Widgets::Achievements::Show 0x2ece59
        return;
    }
    if (cls == "Widgets::Statistics") {
        statisticsShow(); // OG-481: Widgets::Statistics::Show 0x2ee409
        return;
    }
    if (cls == "Widgets::About") {
        aboutShow(); // OG-481: Widgets::About::Show 0x2ece95
        return;
    }
    baseShow();
    if (cls == "Widgets::IGMenu") {
        igMenuShowButtons(); // OG-395: Widgets::IGMenu::Show 0x2ed005: MenuWidget::Show, then ShowButtons 0x2ec33d
    } else if (cls == "Widgets::Language") {
        // OG-398: Widgets::Language::Show 0x2ed6a1: MenuWidget::Show, +0x14 = Application +0x44 StringManager +0x4 (the
        // current pack, 0x2ed6b0), then this vt+0x18 (Widgets::Language::UpdateLocalization 0x2ed615).
        setWord(0x14, menu.manager.renderFx().currentPack());
        updateLocalization();
    } else if (cls == "Widgets::Controls") {
        updateLocalization(); // Widgets::Controls::Show 0x2eced5: vt+0x18 after MenuWidget::Show
    } else if (cls == "Widgets::Confirm" || cls == "Widgets::ConfirmPayment") {
        setWord(0x18, -1); // Widgets::Dialog::Show 0x2ed015
    } else if (cls == "Widgets::Tutorial" || cls == "Widgets::BlockingTutorial") {
        // Widgets::Tutorial::Show 0x2ed025: PlayAnim(character, "show") again, +0x20 = 0, +0x14 = -1,
        // +0x18 = +0x1c = 0.
        menu.renderFX.playAnim(character, "show");
        setByte(0x20, 0);
        setWord(0x14, -1);
        setWord(0x18, 0);
        setWord(0x1c, 0);
        // Widgets::BlockingTutorial::Show 0x2ed061: then SetVisible("widgetTutoBlock.group.btnClose", false).
        if (cls == "Widgets::BlockingTutorial") menu.setVisible("widgetTutoBlock.group.btnClose", false);
    }
}

// MenuWidget::Hide 0x2ecd5d: +0x10 = 0; unless (animate && PlayAnim(character, "hide")) the character
// is hidden (vt+0x144 with +0x10).
void RetailMenuWidget::baseHide(bool animate)
{
    visible = false;
    if (animate && menu.renderFX.playAnim(character, "hide")) return;
    if (!character)
        throw RetailMenuError(std::string("MenuWidget::Hide 0x2ecd5d of ") + kind.className + " (" + kind.character +
                              "): the character is NULL (the original calls its vt+0x144).");
    menu.host.setVisible(character, visible);
}

void RetailMenuWidget::hide(bool animate)
{
    if (overridden(0x8)) unported(0x8);
    if (std::strcmp(kind.className, "Widgets::Volumes") == 0) {
        volumesHide(animate);
        return;
    }
    baseHide(animate);
}

// MenuWidget::Enable 0x2ed0ad: RenderFX::SetEnabled(true) on FindCharacters(character, "btn", 1); +0x11 = 1.
void RetailMenuWidget::enable()
{
    if (overridden(0xc)) unported(0xc);
    for (const auto button : menu.fx.findCharacters(character, "btn", 1)) menu.renderFX.setEnabled(button, true);
    enabled = true;
    // OG-479: Widgets::Achievements::Enable 0x2ed10d: MenuWidget::Enable, then Reset 0x2ec3b5.
    if (std::strcmp(kind.className, "Widgets::Achievements") == 0) achievementsReset();
    // OG-481: Widgets::Statistics::Enable 0x2ed0f1: MenuWidget::Enable, +0x14 = +0x60, GotoFrame(+0x24, 0, true).
    // Widgets::About::Enable 0x2ed11d: MenuWidget::Enable, +0x14 = 0, GotoFrame(+0x24, 0, true).
    if (std::strcmp(kind.className, "Widgets::Statistics") == 0) {
        setWord(0x14, word(0x60));
        menu.gotoFrame(widgetReference(*this, 0x24), 0, true);
    } else if (std::strcmp(kind.className, "Widgets::About") == 0) {
        setWord(0x14, 0);
        menu.gotoFrame(widgetReference(*this, 0x24), 0, true);
    }
}

// MenuWidget::Disable 0x2eef95: SetEnabled(false) on each visible FindCharacters(character, "btn", 2); +0x11 = 0.
void RetailMenuWidget::disable()
{
    if (overridden(0x10)) unported(0x10);
    for (const auto button : menu.fx.findCharacters(character, "btn", 2))
        if (menu.host.visible(button)) menu.renderFX.setEnabled(button, false);
    enabled = false;
    // OG-395: Widgets::IGMenu::Disable 0x2ef065: MenuWidget::Disable, then
    // MenuManager::setMenuFXText("widgetIGMenu.btnBack.text" 0x41af34, getString(+0x40), true, false) 0x2e462c.
    if (std::strcmp(kind.className, "Widgets::IGMenu") == 0) igMenuBackText("Widgets::IGMenu::Disable 0x2ef065");
    // OG-479: Widgets::Achievements::Disable 0x2ef01d: MenuWidget::Disable, then the anim's frame is kept.
    if (std::strcmp(kind.className, "Widgets::Achievements") == 0) achievementsDisable();
    // OG-481: Widgets::Statistics::Disable 0x2eeff9 and Widgets::About::Disable 0x2ef041: MenuWidget::Disable, +0x20 =
    // +0x24 vt+0x12c get_current_frame, GotoFrame(+0x24, +0x20, false).
    if (std::strcmp(kind.className, "Widgets::Statistics") == 0 || std::strcmp(kind.className, "Widgets::About") == 0) {
        const RetailFxRef anim = requiredAnim(*this, std::strcmp(kind.className, "Widgets::About") == 0
                                                         ? "Widgets::About::Disable 0x2ef041"
                                                         : "Widgets::Statistics::Disable 0x2eeff9");
        setWord(0x20, menu.fx.currentFrame(anim));
        menu.gotoFrame(anim, word(0x20), false);
    }
}

// MenuWidget::OnEvent 0x2ebe41 and UpdateLocalization 0x2ebe45 do nothing.
void RetailMenuWidget::onEvent(RetailFxEvent& event)
{
    if (overridden(0x14)) unported(0x14);
    const std::string cls = kind.className;
    if (cls == "Widgets::Tutorial") {
        tutorialOnEvent(event);
    } else if (cls == "Widgets::BlockingTutorial") {
        blockingTutorialOnEvent(event);
    } else if (cls == "Widgets::Confirm" || cls == "Widgets::ConfirmPayment") {
        dialogOnEvent(event); // both classes' vt+0x14 is Widgets::Dialog::OnEvent 0x2ee061
    } else if (cls == "Widgets::Volumes") {
        volumesOnEvent(event);
    } else if (cls == "Widgets::IGMenu") {
        igMenuOnEvent(event);
    } else if (cls == "Widgets::MainMenu") {
        mainMenuOnEvent(event);
    } else if (cls == "Widgets::Language") {
        languageOnEvent(event);
    } else if (cls == "Widgets::Objective") {
        objectiveOnEvent(event);
    } else if (cls == "Widgets::MapLegend") {
        mapLegendOnEvent(event);
    } else if (cls == "Widgets::Arrows") {
        arrowsOnEvent(event); // OG-479
    } else if (cls == "Widgets::Mission") {
        missionOnEvent(event);
    } else if (cls == "Widgets::Controls") {
        controlsOnEvent(event);
    } else if (cls == "Widgets::GameSetting") {
        gameSettingOnEvent(event);
    } else if (cls == "Widgets::Achievements") {
        achievementsOnEvent(event);
    } else if (cls == "Widgets::Corruption") {
        corruptionOnEvent(event); // OG-481
    } else if (cls == "Widgets::Shop") {
        shopOnEvent(event); // OG-483
    } else if (cls == "Widgets::Statistics") {
        // OG-481: Widgets::Statistics::OnEvent 0x2eec15 ("btnScroll" 0x41b2d0, 36 frames a row, count + 4 rows).
        if (event.name == "btnScroll") {
            const int32_t count = word(0x60);
            scrollOnEvent(event, "btnScroll", requiredAnim(*this, "Widgets::Statistics::OnEvent 0x2eec15"), 36,
                          count + 4, count == 0, true);
        }
    } else if (cls == "Widgets::About") {
        // OG-481: Widgets::About::OnEvent 0x2ee811 ("btnTexts" 0x41b2c4, 20 frames a row, 280 rows).
        if (event.name == "btnTexts")
            scrollOnEvent(event, "btnTexts", requiredAnim(*this, "Widgets::About::OnEvent 0x2ee811"), 20, 280, false,
                          false);
    }
}

// OG-392: Widgets::Dialog::OnEvent 0x2ee061 (vt+0x14 of Widgets::Confirm and Widgets::ConfirmPayment; event +0x0
// character, +0x4 name, +0x8 type, +0x24 handled). MenuWidget::OnEvent 0x2ebe41 (nothing), then for a release
// (type 6) only:
//   sprintf(buf[0x80], "%s%s" 0x419e70, the +0x4 character's +0x88 tu_string name, ".btn" 0x41b010);
//   strstr(RenderFX::Event::GetCharacterPath 0x2e76e9, buf) == GetCharacterPath (the event path starts with
//   "<widget>.btn"); then the event name is matched with strcmp, in this order, against btnOk 0, btnOpen 1, btnSave 2,
//   btnCancel 3, btnClose 4, btnDiscard 5, btnApply 6, btnReset 7, btnRestoreDefaults 8, btnHelp 9, btnSaveAll 0xa,
//   btnYes 0xb, btnYesToAll 0xc, btnNo 0xd, btnNoToAll 0xe, btnAbort 0xf, btnRetry 0x10, btnIgnore 0x11
//   (0x41b018..0x41b0d4); a match stores its index at +0x18 (Widgets::Dialog::GetPressedButton 0x2ebe89), an unknown
//   name leaves +0x18 (0x2ee258 branches to the notify either way). Then a non-NULL +0xc listener gets vt+0x34
//   Notify(this, 1) and the event is handled (+0x24 = 1).
void RetailMenuWidget::dialogOnEvent(RetailFxEvent& event)
{
    if (event.type != 6) return;
    const char* site = "Widgets::Dialog::OnEvent 0x2ee061";
    const std::string prefix = confirmPath(site, ".btn"); // the 0x80-byte buffer (stack guard at sp+0x84)
    if (menu.characterPath(event.character).rfind(prefix, 0) != 0) return;
    static constexpr const char* buttons[] = {
        "btnOk",     "btnOpen",    "btnSave",     "btnCancel", "btnClose",    "btnDiscard",
        "btnApply",  "btnReset",   "btnRestoreDefaults", "btnHelp", "btnSaveAll", "btnYes",
        "btnYesToAll", "btnNo",    "btnNoToAll",  "btnAbort",  "btnRetry",    "btnIgnore"};
    for (int32_t index = 0; index < static_cast<int32_t>(std::size(buttons)); ++index) {
        if (event.name != buttons[index]) continue;
        setWord(0x18, index);
        break;
    }
    if (listener) listener->notify(this, 1); // the listener's vt+0x34
    event.handled = true;
}

// OG-392: Widgets::BlockingTutorial::OnEvent 0x2eebc5: Widgets::Tutorial::OnEvent 0x2ee979 (which leaves a release of
// anything but "btnClose" unhandled), then an unhandled release (type 6) named "btnOk" (0x41b018) notifies the +0xc
// listener (vt+0x34 Notify(this, 1)) when there is one, and is handled (+0x24 = 1).
void RetailMenuWidget::blockingTutorialOnEvent(RetailFxEvent& event)
{
    tutorialOnEvent(event);
    if (event.handled || event.type != 6 || event.name != "btnOk") return;
    if (listener) listener->notify(this, 1);
    event.handled = true;
}

// OG-392: Widgets::Volumes::OnEvent 0x2eff19. The event path is RenderFX::Event::GetCharacterPath 0x2e76e9 (read
// first, for every event); "contains" below is strstr of it ("barSFX" 0x41b634, "barMusic" 0x41b63c).
//   type 4 / 5 (press / drag) named "btnVolume" (0x41b628): the event character's vt+0x120 get_bound, value =
//     event x (+0xc) / (x_max - x_min) + 0.05f (0x3d4ccccd), clamped to <= 1.0f then >= 0.0f; setSfxVolume(value) when
//     the path contains "barSFX", else setMusicVolume(value) when it contains "barMusic"; handled.
//   type 1 / 6 (focus out / release) while MenuManager::isClearingFocus 0x2e3f05 (+0xc5) is 0:
//     "btnVolume": with "barSFX" in the path SoundManager +0x8c = 1, playEx(0xe1, NULL, false, 1.0f, 0, true, 1.0f,
//       NULL), +0x8c = 0; then MenuManager::clearFocus 0x2e44ed; handled.
//     type 6 "btnMute" (0x41b648): setSfxVolume(0) ("barSFX") or setMusicVolume(0) ("barMusic"; neither: nothing,
//       unhandled).
//     type 6 "btnLeft" / "btnRight" (0x41b5fc / 0x41b604): sound 0xdc in the +0x8c bracket, the listener's vt+0x34
//       Notify(this, 1 / 2) when there is one; handled.
//   Then, whenever the event is handled (also on entry), the save tail 0x2eff58: a stack Preferences,
//   Preferences::SampleAndSave(Preferences::GetDefaultFilename()), this vt+0x18 UpdateLocalization
//   (Widgets::Volumes::UpdateLocalization 0x2ef415), ~Preferences.
void RetailMenuWidget::volumesOnEvent(RetailFxEvent& event)
{
    auto& host = menu.manager.renderFx();
    const std::string path = menu.characterPath(event.character);
    const auto contains = [&](const char* part) { return path.find(part) != std::string::npos; };
    const auto setVolume = [&](float value) {
        if (contains("barSFX")) host.setSfxVolume(value);
        else if (contains("barMusic")) host.setMusicVolume(value);
    };
    if (event.type == 4 || event.type == 5) {
        if (event.name == "btnVolume") { // 0x2effea
            if (!event.character)
                throw RetailMenuError("Widgets::Volumes::OnEvent 0x2eff19: the \"btnVolume\" event character is NULL "
                                      "(the original calls its vt+0x120 get_bound).");
            const RetailFxRect bound = menu.fx.bound(event.character);
            float value = event.x / (bound.xMax - bound.xMin) + 0.05f;
            if (value > 1.0f) value = 1.0f; // __aeabi_fcmpgt: a NaN keeps the value
            if (value < 0.0f) value = 0.0f; // __aeabi_fcmplt
            setVolume(value);
            event.handled = true;
        }
    } else if ((event.type == 1 || event.type == 6) && !menu.manager.isClearingFocus()) { // 0x2eff88
        if (event.name == "btnVolume") { // 0x2f0054
            if (contains("barSFX")) host.playSound(0xe1);
            retailMenuClearFocus(menu);
            event.handled = true;
        } else if (event.type == 6) {
            if (event.name == "btnMute") {
                if (contains("barSFX") || contains("barMusic")) {
                    setVolume(0.0f);
                    event.handled = true;
                }
            } else if (event.name == "btnLeft" || event.name == "btnRight") { // 0x2f00c4 / 0x2f011c
                host.playSound(0xdc);
                if (listener) listener->notify(this, event.name == "btnLeft" ? 1 : 2);
                event.handled = true;
            }
        }
    }
    if (!event.handled) return; // 0x2eff4c
    host.sampleAndSavePreferences();
    updateLocalization();
}

void RetailMenuWidget::updateLocalization()
{
    if (overridden(0x18)) unported(0x18);
    const std::string cls = kind.className;
    if (cls == "Widgets::Tutorial") {
        tutorialUpdateLocalization();
    } else if (cls == "Widgets::BlockingTutorial") {
        blockingTutorialUpdateLocalization();
    } else if (cls == "Widgets::Confirm") {
        confirmUpdateLocalization();
    } else if (cls == "Widgets::ConfirmPayment") {
        confirmPaymentUpdateLocalization();
    } else if (cls == "Widgets::IGMenu") {
        igMenuUpdateLocalization();
    } else if (cls == "Widgets::Volumes") {
        volumesUpdateLocalization();
    } else if (cls == "Widgets::MainMenu") {
        mainMenuUpdateLocalization();
    } else if (cls == "Widgets::Language") {
        languageUpdateLocalization();
    } else if (cls == "Widgets::Objective") {
        objectiveUpdateLocalization();
    } else if (cls == "Widgets::MapLegend") {
        mapLegendUpdateLocalization();
    } else if (cls == "Widgets::Arrows") {
        arrowsUpdateLocalization(); // OG-479
    } else if (cls == "Widgets::Title") {
        titleUpdateLocalization();
    } else if (cls == "Widgets::Mission") {
        missionUpdateLocalization();
    } else if (cls == "Widgets::Controls") {
        controlsUpdateLocalization();
    } else if (cls == "Widgets::GameSetting") {
        gameSettingUpdateLocalization();
    } else if (cls == "Widgets::Achievements") {
        achievementsUpdateLocalization();
    } else if (cls == "Widgets::Statistics") {
        statisticsUpdateLocalization(); // OG-481
    } else if (cls == "Widgets::About") {
        aboutUpdateLocalization(); // OG-481
    } else if (cls == "Widgets::Help") {
        helpUpdateLocalization(); // OG-481
    } else if (cls == "Widgets::Corruption") {
        corruptionUpdateLocalization(); // OG-481
    } else if (cls == "Widgets::Shop") {
        shopUpdateLocalization(); // OG-483
    } else if (cls == "Widgets::Achievement") {
        achievementUpdateLocalization(); // OG-483
    } else if (cls == "Widgets::Money") {
        // OG-481: Widgets::Money::UpdateLocalization 0x2edaf1: MenuWidget::UpdateLocalization (nothing);
        // RenderFX::SetText("widgetMoney.group.txtMoney" 0x41ae58, getString(0x105d), true) 0x3eec4d and
        // ("widgetMoney.group.txtAmount" 0x41ae74, StringManager::formatAmount(PlayerTest::GetPlayer +0x1a4, true, true)
        // 0x34b3c5, true).
        const char* site = "Widgets::Money::UpdateLocalization 0x2edaf1";
        setPathText("widgetMoney.group.txtMoney", localizedString(0x105d, site), true, 0x105d, site);
        auto& host = menu.manager.renderFx();
        const std::string amount = host.formatAmount(host.playerCash(), true, true);
        setPathText("widgetMoney.group.txtAmount", amount.c_str(), true, -1, site);
    }
}

// RenderFX::SetText(character*, const char*, bool) 0x3eebd0: the text value (html) is set only on a found edit text
// (as_object vt+0x8 is(0x1e)); there the text is first made a gameswf::tu_string (tu_string(const char*) 0x2e41f1
// strlen()s it). So a NULL StringManager::getString 0x34bb5d result (OG-394: only the sheet's NULL terminator,
// entry == count) is harmless for a missing or non-edit-text field and read through for an edit text: that case
// stops here.
void RetailMenuWidget::setText(RetailFxRef field, const char* text, int32_t id, const char* site)
{
    if (!field || !menu.host.isEditText(field)) return;
    if (!text)
        throw RetailMenuError(std::string(site) + " of " + kind.className + ": StringManager::getString 0x34bb5d(" +
                              hex(static_cast<uint32_t>(id)) + ") is NULL (the sheet's NULL terminator) and "
                              "RenderFX::SetText 0x3eebd0 makes a tu_string of it (tu_string 0x2e41f1 strlen()s NULL).");
    menu.manager.renderFx().setMenuText(field, text, true);
}

// RenderFX::SetText(const char*, const char*, bool) 0x3eec4c (RenderFX::Find, then SetText(character*, ...) 0x3eebd0)
// of StringManager::getString(id) 0x34bb5d (Application +0x44).
// OG-394: RetailStringManager::getString returns only what the original reads deterministically (a string, or the
// sheet's NULL terminator); every other id (e.g. -1: sheet 15 entry 0xfff, the sprintf of SHEETS[15] in
// loadPackSheet 0x34b78d) throws std::logic_error, rethrown here naming the UpdateLocalization caller.
const char* RetailMenuWidget::localizedString(int32_t id, const char* site) const
{
    try {
        return menu.manager.renderFx().string(id);
    } catch (const std::logic_error& error) {
        throw RetailMenuError(std::string(site) + " of " + kind.className + ": " + error.what());
    }
}

void RetailMenuWidget::setStringText(const std::string& path, int32_t id, const char* site)
{
    const char* text = localizedString(id, site); // getString runs before SetText's Find
    setText(menu.host.find(path.c_str()), text, id, site);
}

// The "%s.<part>" sprintf of Widgets::Confirm::UpdateLocalization into its 0x80-byte stack buffer (sp+4..sp+0x84,
// the stack guard at sp+0x84): a longer path overruns it (__stack_chk_fail at the return), which stops here.
std::string RetailMenuWidget::confirmPath(const char* site, const char* suffix) const
{
    std::string path = tutorialPart(site, suffix);
    if (path.size() >= 0x80)
        throw RetailMenuError(std::string(site) + ": the " + std::to_string(path.size()) + "-byte path \"" + path +
                              "\" overruns the original's 0x80-byte sprintf buffer.");
    return path;
}

// OG-388: Widgets::Confirm::UpdateLocalization 0x2edec1 (also the first call of Widgets::ConfirmPayment's). The
// "%s" of each path is the +0x4 character's +0x88 tu_string name (0x2edee6..0x2edef2); the buffer is 0x80 bytes.
//   +0x14 != -1: "%s.txtMessage" (0x41afa0) = getString(+0x14)
//   "%s.btnYes.text" (0x41afb0) = getString(0x1029), "%s.btnNo.text" (0x41afc0) = getString(0x102a)
// each through RenderFX::SetText(path, text, true) 0x3eec4c on RenderFX +0x8.
void RetailMenuWidget::confirmUpdateLocalization()
{
    const char* site = "Widgets::Confirm::UpdateLocalization 0x2edec1";
    if (word(0x14) != -1) setStringText(confirmPath(site, ".txtMessage"), word(0x14), site);
    setStringText(confirmPath(site, ".btnYes.text"), 0x1029, site);
    setStringText(confirmPath(site, ".btnNo.text"), 0x102a, site);
}

// OG-388: Widgets::ConfirmPayment::UpdateLocalization 0x2edfbd: Widgets::Confirm::UpdateLocalization 0x2edec1, then
// the message (getString(+0x14), or "" 0x44d91c when +0x14 is -1), StringManager::formatAmount(+0x1c, true, true)
// 0x34b3c5, sprintf("%s <font color=\"#00CC66\">%s</font>" 0x41afd0) into a 0x400-byte buffer and
// RenderFX::SetText("widgetConfirm.txtMessage" 0x41aff4, buffer, true). A NULL getString(+0x14) is formatted by
// bionic's vfprintf as "(null)" (it was read through above when "<name>.txtMessage" is an edit text).
void RetailMenuWidget::confirmPaymentUpdateLocalization()
{
    const char* site = "Widgets::ConfirmPayment::UpdateLocalization 0x2edfbd";
    confirmUpdateLocalization();
    const char* message = word(0x14) != -1 ? localizedString(word(0x14), site) : "";
    if (!message) message = "(null)";
    const std::string amount = menu.manager.renderFx().formatAmount(word(0x1c), true, true);
    const std::string text = std::string(message) + " <font color=\"#00CC66\">" + amount + "</font>";
    // The buffer is sp+4..sp+0x404 (the stack guard at sp+0x404): text plus its NUL past 0x400 bytes overruns it
    // (__stack_chk_fail at the return).
    if (text.size() >= 0x400)
        throw RetailMenuError(std::string(site) + ": the " + std::to_string(text.size()) +
                              "-byte message overruns the original's 0x400-byte sprintf buffer.");
    setText(menu.host.find("widgetConfirm.txtMessage"), text.c_str(), word(0x14), site);
}

// OG-388: Widgets::BlockingTutorial::UpdateLocalization 0x2ef8c5: Widgets::Tutorial::UpdateLocalization 0x2ef6f5, then
// RenderFX::SetText("widgetTutoBlock.group.btnOk.text" 0x41b5b4, getString(0x102b), true).
void RetailMenuWidget::blockingTutorialUpdateLocalization()
{
    tutorialUpdateLocalization();
    setStringText("widgetTutoBlock.group.btnOk.text", 0x102b, "Widgets::BlockingTutorial::UpdateLocalization 0x2ef8c5");
}

// The "%s%s" (0x419e70) of the character +0x88 tu_string name and a part suffix. A NULL +0x4 character
// is read through in the original.
std::string RetailMenuWidget::tutorialPart(const char* site, const char* suffix) const
{
    if (!character)
        throw RetailMenuError(std::string(site) + " of " + kind.className + " (" + kind.character +
                              "): the +0x4 character is NULL (the original reads its +0x88 name).");
    return menu.fx.name(character) + suffix;
}

// OG-342: Widgets::Tutorial::OnEvent 0x2ee979 (event +0x0 character, +0x4 name, +0x8 type, +0xc / +0x10
// position, +0x24 handled; widget +0x14 drag anchor, +0x18 scroll frame, +0x1c anchored frame, +0x20 cursor
// pressed, +0x24 content textHeight).
void RetailMenuWidget::tutorialOnEvent(RetailFxEvent& event)
{
    switch (event.type) {
    case 1: // 0x2eeb1e: focus out of a "btn" (0x419f00) character while dragging.
        if (word(0x14) != -1 && event.name.rfind("btn", 0) == 0) { // strstr(name, "btn") == name
            setWord(0x14, -1);
            setByte(0x20, 0);
            menu.manager.consumeCursor(); // MenuManager::consumeCursor 0x2e3f21
        }
        event.handled = true;
        return;
    case 4: // 0x2eeb0a: press
        setByte(0x20, 1);
        menu.manager.consumeCursor();
        event.handled = true;
        return;
    case 5: // 0x2ee9ee: drag on "btnScroll" (0x41b2d0) of a content taller than 75
        if (word(0x24) > 0x4b && byte(0x20) != 0 && event.name == "btnScroll") {
            // gameswf::character::get_world_matrix 0x3a9cdc of the event character, then
            // gameswf::matrix::transform 0x3debc8 of the event position.
            if (!event.character)
                throw RetailMenuError("Widgets::Tutorial::OnEvent 0x2ee979: the drag event character is NULL "
                                      "(gameswf::character::get_world_matrix 0x3a9cdc reads it).");
            const float y = retailFxTransform(menu.fx.worldMatrix(event.character), event.x, event.y)[1];
            if (word(0x14) == -1) { // 0x2eeb7a
                setWord(0x14, retailF2iz(y / 20.0f));
                setWord(0x1c, word(0x18));
            }
            int32_t frame = retailF2iz(static_cast<float>(word(0x14)) + y / -20.0f) / 3 + word(0x1c);
            if (frame < 0) frame = 0;
            if (frame > 0x18) frame = 0x18;
            setWord(0x18, frame);
            // RenderFX::GotoFrame(const char*, int, bool) 0x3ee1a0 and RenderFX::SetVisible 0x3ee2ad.
            menu.gotoFrame(menu.host.find(tutorialPart("Widgets::Tutorial::OnEvent 0x2ee979", ".group.btnScroll").c_str()),
                           frame, false);
            menu.setVisible(tutorialPart("Widgets::Tutorial::OnEvent 0x2ee979", ".group.arrowUp").c_str(), frame > 0);
            menu.setVisible(tutorialPart("Widgets::Tutorial::OnEvent 0x2ee979", ".group.arrowDown").c_str(),
                            frame <= 0x17);
            menu.manager.consumeCursor();
        }
        event.handled = true;
        return;
    case 6: // 0x2ee9c6: release
        if (event.name != "btnClose") { // 0x41b03c
            setWord(0x14, -1);
            setByte(0x20, 0);
            menu.manager.consumeCursor();
            return;
        }
        if (listener) listener->notify(this, 1); // the listener's vt+0x34
        event.handled = true;
        return;
    default:
        return;
    }
}

// OG-342: Widgets::Tutorial::UpdateLocalization 0x2ef6f5: the MenuManager tutorial ids (getTutorialIds
// 0x2e3e95: +0x48 title, +0x4c body) through StringManager::getString 0x34bb5d (Application +0x44) into
// ".group.txtTitle" and ".group.btnScroll.txtContent", the content's textHeight into +0x24, the scroll
// clip back to frame 0, the up arrow hidden and the down arrow shown above 75.
void RetailMenuWidget::tutorialUpdateLocalization()
{
    const char* site = "Widgets::Tutorial::UpdateLocalization 0x2ef6f5";
    auto& strings = menu.manager.renderFx();
    int32_t title = 0, body = 0;
    menu.manager.getTutorialIds(title, body);
    // RenderFX::SetText(const char*, const char*, bool) 0x3eec4c -> Find, then SetText(character*, ...)
    // 0x3eebd0: set_text_value(text, html) only on a found edit text (is(0x1e)).
    const auto setText = [&](RetailFxRef field, const char* text) {
        if (field && menu.host.isEditText(field)) strings.setMenuText(field, text, true);
    };
    // OG-394: no bounds check on the ids (0x2ef74e / 0x2ef78a); the ctor's -1 (sheet 15, entry 0xfff) faults in the
    // original, and every original push sets the pair first (ShowTutorial 0x33abb8, Script case 112 0x339dbc,
    // _processWantedLevel 0x342e05): localizedString stops on it here.
    const std::string titlePath = tutorialPart(site, ".group.txtTitle");
    const char* titleText = localizedString(title, site);
    setText(menu.host.find(titlePath.c_str()), titleText);
    const RetailFxRef content = menu.host.find(tutorialPart(site, ".group.btnScroll.txtContent").c_str());
    const char* bodyText = localizedString(body, site);
    setText(content, bodyText);
    if (!content)
        throw RetailMenuError(std::string(site) + ": RenderFX::Find(\"" + tutorialPart(site, ".group.btnScroll.txtContent") +
                              "\") is NULL and the original calls its get_member (vt+0x20) for \"textHeight\".");
    // get_member("textHeight") into an as_value, as_value::to_number 0x3e0ae1, __aeabi_d2iz. A missing member
    // leaves the as_value undefined; its number converts to 0 either way (0, or NaN -> d2iz 0).
    setWord(0x24, strings.textHeight(content).value_or(0));
    menu.gotoFrame(menu.host.find(tutorialPart(site, ".group.btnScroll").c_str()), 0, false);
    menu.setVisible(tutorialPart(site, ".group.arrowUp").c_str(), false);
    menu.setVisible(tutorialPart(site, ".group.arrowDown").c_str(), word(0x24) > 0x4b);
}

// ---------------------------------------------------------------- OG-395: Widgets::IGMenu / BlackBox / Volumes

namespace {
// The sprintf of "widgetIGMenu.groupBoutons.btnMenu%d" (0x41a6f8) into the 0x40-byte (SetButtonInfo 0x2ec115,
// ShowButtons 0x2ec33d) or 0x80-byte (SetActiveButton 0x2ecc4d) stack buffer, and of
// "widgetIGMenu.groupBoutons.btnMenu%d.text" (0x41af08, UpdateLocalization's 0x80 bytes): an int always fits.
std::string igMenuButtonPath(int32_t button, const char* suffix = "")
{
    char text[0x80];
    std::snprintf(text, sizeof text, "widgetIGMenu.groupBoutons.btnMenu%d%s", button, suffix);
    return text;
}
} // namespace

// Widgets::IGMenu::SetButtonInfo 0x2ec115: +0x14 + 8 * button = id, the byte +0x18 + 8 * button = enabled, then
// RenderFX::SetEnabled("widgetIGMenu.groupBoutons.btnMenu<button>", enabled) 0x3ee275 on the widget's RenderFX (+0x8).
void RetailMenuWidget::igMenuSetButtonInfo(int32_t button, int32_t id, bool enabled)
{
    const uint32_t at = 0x14 + 8 * static_cast<uint32_t>(button);
    setWord(at, id);
    setByte(at + 4, enabled ? 1 : 0);
    menu.setEnabled(igMenuButtonPath(button).c_str(), enabled);
}

// Widgets::IGMenu::SetActiveButton(button, force) 0x2ecc4d (+0x44 the active button, constructed 5):
//   !force and +0x44 == button: nothing.
//   +0x44 <= 4 (signed): RenderFX::GotoFrame("...btnMenu<+0x44>", byte +0x18 + 8 * (+0x44) ? "activated" 0x41aa40 :
//     "disabled" 0x41aa4c, false) 0x3ee1c1.
//   +0x44 = button; button <= 4: RenderFX::SetFocus("...btnMenu<button>", 0) 0x3ef4f5, then GotoFrame(that path,
//     "selected" 0x41aa58, false).
void RetailMenuWidget::igMenuSetActiveButton(int32_t button, bool force)
{
    const int32_t active = word(0x44);
    if (!force && active == button) return;
    if (active <= 4) {
        // A negative active button reads a byte below the IGMenu fields (+0x10 for -1); the ported callers only pass 0
        // and +0x44, so that stops here.
        if (active < 0)
            throw RetailMenuError("Widgets::IGMenu::SetActiveButton 0x2ecc4d: the active button +0x44 is " +
                                  std::to_string(active) + " and the original reads the byte +0x18 + 8 * (" +
                                  std::to_string(active) + ") below the IGMenu fields.");
        const char* frame = byte(0x18 + 8 * static_cast<uint32_t>(active)) ? "activated" : "disabled";
        menu.gotoFrame(igMenuButtonPath(active).c_str(), frame, false);
    }
    setWord(0x44, button);
    if (button > 4) return;
    const std::string path = igMenuButtonPath(button);
    menu.setFocus(path.c_str(), 0);
    menu.gotoFrame(path.c_str(), "selected", false);
}

// Widgets::IGMenu::GoToFrame 0x2ecb9d: RenderFX::GotoFrame("widgetIGMenu.groupBoutons" 0x41a9d8, label, false).
void RetailMenuWidget::igMenuGoToFrame(const char* label)
{
    menu.gotoFrame("widgetIGMenu.groupBoutons", label, false);
}

// Widgets::IGMenu::ShowButtons 0x2ec33d: RenderFX::SetVisible("...btnMenu<i>", true) 0x3ee2ad for i 0..4.
void RetailMenuWidget::igMenuShowButtons()
{
    for (int32_t i = 0; i < 5; ++i) menu.setVisible(igMenuButtonPath(i).c_str(), true);
}

// MenuManager::setMenuFXText("widgetIGMenu.btnBack.text" 0x41af34, StringManager::getString(+0x40), true, false)
// 0x2e462c (Widgets::IGMenu::Disable 0x2ef065, OnEvent 0x2edd6d, UpdateLocalization 0x2edc7d).
void RetailMenuWidget::igMenuBackText(const char* site)
{
    const int32_t id = word(0x40);
    setMenuFXPathText("widgetIGMenu.btnBack.text", localizedString(id, site), id, site);
}

// Widgets::IGMenu::OnEvent 0x2edd6d (event +0x4 name, +0x8 type, +0x24 handled) after MenuWidget::OnEvent (nothing):
//   type 0 / 1 (focus in / out): a name containing "btnMenu" (strstr, 0x41af50): button = name[7] - '0'; when it is
//     the active button (+0x44), SetActiveButton(+0x44, true); handled either way. Else a name equal to "btnBack"
//     (0x41ab40) sets the back text (unhandled).
//   type 6 (release): "btnBack": the +0xc listener's vt+0x34 Notify(this, 1) when there is one; handled. Else a name
//     containing "btnMenu": the active button is SetActiveButton(+0x44, true); another is stored at +0x48
//     (GetLastPressedButton 0x2ebe95) and notified with message 2; handled.
//   Any other type (a negative one too) is left alone.
void RetailMenuWidget::igMenuOnEvent(RetailFxEvent& event)
{
    const char* site = "Widgets::IGMenu::OnEvent 0x2edd6d";
    // ldrb of name[7]: strstr found "btnMenu", so the name has at least 7 characters (a 7-character name reads its NUL).
    const auto pressed = [&] {
        const auto c = event.name.size() > 7 ? static_cast<uint8_t>(event.name[7]) : uint8_t{0};
        return static_cast<int32_t>(c) - '0';
    };
    const bool menuButton = event.name.find("btnMenu") != std::string::npos;
    if (event.type < 0) return;
    if (event.type <= 1) {
        if (menuButton) {
            if (word(0x44) == pressed()) igMenuSetActiveButton(word(0x44), true);
            event.handled = true;
        } else if (event.name == "btnBack") {
            igMenuBackText(site);
        }
        return;
    }
    if (event.type != 6) return;
    if (event.name == "btnBack") {
        if (listener) listener->notify(this, 1);
        event.handled = true;
        return;
    }
    if (!menuButton) return;
    const int32_t button = pressed();
    if (word(0x44) == button) {
        igMenuSetActiveButton(word(0x44), true);
    } else {
        setWord(0x48, button);
        if (listener) listener->notify(this, 2);
    }
    event.handled = true;
}

// Widgets::IGMenu::UpdateLocalization 0x2edc7d after MenuWidget::UpdateLocalization (nothing), each through
// MenuManager::setMenuFXText(path, text, true, false) 0x2e462c with StringManager::getString 0x34bb5d (Application +0x44):
//   "widgetIGMenu.txtTitle.text" (0x419100) = +0x3c == -1 ? "" (0x44d91c) : getString(+0x3c);
//   for i 0..4 with +0x14 + 8i != -1: "widgetIGMenu.groupBoutons.btnMenu%d.text" = getString(+0x14 + 8i);
//   "widgetIGMenu.btnBack.text" = getString(+0x40); then MenuManager::clearFocus 0x2e44ed.
void RetailMenuWidget::igMenuUpdateLocalization()
{
    const char* site = "Widgets::IGMenu::UpdateLocalization 0x2edc7d";
    const int32_t title = word(0x3c);
    setMenuFXPathText("widgetIGMenu.txtTitle.text", title == -1 ? "" : localizedString(title, site), title, site);
    for (int32_t i = 0; i < 5; ++i) {
        const int32_t id = word(0x14 + 8 * static_cast<uint32_t>(i));
        if (id == -1) continue;
        setMenuFXPathText(igMenuButtonPath(i, ".text").c_str(), localizedString(id, site), id, site);
    }
    igMenuBackText(site);
    retailMenuClearFocus(menu);
}

// ---------------------------------------------------------------- OG-478: Widgets::Objective / Widgets::MapLegend

// Widgets::Objective::Show 0x2ecf79: MenuWidget::Show, then on the widget's RenderFX (+0x8), all with play false:
// GotoFrame(character, byte +0x18 ? "open" 0x41aa98 : "close" 0x41aaa0) 0x3ec219, GotoFrame("widgetObjective.btnObjective"
// 0x41aac4, the same label) 0x3ee1c1 and GotoFrame("widgetObjective.arrow" 0x41aaec, +0x18 ? "up" 0x406164 : "down"
// 0x41aae4). The byte is read again before each call.
void RetailMenuWidget::objectiveShow()
{
    baseShow();
    menu.renderFX.gotoFrame(character, byte(0x18) ? "open" : "close", false);
    menu.gotoFrame("widgetObjective.btnObjective", byte(0x18) ? "open" : "close", false);
    menu.gotoFrame("widgetObjective.arrow", byte(0x18) ? "up" : "down", false);
}

// Widgets::Objective::OnEvent 0x2ef901: MenuWidget::OnEvent (nothing); a release (type 6) named "btnObjective" (strcmp):
// SoundManager +0x8c = 1, playEx(0xdc, NULL, false, 1.0f, 0, true, 1.0f, NULL) 0x352b69, +0x8c = 0; byte +0x18 ^= 1;
// the three GotoFrames of Show with the new value; this vt+0x18 (UpdateLocalization); the event is handled (+0x24 = 1).
void RetailMenuWidget::objectiveOnEvent(RetailFxEvent& event)
{
    if (event.type != 6 || event.name != "btnObjective") return;
    menu.manager.renderFx().playSound(0xdc);
    setByte(0x18, byte(0x18) ^ 1);
    menu.renderFX.gotoFrame(character, byte(0x18) ? "open" : "close", false);
    menu.gotoFrame("widgetObjective.btnObjective", byte(0x18) ? "open" : "close", false);
    menu.gotoFrame("widgetObjective.arrow", byte(0x18) ? "up" : "down", false);
    updateLocalization();
    event.handled = true;
}

// Widgets::Objective::UpdateLocalization 0x2edc1d: MenuWidget::UpdateLocalization (nothing); when +0x14 != -1
// RenderFX::SetText("widgetObjective.text", StringManager::getString(+0x14), true) 0x3eec4d; then
// SetText("widgetObjective.btnObjective.text", getString(0x1038), true).
void RetailMenuWidget::objectiveUpdateLocalization()
{
    const char* site = "Widgets::Objective::UpdateLocalization 0x2edc1d";
    const int32_t id = word(0x14);
    if (id != -1) setPathText("widgetObjective.text", localizedString(id, site), true, id, site);
    setPathText("widgetObjective.btnObjective.text", localizedString(0x1038, site), true, 0x1038, site);
}

// Widgets::MapLegend::Show 0x2ecf0d: MenuWidget::Show, then (play false) GotoFrame(character, byte +0x34 ? "open" :
// "close") and GotoFrame("widgetMapLegend.btnLegend" 0x41aaa8, the same label). No arrow frame here.
void RetailMenuWidget::mapLegendShow()
{
    baseShow();
    menu.renderFX.gotoFrame(character, byte(0x34) ? "open" : "close", false);
    menu.gotoFrame("widgetMapLegend.btnLegend", byte(0x34) ? "open" : "close", false);
}

// Widgets::MapLegend::OnEvent 0x2ed299: MenuWidget::OnEvent; a release named "btnLegend" (0x41aab8): sound 0xdc in the
// +0x8c bracket, byte +0x34 ^= 1, then (play false) GotoFrame(character, new ? "open" : "close"),
// GotoFrame("widgetMapLegend.btnLegend", new ? "open" : "close"), GotoFrame("widgetMapLegend.arrow" 0x41ab58, new ?
// "down" : "up") (the reverse of Objective's arrow), and the event is handled. No UpdateLocalization call.
void RetailMenuWidget::mapLegendOnEvent(RetailFxEvent& event)
{
    if (event.type != 6 || event.name != "btnLegend") return;
    menu.manager.renderFx().playSound(0xdc);
    setByte(0x34, byte(0x34) ^ 1);
    menu.renderFX.gotoFrame(character, byte(0x34) ? "open" : "close", false);
    menu.gotoFrame("widgetMapLegend.btnLegend", byte(0x34) ? "open" : "close", false);
    menu.gotoFrame("widgetMapLegend.arrow", byte(0x34) ? "down" : "up", false);
    event.handled = true;
}

// Widgets::MapLegend::UpdateLocalization 0x2edb61: for row 0..7 whose id (+0x14 + 4 * row, constructed 0x105c, 0x105b,
// 0x1054, 0x1056, 0x1057, 0x105a, 0x1059, 0x1058) is not -1: sprintf(buf, "widgetMapLegend.group.txt%d", row) and
// RenderFX::SetText(buf, getString(id), true); then SetText("widgetMapLegend.btnLegend.text", getString(0x1052), true).
void RetailMenuWidget::mapLegendUpdateLocalization()
{
    const char* site = "Widgets::MapLegend::UpdateLocalization 0x2edb61";
    for (int32_t row = 0; row < 8; ++row) {
        const int32_t id = word(0x14 + 4 * static_cast<uint32_t>(row));
        if (id == -1) continue;
        char path[0x40];
        std::snprintf(path, sizeof path, "widgetMapLegend.group.txt%d", row);
        setPathText(path, localizedString(id, site), true, id, site);
    }
    setPathText("widgetMapLegend.btnLegend.text", localizedString(0x1052, site), true, 0x1052, site);
}

// Widgets::BlackBox::SetState 0x2ecd0d: when MenuWidget::IsVisible and +0x14 != state: +0x14 = state, then
// RenderFX::PlayAnim(character, "thin" 0x41aa64) for 0 or "wide" 0x41aa6c for 1 (PlayAnim 0x3ec261 is GotoFrame(c,
// label, true)); another state only stores.
void RetailMenuWidget::blackBoxSetState(int32_t state)
{
    if (!visible || word(0x14) == state) return;
    setWord(0x14, state);
    if (state == 0) menu.renderFX.playAnim(character, "thin");
    else if (state == 1) menu.renderFX.playAnim(character, "wide");
}

// Widgets::Volumes::Show 0x2f01c5: MenuWidget::Show, +0x14 = Widgets::Volumes::s_playlist (0x4b53a4),
// RenderFX::SetVisible("widgetVolumes.playlist" 0x41b650, SoundManager::canUseIPod 0x352811) 0x3ee2ad,
// SoundManager::initIPod 0x352815, this vt+0x18 (UpdateLocalization 0x2ef415), then unless
// SoundManager::isLowFpsMusicPlaying 0x352cfd: SoundManager +0x8c = 1, playEx(0x23, NULL, true, 1.0f, 0, true, 1.0f,
// NULL) 0x352b69, +0x8c = 0.
void RetailMenuWidget::volumesShow()
{
    auto& host = menu.manager.renderFx();
    baseShow();
    setWord(0x14, menu.volumesPlaylist);
    menu.setVisible("widgetVolumes.playlist", host.canUseIPod());
    host.initIPod();
    updateLocalization();
    if (!host.lowFpsMusicPlaying()) host.playLoopedSound(0x23);
}

// Widgets::Volumes::Hide(animate) 0x2ecd99: when +0x14 (the playlist at Show) differs from s_playlist: s_playlist -2 is
// SoundManager::useBuiltInRadio 0x352805, another is useIPodRadio 0x352801 and setPlaylist(s_playlist) 0x35283d; then
// unless SoundManager::isLowFpsMusicPlaying: SoundManager::stop(0x23, -1, 0) 0x353375; then MenuWidget::Hide(animate).
void RetailMenuWidget::volumesHide(bool animate)
{
    auto& host = menu.manager.renderFx();
    const int32_t playlist = menu.volumesPlaylist;
    if (word(0x14) != playlist) {
        if (playlist == -2) {
            host.useBuiltInRadio();
        } else {
            host.useIPodRadio();
            host.setPlaylist(playlist);
        }
    }
    if (!host.lowFpsMusicPlaying()) host.stopSound(0x23);
    baseHide(animate);
}

// Widgets::Volumes::UpdateLocalization 0x2ef415 after MenuWidget::UpdateLocalization (nothing). sfx = SoundManager +0x60,
// music = SoundManager +0x5c (both read first); every call is on the widget's RenderFX (+0x8):
//   SetText("widgetVolumes.txtSFX" 0x41b430, getString(0x1013), true) 0x3eec4d;
//   GotoFrame("widgetVolumes.barSFX.btnVolume" 0x41b448, __aeabi_f2iz(sfx * 10.0f), false) 0x3ee1a1;
//   GotoFrame("widgetVolumes.barSFX.btnMute" 0x41b468, sfx == 0.0f (fcmpeq) ? "off" 0x40d120 : "on" 0x41b1dc, false);
//   FormatText("widgetVolumes.barSFX.txtVolume" 0x41b488, "%d", f2iz(sfx * 100.0f)) 0x3eeca9 (SetText(.., false));
//   the same for music with getString(0x1012) "widgetVolumes.txtMusic" 0x41b4a8 and "widgetVolumes.barMusic.*";
//   SetText("widgetVolumes.playlist.txtTitle" 0x41b528, getString(0x1014), true);
//   s_playlist -2: strcpy(name[0x80], getString(0x1015)); -1: getString(0x1016); else SoundManager::getPlaylistName
//   0x352829 and a 0x14-character utf8 truncation; then sprintf(buf[0x100], "<font face=\"fontall\">%s</font>" 0x41b548,
//   name) and SetText("widgetVolumes.playlist.txtValue" 0x41b568, buf, true).
void RetailMenuWidget::volumesUpdateLocalization()
{
    const char* site = "Widgets::Volumes::UpdateLocalization 0x2ef415";
    auto& host = menu.manager.renderFx();
    const float sfx = host.sfxVolume();
    const float music = host.musicVolume();
    const auto bar = [&](int32_t id, const char* title, const char* name, float volume) {
        setPathText(title, host.string(id), true, id, site);
        const std::string at = std::string("widgetVolumes.") + name;
        menu.gotoFrame((at + ".btnVolume").c_str(), retailF2iz(volume * 10.0f), false);
        menu.gotoFrame((at + ".btnMute").c_str(), volume == 0.0f ? "off" : "on", false);
        const std::string percent = std::to_string(retailF2iz(volume * 100.0f)); // RenderFX::FormatText's "%d"
        setPathText((at + ".txtVolume").c_str(), percent.c_str(), false, id, site);
    };
    bar(0x1013, "widgetVolumes.txtSFX", "barSFX", sfx);
    bar(0x1012, "widgetVolumes.txtMusic", "barMusic", music);
    setPathText("widgetVolumes.playlist.txtTitle", host.string(0x1014), true, 0x1014, site);
    const int32_t playlist = menu.volumesPlaylist;
    if (playlist != -2 && playlist != -1)
        throw RetailMenuError(std::string(site) + ": Widgets::Volumes::s_playlist is " + std::to_string(playlist) +
                              " and SoundManager::getPlaylistName 0x352829 is `bx lr` on Android: the original measures "
                              "its uninitialized 0x80-byte name buffer (tu_string 0x2e41f1, utf8_char_count 0x389ac1).");
    const int32_t id = playlist == -2 ? 0x1015 : 0x1016;
    const char* name = host.string(id);
    if (!name)
        throw RetailMenuError(std::string(site) + ": StringManager::getString 0x34bb5d(" + hex(static_cast<uint32_t>(id)) +
                              ") is NULL and the original strcpy()s it into the playlist name buffer.");
    if (std::strlen(name) >= 0x80)
        throw RetailMenuError(std::string(site) + ": the " + std::to_string(std::strlen(name)) +
                              "-byte playlist name overruns the original's 0x80-byte strcpy buffer.");
    const std::string value = std::string("<font face=\"fontall\">") + name + "</font>";
    if (value.size() >= 0x100)
        throw RetailMenuError(std::string(site) + ": the " + std::to_string(value.size()) +
                              "-byte playlist value overruns the original's 0x100-byte sprintf buffer.");
    setPathText("widgetVolumes.playlist.txtValue", value.c_str(), true, id, site);
}

// MenuManager::setMenuFXText(const char*, text, html, shrink) 0x2e462c: RenderFX::Find 0x3edf1d on MenuManager +0xbc,
// then setMenuFXText(character, ...) 0x2e45c5 (no "<font size=\"90%\">" wrap: shrink is false at every OG-395 call),
// whose RenderFX::SetText 0x3eebd0 only reaches a found edit text (and there tu_string()s the text: a NULL one stops).
void RetailMenuWidget::setMenuFXPathText(const char* path, const char* text, int32_t id, const char* site)
{
    const RetailFxRef field = menu.host.find(path);
    if (!field || !menu.host.isEditText(field)) return;
    if (!text)
        throw RetailMenuError(std::string(site) + " of " + kind.className + ": StringManager::getString 0x34bb5d(" +
                              hex(static_cast<uint32_t>(id)) + ") is NULL and MenuManager::setMenuFXText 0x2e462c sets it "
                              "on the edit text \"" + path + "\" (tu_string 0x2e41f1 strlen()s NULL).");
    menu.manager.setMenuFXText(field, text, true, false);
}

// RenderFX::SetText(const char*, text, html) 0x3eec4d: RenderFX::Find, then SetText(character, ...) 0x3eebd0.
void RetailMenuWidget::setPathText(const char* path, const char* text, bool html, int32_t id, const char* site)
{
    const RetailFxRef field = menu.host.find(path);
    if (!field || !menu.host.isEditText(field)) return;
    if (!text)
        throw RetailMenuError(std::string(site) + " of " + kind.className + ": StringManager::getString 0x34bb5d(" +
                              hex(static_cast<uint32_t>(id)) + ") is NULL and RenderFX::SetText 0x3eebd0 sets it on the "
                              "edit text \"" + path + "\" (tu_string 0x2e41f1 strlen()s NULL).");
    menu.manager.renderFx().setMenuText(field, text, html);
}

// MenuWidget::SetListener 0x2ebe49: a previous listener other than the new one gets Notify(this, 0)
// (vt+0x34; `cmp r0, r5; beq` skips it when they are equal), then +0xc.
void RetailMenuWidget::setListener(RetailMenuState* state)
{
    if (listener && listener != state) listener->notify(this, 0);
    listener = state;
}

// ---------------------------------------------------------------- OG-398: Widgets::MainMenu / Widgets::Language

// Widgets::MainMenu::SetButtonInfo(button, id, enabled, show) 0x2ec181: +0x14 + 8 * button = id, the byte +0x18 + 8 *
// button = enabled (0x2ec1ae / 0x2ec1b0), sprintf(buf[0x40], "widgetMainMenu.btnMain%d" 0x41a71c, button), then on the
// widget's RenderFX (+0x8) SetEnabled(buf, enabled) 0x3ee275 and SetVisible(buf, show) 0x3ee2ad. A button outside 0..3
// writes past the four entries (the class is 0x38 bytes), which stops at the field check.
void RetailMenuWidget::mainMenuSetButtonInfo(int32_t button, int32_t id, bool enabled, bool show)
{
    const uint32_t at = 0x14 + 8 * static_cast<uint32_t>(button);
    setWord(at, id);
    setByte(at + 4, enabled ? 1 : 0);
    char name[0x40];
    std::snprintf(name, sizeof name, "widgetMainMenu.btnMain%d", button);
    menu.setEnabled(name, enabled);
    menu.setVisible(name, show);
}

// Widgets::MainMenu::OnEvent 0x2ef9fd (event +0x4 name, +0x8 type, +0x24 handled): MenuWidget::OnEvent (nothing), then
// only a release (type 6):
//   a name containing "btnMain" (strstr, 0x41b5d8): +0x34 (GetPressedButton 0x2ec011) = name[7] - '0'; when the byte
//     +0x18 + 8 * that is set, the +0xc listener's vt+0x34 Notify(this, 1) when there is one; otherwise SoundManager
//     +0x8c = 1, playEx(0xd7, NULL, false, 1.0f, 0, true, 1.0f, NULL), +0x8c = 0; handled either way.
//   else "btnTwitter" (0x41b5e0) / "btnInfo" (0x41b5ec) / "btnMore" (0x41b5f4) (strcmp, in that order): Notify(this,
//     2 / 3 / 4) when there is a listener; handled.
void RetailMenuWidget::mainMenuOnEvent(RetailFxEvent& event)
{
    if (event.type != 6) return;
    if (event.name.find("btnMain") != std::string::npos) {
        // ldrb of name[7]: strstr found "btnMain", so the name has at least 7 characters (a 7-character name reads its
        // NUL).
        const auto c = event.name.size() > 7 ? static_cast<uint8_t>(event.name[7]) : uint8_t{0};
        const int32_t button = static_cast<int32_t>(c) - '0';
        setWord(0x34, button);
        if (button < 0 || button > 3)
            throw RetailMenuError("Widgets::MainMenu::OnEvent 0x2ef9fd: the \"" + event.name + "\" button " +
                                  std::to_string(button) + " reads the enabled byte +0x18 + 8 * " +
                                  std::to_string(button) + " outside the four Widgets::MainMenu buttons.");
        if (byte(0x18 + 8 * static_cast<uint32_t>(button))) {
            if (listener) listener->notify(this, 1);
        } else {
            menu.manager.renderFx().playSound(0xd7);
        }
        event.handled = true;
        return;
    }
    int32_t message = 0;
    if (event.name == "btnTwitter") message = 2;
    else if (event.name == "btnInfo") message = 3;
    else if (event.name == "btnMore") message = 4;
    else return;
    if (listener) listener->notify(this, message);
    event.handled = true;
}

// Widgets::MainMenu::UpdateLocalization 0x2ed389, each through RenderFX::SetText(path, text, html) 0x3eec4c on the
// widget's RenderFX (+0x8) with StringManager::getString 0x34bb5d (Application +0x44):
//   for i 0..3 with +0x14 + 8i != -1: sprintf(buf[0x40], "widgetMainMenu.btnMain%d.text" 0x41ab70, i) =
//     getString(+0x14 + 8i), html;
//   "widgetMainMenu.btnMore.text" (0x41ab90) = getString(0x1010), html;
//   "widgetMainMenu.btnTwitter.text" (0x41abac) = getString(0x1080 = 0x84 << 5), not html.
void RetailMenuWidget::mainMenuUpdateLocalization()
{
    const char* site = "Widgets::MainMenu::UpdateLocalization 0x2ed389";
    auto& strings = menu.manager.renderFx();
    for (int32_t i = 0; i < 4; ++i) {
        const int32_t id = word(0x14 + 8 * static_cast<uint32_t>(i));
        if (id == -1) continue;
        char name[0x40];
        std::snprintf(name, sizeof name, "widgetMainMenu.btnMain%d.text", i);
        setPathText(name, strings.string(id), true, id, site);
    }
    setPathText("widgetMainMenu.btnMore.text", strings.string(0x1010), true, 0x1010, site);
    setPathText("widgetMainMenu.btnTwitter.text", strings.string(0x1080), false, 0x1080, site);
}

// Widgets::Language::UpdateLocalization 0x2ed615, each RenderFX::SetText(path, getString(id), true) 0x3eec4c:
//   "widgetLanguage.txtTitle" (0x41ac0c) = getString(0x1001);
//   "widgetLanguage.txtValue" (0x41ac24) = getString(Widgets::Language::s_languageIds 0x41b6b0 [+0x14]) (0x1002..0x1007);
//   "widgetLanguage.btnOk.text" (0x41ac3c) = getString(0x102b).
// The table read is unchecked (+0x14 outside 0..5 reads past the six ids), which stops here.
void RetailMenuWidget::languageUpdateLocalization()
{
    const char* site = "Widgets::Language::UpdateLocalization 0x2ed615";
    auto& strings = menu.manager.renderFx();
    setPathText("widgetLanguage.txtTitle", strings.string(0x1001), true, 0x1001, site);
    const int32_t selection = word(0x14);
    if (selection < 0 || selection > 5)
        throw RetailMenuError(std::string(site) + ": the selection +0x14 is " + std::to_string(selection) +
                              " and Widgets::Language::s_languageIds 0x41b6b0 has six entries.");
    const int32_t id = 0x1002 + selection;
    setPathText("widgetLanguage.txtValue", strings.string(id), true, id, site);
    setPathText("widgetLanguage.btnOk.text", strings.string(0x102b), true, 0x102b, site);
}

// Widgets::Language::OnEvent 0x2efc31 (no MenuWidget::OnEvent call): only a release (type 6); old = +0x14, then by
// strcmp of the event name, in order:
//   "btnOk" (0x41b018): on Application +0x44 StringManager::loadPack(+0x14) 0x34bb9d and switchPack(+0x14) 0x34b315;
//     MenuManager::enableAsianFont(+0x14 == 5) 0x2e3f61 and, when it changed, MenuManager::preloadGlyphs(true)
//     0x2e5e4d; MenuManager::updateLocalization 0x2e56b1; SoundManager +0x8c = 1, playEx(0xd6, NULL, false, 1.0f, 0,
//     true, 1.0f, NULL), +0x8c = 0; a stack Preferences and Preferences::SampleAndSave(GetDefaultFilename()) 0x3438e5;
//     handled.
//   "btnLeft" (0x41b5fc): +0x14 = old - 1, 5 when negative; handled.
//   "btnRight" (0x41b604): +0x14 = (old + 1) % 6 (__aeabi_idivmod, signed); handled.
// Then (any matched name) a +0x14 other than old plays 0xdc in the +0x8c bracket and calls this vt+0x18.
void RetailMenuWidget::languageOnEvent(RetailFxEvent& event)
{
    if (event.type != 6) return;
    const int32_t old = word(0x14);
    auto& host = menu.manager.renderFx();
    if (event.name == "btnOk") {
        host.loadPack(word(0x14));
        host.switchPack(word(0x14));
        if (menu.manager.enableAsianFont(word(0x14) == 5)) host.preloadGlyphs(true);
        retailMenuUpdateLocalization(menu);
        host.playSound(0xd6);
        host.sampleAndSavePreferences();
        event.handled = true;
    } else if (event.name == "btnLeft") {
        int32_t selection = static_cast<int32_t>(static_cast<uint32_t>(old) - 1u);
        if (selection < 0) selection = 5;
        setWord(0x14, selection);
        event.handled = true;
    } else if (event.name == "btnRight") {
        // __aeabi_idivmod of old + 1 by 6: the C remainder (negative for a negative dividend).
        setWord(0x14, static_cast<int32_t>(static_cast<uint32_t>(old) + 1u) % 6);
        event.handled = true;
    } else {
        return;
    }
    if (word(0x14) == old) return;
    host.playSound(0xdc);
    updateLocalization();
}

// ---------------------------------------------------------------- OG-479: the pause-menu submenu widgets

// Widgets::Arrows::OnEvent 0x2f0249 (+0x14 the page count, +0x18 the current page): MenuWidget::OnEvent (nothing); a
// release (type 6) named "btnArrowLeft" (0x41b6c8) plays 0xdc in the SoundManager +0x8c bracket and, with a count > 0,
// steps the page back (count - 1 below 0); "btnArrowRight" (0x41b6d8) plays 0xdc and, with a count > 0, sets the page to
// (page + 1) % count (__aeabi_idivmod). Either is handled; then (handled) this vt+0x18 and, with a listener, its vt+0x34
// Notify(this, 1).
void RetailMenuWidget::arrowsOnEvent(RetailFxEvent& event)
{
    if (event.type != 6) return;
    auto& host = menu.manager.renderFx();
    const int32_t count = word(0x14);
    if (event.name == "btnArrowLeft") {
        host.playSound(0xdc);
        if (count > 0) {
            setWord(0x18, static_cast<int32_t>(static_cast<uint32_t>(word(0x18)) - 1u));
            if (word(0x18) < 0) setWord(0x18, count - 1);
        }
        event.handled = true;
    } else if (event.name == "btnArrowRight") {
        host.playSound(0xdc);
        if (count > 0) setWord(0x18, static_cast<int32_t>(static_cast<uint32_t>(word(0x18)) + 1u) % count);
        event.handled = true;
    }
    if (!event.handled) return;
    updateLocalization();
    if (listener) listener->notify(this, 1);
}

// Widgets::Arrows::UpdateLocalization 0x2ecc15: MenuWidget::UpdateLocalization (nothing), then RenderFX::FormatText(
// "widgetArrows.text", "%d/%d", +0x18 + 1, +0x14) 0x3eeca9 (SetText(.., false)).
void RetailMenuWidget::arrowsUpdateLocalization()
{
    const std::string text = std::to_string(static_cast<int32_t>(static_cast<uint32_t>(word(0x18)) + 1u)) + "/" +
                             std::to_string(word(0x14));
    setPathText("widgetArrows.text", text.c_str(), false, 0, "Widgets::Arrows::UpdateLocalization 0x2ecc15");
}

// Widgets::Title::UpdateLocalization 0x2ec0dd: MenuWidget::UpdateLocalization (nothing); when +0x14 != -1
// RenderFX::SetText("widgetTitle.text", StringManager::getString(+0x14), true).
void RetailMenuWidget::titleUpdateLocalization()
{
    const char* site = "Widgets::Title::UpdateLocalization 0x2ec0dd";
    const int32_t id = word(0x14);
    if (id != -1) setPathText("widgetTitle.text", localizedString(id, site), true, id, site);
}

// Widgets::Title::SetIcon 0x2ecbdd: RenderFX::GotoFrame("widgetTitle.icon", icon, false) 0x3ee1c1, or for NULL
// GotoFrame("widgetTitle.icon", 0, false) 0x3ee1a1.
void RetailMenuWidget::titleSetIcon(const char* icon)
{
    if (icon) menu.gotoFrame("widgetTitle.icon", icon, false);
    else menu.gotoFrame("widgetTitle.icon", 0, false);
}

void RetailMenuWidget::missionSetScript(std::optional<uint32_t> script)
{
    if (script && *script >= 0x7fffffffu)
        throw RetailMenuError("Widgets::Mission::SetScript 0x2ebf05: the script identity " + std::to_string(*script) +
                              " does not fit the +0x14 field encoding (identity + 1).");
    setWord(0x14, script ? static_cast<int32_t>(*script + 1) : 0);
}

namespace {
std::optional<uint32_t> missionScript(const RetailMenuWidget& mission)
{
    const int32_t stored = mission.word(0x14);
    if (stored == 0) return std::nullopt;
    return static_cast<uint32_t>(stored - 1);
}
} // namespace

// Widgets::Mission::OnEvent 0x2ed215 (no MenuWidget::OnEvent call): a release (type 6) named "btnStartMission"
// (0x41b6f8): with a script (+0x14), its start (Script::peekCommand(0); opcode 64: ScriptManager::findObject, and for a
// found object PlayerTest::teleportTo, GSInGameMenu::skipFadeIn, ScriptManager::missionSkipFadeOut:
// RetailMenuHost::startMissionScript), MenuManager::popTo("Map", true, true) 0x2e6419 and
// ScriptManager::finishReviveAnims; handled either way.
void RetailMenuWidget::missionOnEvent(RetailFxEvent& event)
{
    if (event.type != 6 || event.name != "btnStartMission") return;
    if (const auto script = missionScript(*this)) {
        auto& host = menu.manager.renderFx();
        host.startMissionScript(*script);
        menu.manager.popTo("Map", true, true);
        host.finishReviveAnims();
    }
    event.handled = true;
}

// Widgets::Mission::UpdateLocalization 0x2ed8ad: MenuWidget::UpdateLocalization (nothing); the record = script ?
// ScriptManager::getMission()->mission(script->getMissionId()) : NULL; then on the widget's RenderFX (+0x8):
// SetVisible of "widgetMission.txtObjective" (record), "txtMessage" (no record), "txtLocationTitle",
// "txtLocationValue", "txtTypeTitle", "txtTypeValue", "txtCashRewardTitle", "txtCashRewardValue" and "iconNPC" (record);
// SetEnabled("widgetMission.btnStartMission", record); SetText("widgetMission.btnStartMission.text",
// getString(0x103e), true); with a record: txtObjective = getString(+28), txtLocationTitle = getString(0x103f),
// txtLocationValue = getString(+20), txtTypeTitle = getString(0x1040), txtTypeValue = getString(+32),
// txtCashRewardTitle = getString(0x1043), txtCashRewardValue = StringManager::formatAmount(+4, false, true) 0x34b3c5
// (all html) and GotoFrame("widgetMission.iconNPC", the +12 contact label, false); else txtMessage =
// getString(0x104b).
void RetailMenuWidget::missionUpdateLocalization()
{
    const char* site = "Widgets::Mission::UpdateLocalization 0x2ed8ad";
    auto& host = menu.manager.renderFx();
    const auto script = missionScript(*this);
    const std::optional<RetailMenuMissionRecord> record = script ? host.scriptMission(*script) : std::nullopt;
    const bool has = record.has_value();
    menu.setVisible("widgetMission.txtObjective", has);
    menu.setVisible("widgetMission.txtMessage", !has);
    menu.setVisible("widgetMission.txtLocationTitle", has);
    menu.setVisible("widgetMission.txtLocationValue", has);
    menu.setVisible("widgetMission.txtTypeTitle", has);
    menu.setVisible("widgetMission.txtTypeValue", has);
    menu.setVisible("widgetMission.txtCashRewardTitle", has);
    menu.setVisible("widgetMission.txtCashRewardValue", has);
    menu.setVisible("widgetMission.iconNPC", has);
    menu.setEnabled("widgetMission.btnStartMission", has);
    const auto text = [&](const char* path, int32_t id) { setPathText(path, localizedString(id, site), true, id, site); };
    text("widgetMission.btnStartMission.text", 0x103e);
    if (!has) {
        text("widgetMission.txtMessage", 0x104b);
        return;
    }
    text("widgetMission.txtObjective", record->objective);
    text("widgetMission.txtLocationTitle", 0x103f);
    text("widgetMission.txtLocationValue", record->location);
    text("widgetMission.txtTypeTitle", 0x1040);
    text("widgetMission.txtTypeValue", record->type);
    text("widgetMission.txtCashRewardTitle", 0x1043);
    const std::string cash = host.formatAmount(record->cashReward, false, true);
    setPathText("widgetMission.txtCashRewardValue", cash.c_str(), true, 0, site);
    menu.gotoFrame("widgetMission.iconNPC", record->contact.c_str(), false);
}

namespace {
// Widgets::Controls::s_choiceSteerings / s_choiceThrottles (value, text id), in menu order.
struct ControlChoice { int32_t value, textId; };
constexpr ControlChoice controlSteerings[3] = {{0x200000, 0x101b}, {0x800000, 0x101a}, {2, 0x1018}};
constexpr ControlChoice controlThrottles[2] = {{0x1c0000, 0x101b}, {0x30004, 0x101c}};
// The entry before each table (index -1): the last word of .rodata's "btnArrowRight" string (0x41b684) and
// s_choiceSteerings[2] (0x41b698, s_choiceThrottles 0x41b6a0 follows it).
constexpr int32_t controlSteeringTextBefore = 0x74, controlThrottleTextBefore = 0x1018;
} // namespace

// Widgets::Controls::UpdateLocalization 0x2ee6ed (+0x14 the steering choice, +0x18 the throttle choice, constructed -1):
// MenuWidget::UpdateLocalization (nothing); +0x14 == -1: the first s_choiceSteerings index whose value is CHudManager
// +0x18; +0x18 == -1: the s_choiceThrottles index of CHudManager +0x1c; then RenderFX::SetText (html) of
// "widgetControls.steering.txtTitle" = getString(0x1018), ".steering.txtValue" = getString(s_choiceSteerings[+0x14]
// .textId), ".throttle.txtTitle" = getString(0x1019), ".throttle.txtValue" = getString(s_choiceThrottles[+0x18]
// .textId). A HUD mode outside the table leaves -1, and the original shows the text id it finds before the table. OG-647: a
// restart reaches that. Going back to the accelerometer makes CHudManager::setSteeringMode store throttle 0x400008, which
// is saved but not in s_choiceThrottles, so the throttle line then shows string 0x1018 until the player changes it.
void RetailMenuWidget::controlsUpdateLocalization()
{
    const char* site = "Widgets::Controls::UpdateLocalization 0x2ee6ed";
    auto& host = menu.manager.renderFx();
    if (word(0x14) == -1) {
        const int32_t steering = host.steeringMode();
        for (int32_t i = 0; i < 3; ++i)
            if (controlSteerings[i].value == steering) {
                setWord(0x14, i);
                break;
            }
    }
    if (word(0x18) == -1) {
        const int32_t throttle = host.throttleMode();
        for (int32_t i = 0; i < 2; ++i)
            if (controlThrottles[i].value == throttle) {
                setWord(0x18, i);
                break;
            }
    }
    const int32_t steering = word(0x14), throttle = word(0x18);
    if (steering < -1 || steering > 2 || throttle < -1 || throttle > 1)
        throw RetailMenuError(std::string(site) + ": the steering / throttle choices are " + std::to_string(steering) +
                              " / " + std::to_string(throttle) + ", which no code of the original stores.");
    const auto text = [&](const char* path, int32_t id) { setPathText(path, localizedString(id, site), true, id, site); };
    text("widgetControls.steering.txtTitle", 0x1018);
    text("widgetControls.steering.txtValue", steering < 0 ? controlSteeringTextBefore : controlSteerings[steering].textId);
    text("widgetControls.throttle.txtTitle", 0x1019);
    text("widgetControls.throttle.txtValue", throttle < 0 ? controlThrottleTextBefore : controlThrottles[throttle].textId);
}

// Widgets::Controls::OnEvent 0x2efda5 (no MenuWidget::OnEvent call): a release (type 6): direction 1 for "btnRight",
// -1 for "btnLeft", else 0; a direction plays 0xdc in the SoundManager +0x8c bracket; then by strstr of
// RenderFX::Event::GetCharacterPath: "steering": +0x14 += direction, 2 below 0 else % 3, CHudManager::setSteeringMode(
// s_choiceSteerings[+0x14].value); else "throttle": +0x18 += direction, 1 below 0 else % 2, setThrottleMode(
// s_choiceThrottles[+0x18].value). Every release is handled. Then, whenever the event is handled, a stack Preferences,
// Preferences::SampleAndSave(GetDefaultFilename()) 0x3438e5 and this vt+0x18.
void RetailMenuWidget::controlsOnEvent(RetailFxEvent& event)
{
    auto& host = menu.manager.renderFx();
    if (event.type == 6) {
        const int32_t direction = event.name == "btnRight" ? 1 : event.name == "btnLeft" ? -1 : 0;
        if (direction) host.playSound(0xdc);
        const std::string path = menu.characterPath(event.character);
        if (path.find("steering") != std::string::npos) {
            int32_t selection = static_cast<int32_t>(static_cast<uint32_t>(word(0x14)) + static_cast<uint32_t>(direction));
            selection = selection < 0 ? 2 : selection % 3;
            setWord(0x14, selection);
            host.setSteeringMode(controlSteerings[selection].value);
        } else if (path.find("throttle") != std::string::npos) {
            int32_t selection = static_cast<int32_t>(static_cast<uint32_t>(word(0x18)) + static_cast<uint32_t>(direction));
            selection = selection < 0 ? 1 : selection % 2;
            setWord(0x18, selection);
            host.setThrottleMode(controlThrottles[selection].value);
        }
        event.handled = true;
    }
    if (!event.handled) return;
    host.sampleAndSavePreferences();
    updateLocalization();
}

// Widgets::GameSetting::OnEvent 0x2efafd: MenuWidget::OnEvent (nothing); with a listener, a release (type 6) named
// "btnLeft" plays 0xdc (SoundManager +0x8c bracket) and notifies 2, "btnRight" plays 0xdc and notifies 3, "btnOk" plays
// 0xd6 and notifies 1 (the listener's vt+0x34); each is handled.
void RetailMenuWidget::gameSettingOnEvent(RetailFxEvent& event)
{
    if (!listener || event.type != 6) return;
    auto& host = menu.manager.renderFx();
    int32_t message;
    if (event.name == "btnLeft") {
        host.playSound(0xdc);
        message = 2;
    } else if (event.name == "btnRight") {
        host.playSound(0xdc);
        message = 3;
    } else if (event.name == "btnOk") {
        host.playSound(0xd6);
        message = 1;
    } else {
        return;
    }
    listener->notify(this, message);
    event.handled = true;
}

// Widgets::GameSetting::UpdateLocalization 0x2ed575 (no MenuWidget::UpdateLocalization call): +0x14 != -1:
// SetText("widgetGameSetting.txtTitle", getString(+0x14), true); +0x18 != -1: SetText("widgetGameSetting.txtValue",
// getString(+0x18), true).
void RetailMenuWidget::gameSettingUpdateLocalization()
{
    const char* site = "Widgets::GameSetting::UpdateLocalization 0x2ed575";
    if (const int32_t id = word(0x14); id != -1)
        setPathText("widgetGameSetting.txtTitle", localizedString(id, site), true, id, site);
    if (const int32_t id = word(0x18); id != -1)
        setPathText("widgetGameSetting.txtValue", localizedString(id, site), true, id, site);
}

// Widgets::GameSetting::ShowSelection 0x2ec271 / HideSelection 0x2ec21d: RenderFX::SetVisible of
// "widgetGameSetting.btnLeft", ".btnRight", ".txtValue" and ".selectionBackground".
void RetailMenuWidget::gameSettingShowSelection()
{
    for (const char* path : {"widgetGameSetting.btnLeft", "widgetGameSetting.btnRight", "widgetGameSetting.txtValue",
                             "widgetGameSetting.selectionBackground"})
        menu.setVisible(path, true);
}

void RetailMenuWidget::gameSettingHideSelection()
{
    for (const char* path : {"widgetGameSetting.btnLeft", "widgetGameSetting.btnRight", "widgetGameSetting.txtValue",
                             "widgetGameSetting.selectionBackground"})
        menu.setVisible(path, false);
}

// Widgets::GameSetting::ShowButtonOk 0x2ed5cd: SetVisible("widgetGameSetting.btnOk", true), then
// SetText("widgetGameSetting.btnOk.text", getString(0x102b), true). HideButtonOk 0x2ec1fd: SetVisible(.., false).
void RetailMenuWidget::gameSettingShowButtonOk()
{
    const char* site = "Widgets::GameSetting::ShowButtonOk 0x2ed5cd";
    menu.setVisible("widgetGameSetting.btnOk", true);
    setPathText("widgetGameSetting.btnOk.text", localizedString(0x102b, site), true, 0x102b, site);
}

void RetailMenuWidget::gameSettingHideButtonOk() { menu.setVisible("widgetGameSetting.btnOk", false); }

// Widgets::GameSetting::SetValue 0x2ec08d: +0x18 = -1, SetText("widgetGameSetting.txtValue", value, true).
void RetailMenuWidget::gameSettingSetValue(const char* value)
{
    setWord(0x18, -1);
    setPathText("widgetGameSetting.txtValue", value, true, -1, "Widgets::GameSetting::SetValue 0x2ec08d");
}

// Widgets::GameSetting::SetTitle 0x2ec0b5: a non-NULL title is SetText("widgetGameSetting.txtTitle", title, true).
void RetailMenuWidget::gameSettingSetTitle(const char* title)
{
    if (title) setPathText("widgetGameSetting.txtTitle", title, true, -1, "Widgets::GameSetting::SetTitle 0x2ec0b5");
}

namespace {
RetailFxRef achievementsAnim(const RetailMenuWidget& widget)
{
    for (const auto& [offset, ref] : widget.references)
        if (offset == 0x28) return ref;
    throw RetailMenuError("Widgets::Achievements: +0x28 (widgetAchievements.content.anim) was never stored.");
}

// The page step of Widgets::Achievements (Show, Update, OnEvent): count ? (page + step) % (count + 2) : 0
// (__aeabi_idivmod: the C remainder).
int32_t achievementsStep(int32_t page, int32_t step, int32_t count)
{
    if (!count) return 0;
    return static_cast<int32_t>(static_cast<uint32_t>(page) + static_cast<uint32_t>(step)) % (count + 2);
}
} // namespace

// Widgets::Achievements::Show 0x2ece59 (+0x14 the first row, +0x8c the category's achievement count, +0x28 the anim):
// MenuWidget::Show, +0x14 = +0x8c, this vt+0x18, +0x14 = step(+0x14, 1), RenderFX::GotoFrame(+0x28, 0, true) 0x3ec2dd.
void RetailMenuWidget::achievementsShow()
{
    baseShow();
    setWord(0x14, word(0x8c));
    updateLocalization();
    setWord(0x14, achievementsStep(word(0x14), 1, word(0x8c)));
    menu.gotoFrame(achievementsAnim(*this), 0, true);
}

// Widgets::Achievements::Reset 0x2ec3b5: +0x14 = +0x8c, GotoFrame(+0x28, 0, true). Enable 0x2ed10d: MenuWidget::Enable,
// then Reset.
void RetailMenuWidget::achievementsReset()
{
    setWord(0x14, word(0x8c));
    menu.gotoFrame(achievementsAnim(*this), 0, true);
}

// Widgets::Achievements::Disable 0x2ef01d: MenuWidget::Disable, +0x20 = +0x28 vt+0x12c get_current_frame,
// GotoFrame(+0x28, +0x20, false).
void RetailMenuWidget::achievementsDisable()
{
    const RetailFxRef anim = achievementsAnim(*this);
    setWord(0x20, menu.fx.currentFrame(anim));
    menu.gotoFrame(anim, word(0x20), false);
}

// Widgets::Achievements::Update(advanceFirst) 0x2ebf79 (Menus::InfoAchievements::OnFSCommand's "UpdateAchievements"):
// nothing while +0x28 vt+0x8c get_play_state is not 0 (PLAY); else (advanceFirst) +0x14 = step(+0x14, 1), this vt+0x18,
// +0x14 = step(+0x14, 1).
void RetailMenuWidget::achievementsUpdate(bool advanceFirst)
{
    if (menu.fx.playState(achievementsAnim(*this)) != 0) return;
    if (advanceFirst) setWord(0x14, achievementsStep(word(0x14), 1, word(0x8c)));
    updateLocalization();
    setWord(0x14, achievementsStep(word(0x14), 1, word(0x8c)));
}

// Widgets::Achievements::SetCategory 0x2ee67d: +0x24 = category, +0x8c = 0; for each id below
// AchievementManager::s_achievementCount (read once) whose getAchievementFromID(id) +0 equals +0x24: +0x2c[+0x8c] = id,
// +0x8c += 1; then +0x14 = +0x8c. The id table holds 24 entries (+0x2c..+0x88): a 25th would land on +0x8c, which stops
// here.
void RetailMenuWidget::achievementsSetCategory(int32_t category)
{
    auto& host = menu.manager.renderFx();
    setWord(0x24, category);
    setWord(0x8c, 0);
    const int32_t count = host.achievementCount();
    for (int32_t id = 0; id < count; ++id) {
        if (host.achievement(id).category != word(0x24)) continue;
        const int32_t at = word(0x8c);
        if (at >= 24)
            throw RetailMenuError("Widgets::Achievements::SetCategory 0x2ee67d: category " + std::to_string(category) +
                                  " has more than the 24 achievement ids of +0x2c..+0x88 (the 25th overwrites +0x8c).");
        setWord(0x2c + 4 * static_cast<uint32_t>(at), id);
        setWord(0x8c, at + 1);
    }
    setWord(0x14, word(0x8c));
}

// Widgets::Achievements::OnEvent 0x2eeda1 (no MenuWidget::OnEvent call), only for an event named "btnScroll" (0x41b2d0):
//   type 5 (drag): the event character's world matrix (character::get_world_matrix 0x3a9cdc) transforms the event point
//     (+0xc, +0x10) (gameswf::matrix::transform 0x3debc8); with +0x18 == -1: +0x18 = f2iz(y / 20.0f + i2f(+0x28 vt+0x12c
//     get_current_frame)) and +0x1c = +0x14 - 1; offset = f2iz(i2f(+0x18) + y / -20.0f); pages = offset / 70 (minus
//     one for a negative offset); page = count ? (+0x1c + pages) % (count + 2) : 0; a page other than +0x14 is stored
//     (count + 2 added below 0) and this vt+0x18 runs; +0x20 = offset % 70, or 69 - |offset % 70| for a negative
//     offset; GotoFrame(+0x28, +0x20, false).
//   type 6 (release): MenuManager::clearFocus 0x2e44ed, then as type 1.
//   type 1 (focus out): a playing (+0x28 vt+0x8c != 0) anim is GotoFrame(+0x28, +0x20, true); +0x18 = -1; +0x14 =
//     count ? (+0x14 + (type != 6)) % (count + 2) : 0.
// The event is handled (+0x24 = 1) for every type.
void RetailMenuWidget::achievementsOnEvent(RetailFxEvent& event)
{
    const int32_t count = word(0x8c);
    scrollOnEvent(event, "btnScroll", achievementsAnim(*this), 70, count + 2, count == 0, true);
}

// OG-481: the drag list body Widgets::Achievements::OnEvent 0x2eeda1, Widgets::Statistics::OnEvent 0x2eec15 and
// Widgets::About::OnEvent 0x2ee811 share (+0x14 the first row, +0x18 the drag origin frame, +0x1c the origin row, +0x20
// the anim frame), only for an event named `button`. `frames` is the anim's frames per row (70 / 36 / 20), `modulus` the
// row count (count + 2 / count + 4 / 280); `empty` makes every row step 0 (`count ? ... : 0`), and `wrapNegative`
// stores a negative dragged row plus `modulus` (Achievements / Statistics; About stores it as is).
//   type 5 (drag): the event character's world matrix (character::get_world_matrix 0x3a9cdc) transforms the event point
//     (+0xc, +0x10) (gameswf::matrix::transform 0x3debc8); with +0x18 == -1: +0x18 = f2iz(y / 20.0f + i2f(anim vt+0x12c
//     get_current_frame)) and +0x1c = +0x14 - 1; offset = f2iz(i2f(+0x18) + y / -20.0f); rows = offset / frames (minus
//     one for a negative offset); row = empty ? 0 : (+0x1c + rows) % modulus; a row other than +0x14 is stored and this
//     vt+0x18 runs; +0x20 = offset % frames, or frames - 1 - |offset % frames| for a negative offset; GotoFrame(anim,
//     +0x20, false).
//   type 6 (release): MenuManager::clearFocus 0x2e44ed, then as type 1.
//   type 1 (focus out): a playing (anim vt+0x8c != 0) anim is GotoFrame(anim, +0x20, true); +0x18 = -1; +0x14 =
//     empty ? 0 : (+0x14 + (type != 6)) % modulus.
// The event is handled (+0x24 = 1) for every type.
void RetailMenuWidget::scrollOnEvent(RetailFxEvent& event, const char* button, RetailFxRef anim, int32_t frames,
                                     int32_t modulus, bool empty, bool wrapNegative)
{
    if (event.name != button) return;
    const auto step = [&](int32_t row, int32_t delta) {
        if (empty) return 0;
        return static_cast<int32_t>(static_cast<uint32_t>(row) + static_cast<uint32_t>(delta)) % modulus;
    };
    if (event.type == 5) {
        const RetailFxMatrix matrix = menu.fx.worldMatrix(event.character);
        const float y = retailFxTransform(matrix, event.x, event.y)[1];
        if (word(0x18) == -1) {
            const float mouseFrame = y / 20.0f;
            setWord(0x18, retailF2iz(mouseFrame + static_cast<float>(menu.fx.currentFrame(anim))));
            setWord(0x1c, static_cast<int32_t>(static_cast<uint32_t>(word(0x14)) - 1u));
        }
        const int32_t old = word(0x14);
        const int32_t offset = retailF2iz(static_cast<float>(word(0x18)) + y / -20.0f);
        int32_t rows = offset / frames;
        if (offset < 0) --rows;
        const int32_t row = step(word(0x1c), rows);
        if (row != old) {
            setWord(0x14, wrapNegative && row < 0 ? modulus + row : row);
            updateLocalization();
        }
        if (offset < 0) {
            const int32_t remainder = offset % frames;
            setWord(0x20, frames - 1 - (remainder < 0 ? -remainder : remainder));
        } else {
            setWord(0x20, offset % frames);
        }
        menu.gotoFrame(anim, word(0x20), false);
    } else if (event.type == 6 || event.type == 1) {
        if (event.type == 6) retailMenuClearFocus(menu);
        if (menu.fx.playState(anim) != 0) menu.gotoFrame(anim, word(0x20), true);
        setWord(0x18, -1);
        setWord(0x14, step(word(0x14), event.type != 6 ? 1 : 0));
    }
    event.handled = true;
}

// Widgets::Achievements::UpdateLocalization 0x2ee489 (no MenuWidget::UpdateLocalization call): for row 0..3, index =
// (+0x14 + row) % (+0x8c + 2) (count + 2 added below 0); index < +0x8c: the achievement getAchievementFromID(+0x2c[index]):
//   MenuManager::setMenuFXText("widgetAchievements.content.anim.btnScroll.entry<row>.txtTitle", getString(+16), true,
//   false) 0x2e462c; ".txtDescription" = getString(+12), wrapped as "<font color=\"#FFFF99\">%s</font>" (sprintf into
//   0x200 bytes) when the +20 flags bit 1 (completed) is set; RenderFX::SetVisible(".icon", true), GotoFrame(".icon",
//   completed ? "unlock" : "lock", false); RenderFX::InvokeASCallback("...entry<row>", "updateLayout") 0x3ef11d;
// else ".txtTitle" and ".txtDescription" = "" (not html) and SetVisible(".icon", false).
void RetailMenuWidget::achievementsUpdateLocalization()
{
    const char* site = "Widgets::Achievements::UpdateLocalization 0x2ee489";
    auto& host = menu.manager.renderFx();
    const auto fxText = [&](const std::string& path, const char* text, bool html, int32_t id) {
        const RetailFxRef field = menu.host.find(path.c_str());
        if (!field || !menu.host.isEditText(field)) return;
        if (!text)
            throw RetailMenuError(std::string(site) + ": StringManager::getString 0x34bb5d(" +
                                  hex(static_cast<uint32_t>(id)) + ") is NULL and MenuManager::setMenuFXText 0x2e462c "
                                  "sets it on the edit text \"" + path + "\".");
        menu.manager.setMenuFXText(field, text, html, false);
    };
    for (int32_t row = 0; row < 4; ++row) {
        const int32_t count = word(0x8c);
        int32_t index = static_cast<int32_t>(static_cast<uint32_t>(word(0x14)) + static_cast<uint32_t>(row)) % (count + 2);
        if (index < 0) index += count + 2;
        const std::string entry = "widgetAchievements.content.anim.btnScroll.entry" + std::to_string(row);
        if (index < count) {
            const RetailMenuAchievement achievement = host.achievement(word(0x2c + 4 * static_cast<uint32_t>(index)));
            fxText(entry + ".txtTitle", localizedString(achievement.title, site), true, achievement.title);
            const char* description = localizedString(achievement.description, site);
            if (achievement.completed) {
                if (!description)
                    throw RetailMenuError(std::string(site) + ": StringManager::getString 0x34bb5d(" +
                                          hex(static_cast<uint32_t>(achievement.description)) +
                                          ") is NULL and the original sprintf()s it with \"%s\".");
                const std::string wrapped = std::string("<font color=\"#FFFF99\">") + description + "</font>";
                if (wrapped.size() >= 0x200)
                    throw RetailMenuError(std::string(site) + ": the " + std::to_string(wrapped.size()) +
                                          "-byte description overruns the original's 0x200-byte sprintf buffer.");
                fxText(entry + ".txtDescription", wrapped.c_str(), true, achievement.description);
            } else {
                fxText(entry + ".txtDescription", description, true, achievement.description);
            }
            menu.setVisible((entry + ".icon").c_str(), true);
            menu.gotoFrame((entry + ".icon").c_str(), achievement.completed ? "unlock" : "lock", false);
            menu.fx.invokeASCallback(menu.host.find(entry.c_str()), "updateLayout");
        } else {
            fxText(entry + ".txtTitle", "", false, -1);
            fxText(entry + ".txtDescription", "", false, -1);
            menu.setVisible((entry + ".icon").c_str(), false);
        }
    }
}

// OG-481: Widgets::Corruption::OnEvent 0x2ed139 (no MenuWidget::OnEvent call): only a release (type 6) named "btnCorrupt"
// (0x41ab24): a non-NULL +0xc listener gets vt+0x34 Notify(this, 1); the event is handled (+0x24 = 1).
void RetailMenuWidget::corruptionOnEvent(RetailFxEvent& event)
{
    if (event.type != 6 || event.name != "btnCorrupt") return;
    if (listener) listener->notify(this, 1);
    event.handled = true;
}

// OG-481: Widgets::Corruption::UpdateLocalization 0x2ef0b1 (+0x14 the wanted level; no MenuWidget::UpdateLocalization
// call): RenderFX::GotoFrame("widgetCorruption.badges", +0x14, false) 0x3ee1a1; SetVisible(".txtTitle", ".txtSlash",
// ".txtPrice", ".txtValue", ".txtPerBadge", +0x14 != 0) and SetEnabled(".btnCorrupt", +0x14 != 0); SetText(
// ".btnCorrupt.text", getString(0x1050), true); SetVisible(".badges.txtWantedLevel0", +0x14 == 0). Level 0:
// SetText(".badges.txtWantedLevel0", getString(0x104d), true). Else affordable = PlayerTest::isRichAsCroesus ||
// PlayerTest +0x1a4 > 1499: SetText(".txtTitle", getString(0x104c)), (".txtSlash", "/" 0x4361d0), SetEnabled(
// ".btnCorrupt", affordable), (".txtPrice", getString(0x104e)), (".txtPerBadge", getString(0x104f)), (".txtValue",
// StringManager::formatAmount(1500, true, true) 0x34b3c5), each html.
void RetailMenuWidget::corruptionUpdateLocalization()
{
    const char* site = "Widgets::Corruption::UpdateLocalization 0x2ef0b1";
    auto& host = menu.manager.renderFx();
    const int32_t level = word(0x14);
    const bool shown = level != 0;
    menu.gotoFrame("widgetCorruption.badges", level, false);
    menu.setVisible("widgetCorruption.txtTitle", shown);
    menu.setVisible("widgetCorruption.txtSlash", shown);
    menu.setVisible("widgetCorruption.txtPrice", shown);
    menu.setVisible("widgetCorruption.txtValue", shown);
    menu.setVisible("widgetCorruption.txtPerBadge", shown);
    menu.setEnabled("widgetCorruption.btnCorrupt", shown);
    const auto text = [&](const char* path, int32_t id) {
        setPathText(path, localizedString(id, site), true, id, site);
    };
    text("widgetCorruption.btnCorrupt.text", 0x1050);
    menu.setVisible("widgetCorruption.badges.txtWantedLevel0", !shown);
    if (!shown) {
        text("widgetCorruption.badges.txtWantedLevel0", 0x104d);
        return;
    }
    const bool affordable = host.richAsCroesus() || host.playerCash() > 0x5db;
    text("widgetCorruption.txtTitle", 0x104c);
    setPathText("widgetCorruption.txtSlash", "/", true, -1, site);
    menu.setEnabled("widgetCorruption.btnCorrupt", affordable);
    text("widgetCorruption.txtPrice", 0x104e);
    text("widgetCorruption.txtPerBadge", 0x104f);
    const std::string price = host.formatAmount(0x5dc, true, true);
    setPathText("widgetCorruption.txtValue", price.c_str(), true, -1, site);
}

// ---------------------------------------------------------------- OG-483: the shop widgets

// Widgets::IGMenu::HideButtons 0x2ec2c5: RenderFX::SetVisible("widgetIGMenu.groupBoutons.btnMenu%d" 0x41a6f8, false)
// 0x3ee2ad for i 0..4.
void RetailMenuWidget::igMenuHideButtons()
{
    for (int32_t i = 0; i < 5; ++i) menu.setVisible(igMenuButtonPath(i).c_str(), false);
}

// Widgets::Shop::Reset 0x2eef25: the four (+0x14 + 0xc i) items' text id = -1, value = 0, flags = 0.
void RetailMenuWidget::shopReset()
{
    for (uint32_t at = 0x14; at != 0x44; at += 0xc) {
        setWord(at, -1);
        setWord(at + 4, 0);
        setWord(at + 8, 0);
    }
}

// Widgets::Shop::SetItem(index, textId, value, frame, flags) 0x2ecb21: an index above 3 (unsigned) does nothing; else
// the item's +0 text id, +4 value and +8 flags are stored and a non-NULL frame is RenderFX::GotoFrame(sprintf(
// "widgetShop.btnItem%d.icon" 0x41a9bc, index), frame, false) 0x3ee1c1.
void RetailMenuWidget::shopSetItem(uint32_t index, int32_t textId, int32_t value, const char* frame, int32_t flags)
{
    if (index > 3) return;
    const uint32_t at = 0x14 + 0xc * index;
    setWord(at, textId);
    setWord(at + 4, value);
    setWord(at + 8, flags);
    if (!frame) return;
    const std::string path = "widgetShop.btnItem" + std::to_string(index) + ".icon";
    menu.gotoFrame(path.c_str(), frame, false);
}

// Widgets::Shop::OnEvent 0x2ed17d (no MenuWidget::OnEvent call): only a release (type 6) whose name contains "btnItem"
// (strstr, 0x41ab30): +0x44 = name[7] - '0' (the name's own eighth byte); the +0xc listener's vt+0x34 Notify(this, 1)
// when there is one; handled (+0x24 = 1).
void RetailMenuWidget::shopOnEvent(RetailFxEvent& event)
{
    if (event.type != 6) return;
    if (event.name.find("btnItem") == std::string::npos) return;
    setWord(0x44, static_cast<int32_t>(static_cast<unsigned char>(event.name.c_str()[7])) - '0');
    if (listener) listener->notify(this, 1);
    event.handled = true;
}

// Widgets::Shop::UpdateLocalization 0x2ed6bd (no MenuWidget::UpdateLocalization call): for each item i 0..3 (+0x14 +
// 0xc i: text id, value, flags): RenderFX::SetVisible("widgetShop.btnItem%d" 0x41ac58, flags & 4); for a shown item:
// SetText("...btnItem%d.txtName" 0x41ac70, text id == -1 ? "" : getString(text id), true), SetText("...txtPrice"
// 0x41ac90, StringManager::formatAmount(value, true, true) 0x34b3c5, true), RenderFX::SetEnabled("widgetShop.btnItem%d",
// flags & 1) 0x3ee275 and SetText("...txtAvailability" 0x41acb0, +0x48 == -1 || flags & 2 ? "" : getString(+0x48),
// true).
void RetailMenuWidget::shopUpdateLocalization()
{
    const char* site = "Widgets::Shop::UpdateLocalization 0x2ed6bd";
    auto& host = menu.manager.renderFx();
    for (uint32_t i = 0; i < 4; ++i) {
        const uint32_t at = 0x14 + 0xc * i;
        const int32_t textId = word(at), value = word(at + 4), flags = word(at + 8);
        const std::string button = "widgetShop.btnItem" + std::to_string(i);
        menu.setVisible(button.c_str(), (flags & 4) != 0);
        if (!(flags & 4)) continue;
        setPathText((button + ".txtName").c_str(), textId == -1 ? "" : localizedString(textId, site), true, textId, site);
        const std::string price = host.formatAmount(value, true, true);
        setPathText((button + ".txtPrice").c_str(), price.c_str(), true, -1, site);
        menu.setEnabled(button.c_str(), (flags & 1) != 0);
        const int32_t availability = word(0x48);
        setPathText((button + ".txtAvailability").c_str(),
                    availability == -1 || (flags & 2) ? "" : localizedString(availability, site), true, availability,
                    site);
    }
}

// Widgets::Achievement::UpdateLocalization 0x2ede5d: MenuWidget::UpdateLocalization (nothing); RenderFX::SetText(
// "widgetAchievement.anim.txtAchievement" 0x41af58, getString(0x308c), true) and ("widgetAchievement.anim.txtName"
// 0x41af80, getString(+0x14, the achievement's title id), true).
void RetailMenuWidget::achievementUpdateLocalization()
{
    const char* site = "Widgets::Achievement::UpdateLocalization 0x2ede5d";
    setPathText("widgetAchievement.anim.txtAchievement", localizedString(0x308c, site), true, 0x308c, site);
    const int32_t title = word(0x14);
    setPathText("widgetAchievement.anim.txtName", localizedString(title, site), true, title, site);
}

// OG-401: Widgets::Achievement::SetIcon 0x2ecbbd: RenderFX::GotoFrame(+0x8, "widgetAchievement.anim.icon" 0x41a9f4,
// icon, false) 0x3ee1c1 (no NULL test of icon; its only caller passes a table string).
void RetailMenuWidget::achievementSetIcon(const char* icon)
{
    if (!icon)
        throw RetailMenuError("Widgets::Achievement::SetIcon 0x2ecbbd: a NULL frame label (RenderFX::GotoFrame 0x3ee1c1 "
                              "passes it to gameswf::character vt+0x90 goto_labeled_frame).");
    menu.gotoFrame("widgetAchievement.anim.icon", icon, false);
}

// ---------------------------------------------------------------- OG-481: the Infos submenu widgets

namespace {
// The row step of Widgets::Statistics (Show, Enable, Update, OnEvent): count ? (row + step) % (count + 4) : 0.
int32_t statisticsStep(int32_t row, int32_t step, int32_t count)
{
    if (!count) return 0;
    return static_cast<int32_t>(static_cast<uint32_t>(row) + static_cast<uint32_t>(step)) % (count + 4);
}

// The row step of Widgets::About (Update, OnEvent): (row + step) % 280 (0x118, the about text count).
int32_t aboutStep(int32_t row, int32_t step)
{
    return static_cast<int32_t>(static_cast<uint32_t>(row) + static_cast<uint32_t>(step)) % 280;
}

// AchievementManager::Stat::formatString(char*) 0x345605 into the caller's 0x20-byte buffer (Widgets::Statistics::
// UpdateLocalization 0x2ee2c1, sp+0x9c):
//   format 0 / 1: strcpy of StringManager::formatAmount(getValue(), true, format == 1) 0x34b3c5 (Application +0x44);
//   format 2: sprintf("%i%" 0x434298, getValue() <= 0): the trailing lone '%' is an undefined conversion, so it stops;
//   format 3: sprintf("%02i:%02i:%02i" 0x43429c, value / 60 / 60, value / 60 % 60, value % 60);
//   any other format leaves the uninitialised buffer, which the caller sets as the text: it stops too.
std::string formatStat(RetailMenuHost& host, const RetailMenuStat& stat, int32_t id, const char* site)
{
    std::string text;
    if (stat.format == 0 || stat.format == 1) {
        text = host.formatAmount(stat.value, true, stat.format == 1);
    } else if (stat.format == 3) {
        char buffer[0x40];
        std::snprintf(buffer, sizeof buffer, "%02i:%02i:%02i", stat.value / 60 / 60, stat.value / 60 % 60,
                      stat.value % 60);
        text = buffer;
    } else {
        throw RetailMenuError(std::string(site) + ": AchievementManager::Stat::formatString 0x345605 of stat " +
                              std::to_string(id) + " has format " + std::to_string(stat.format) +
                              (stat.format == 2 ? " (sprintf \"%i%\" with an undefined trailing conversion)."
                                                : " (no case: the caller's stack buffer stays uninitialised)."));
    }
    if (text.size() >= 0x20)
        throw RetailMenuError(std::string(site) + ": the " + std::to_string(text.size()) + "-byte value of stat " +
                              std::to_string(id) + " overruns the 0x20-byte buffer AchievementManager::Stat::formatString "
                              "0x345605 writes.");
    return text;
}
} // namespace

// Widgets::Statistics::Show 0x2ee409 (+0x14 the first row, +0x60 the listed count, +0x64 the stat ids, +0x24 the anim):
// MenuWidget::Show; +0x14 = +0x60 = 0; for each id below AchievementManager::s_statCount (read once) whose
// getStatFromID(id) +0 bit 0 is set: +0x64[+0x60] = id, +0x60 += 1 (no bound: the 64 ids of +0x64..+0x160 end at the
// 0x164-byte object); +0x14 = +0x60; this vt+0x18; +0x14 = step(+0x14, 1); GotoFrame(+0x24, 0, true).
void RetailMenuWidget::statisticsShow()
{
    const char* site = "Widgets::Statistics::Show 0x2ee409";
    baseShow();
    auto& host = menu.manager.renderFx();
    setWord(0x14, 0);
    setWord(0x60, 0);
    const int32_t count = host.statCount();
    for (int32_t id = 0; id < count; ++id) {
        if (!(host.stat(id).flags & 1)) continue;
        const int32_t at = word(0x60);
        if (at >= 64)
            throw RetailMenuError(std::string(site) + ": a 65th listed stat (id " + std::to_string(id) +
                                  ") is written past the 0x164-byte Widgets::Statistics.");
        setWord(0x64 + 4 * static_cast<uint32_t>(at), id);
        setWord(0x60, at + 1);
    }
    setWord(0x14, word(0x60));
    updateLocalization();
    setWord(0x14, statisticsStep(word(0x14), 1, word(0x60)));
    menu.gotoFrame(widgetReference(*this, 0x24), 0, true);
}

// Widgets::Statistics::Update(advanceFirst) 0x2ebfc5 (Menus::InfoStatistics::OnFSCommand's "UpdateStatistics"): nothing
// while +0x24 vt+0x8c get_play_state is not 0 (PLAY); else (advanceFirst) +0x14 = step(+0x14, 1), this vt+0x18,
// +0x14 = step(+0x14, 1).
void RetailMenuWidget::statisticsUpdate(bool advanceFirst)
{
    if (menu.fx.playState(requiredAnim(*this, "Widgets::Statistics::Update 0x2ebfc5")) != 0) return;
    if (advanceFirst) setWord(0x14, statisticsStep(word(0x14), 1, word(0x60)));
    updateLocalization();
    setWord(0x14, statisticsStep(word(0x14), 1, word(0x60)));
}

// Widgets::Statistics::UpdateLocalization 0x2ee2c1 (no MenuWidget::UpdateLocalization call): for row 0..6, index =
// (+0x14 + row) % (+0x60 + 4) (+0x60 + 4 added below 0); with index < +0x60 the stat getStatFromID(+0x64[index]):
// MenuManager::setMenuFXText("widgetStatistics.anim.btnScroll.entry<2 row>" 0x41b0e0, getString(+8), true, false) and
// ".entry<2 row + 1>" = formatString (true, false); else both entries "" (0x44d91c; html false).
void RetailMenuWidget::statisticsUpdateLocalization()
{
    const char* site = "Widgets::Statistics::UpdateLocalization 0x2ee2c1";
    auto& host = menu.manager.renderFx();
    const auto entry = [](int32_t n) { return "widgetStatistics.anim.btnScroll.entry" + std::to_string(n); };
    const auto fxText = [&](const std::string& path, const char* text, bool html, int32_t id) {
        const RetailFxRef field = menu.host.find(path.c_str());
        if (!field || !menu.host.isEditText(field)) return;
        if (!text)
            throw RetailMenuError(std::string(site) + ": StringManager::getString 0x34bb5d(" +
                                  hex(static_cast<uint32_t>(id)) + ") is NULL and MenuManager::setMenuFXText 0x2e462c "
                                  "sets it on the edit text \"" + path + "\".");
        menu.manager.setMenuFXText(field, text, html, false);
    };
    for (int32_t row = 0; row < 7; ++row) {
        const int32_t count = word(0x60);
        int32_t index = static_cast<int32_t>(static_cast<uint32_t>(word(0x14)) + static_cast<uint32_t>(row)) % (count + 4);
        if (index < 0) index += count + 4;
        if (index < count) {
            const int32_t id = word(0x64 + 4 * static_cast<uint32_t>(index));
            const RetailMenuStat stat = host.stat(id);
            fxText(entry(2 * row), localizedString(stat.title, site), true, stat.title);
            const std::string value = formatStat(host, stat, id, site);
            fxText(entry(2 * row + 1), value.c_str(), true, -1);
        } else {
            fxText(entry(2 * row), "", false, -1);
            fxText(entry(2 * row + 1), "", false, -1);
        }
    }
}

// Widgets::About::Show 0x2ece95: MenuWidget::Show; +0x14 = 0; a NULL +0x24 is RenderFX::Find("widgetAbout.anim"
// 0x41aa84) first; GotoFrame(+0x24, 0, true).
void RetailMenuWidget::aboutShow()
{
    baseShow();
    setWord(0x14, 0);
    if (!widgetReference(*this, 0x24)) setWidgetReference(*this, 0x24, menu.host.find("widgetAbout.anim"));
    menu.gotoFrame(widgetReference(*this, 0x24), 0, true);
}

// Widgets::About::Update(advanceFirst) 0x2ebf35 (Menus::InfoAbout::OnFSCommand's "UpdateAbout"): nothing while +0x24
// vt+0x8c get_play_state is not 0; else (advanceFirst) +0x14 = (+0x14 + 1) % 280, this vt+0x18, +0x14 = (+0x14 + 1) % 280.
void RetailMenuWidget::aboutUpdate(bool advanceFirst)
{
    if (menu.fx.playState(requiredAnim(*this, "Widgets::About::Update 0x2ebf35")) != 0) return;
    if (advanceFirst) setWord(0x14, aboutStep(word(0x14), 1));
    updateLocalization();
    setWord(0x14, aboutStep(word(0x14), 1));
}

// Widgets::About::UpdateLocalization 0x2ed459 (no MenuWidget::UpdateLocalization call): for line 0..11, index =
// (+0x14 + line) % 280 (280 added below 0); strcpy(buffer[0x200], getString(0xb000 + index)); a "%v" (0x41abcc) in it
// is cut there and sprintf("%i.%i.%i" 0x41abd0, 3, 5, 0) is strcat'ed (the version); MenuManager::setMenuFXText(+0x28
// [line] (txtAbout<line>), buffer, true, false) 0x2e45c5.
void RetailMenuWidget::aboutUpdateLocalization()
{
    const char* site = "Widgets::About::UpdateLocalization 0x2ed459";
    for (int32_t line = 0; line < 12; ++line) {
        int32_t index = static_cast<int32_t>(static_cast<uint32_t>(word(0x14)) + static_cast<uint32_t>(line)) % 280;
        if (index < 0) index += 280;
        const int32_t id = 0xb000 + index;
        const char* source = localizedString(id, site);
        if (!source)
            throw RetailMenuError(std::string(site) + ": StringManager::getString 0x34bb5d(" +
                                  hex(static_cast<uint32_t>(id)) + ") is NULL and the original strcpy()s it.");
        std::string text = source;
        if (text.size() >= 0x200)
            throw RetailMenuError(std::string(site) + ": the " + std::to_string(text.size()) + "-byte string " +
                                  hex(static_cast<uint32_t>(id)) + " overruns the original's 0x200-byte strcpy buffer.");
        if (const auto at = text.find("%v"); at != std::string::npos) {
            text.resize(at);
            text += "3.5.0";
            if (text.size() >= 0x200)
                throw RetailMenuError(std::string(site) + ": the version strcat of string " +
                                      hex(static_cast<uint32_t>(id)) + " overruns the 0x200-byte buffer.");
        }
        const RetailFxRef field = widgetReference(*this, 0x28 + 4 * static_cast<uint32_t>(line));
        if (!field || !menu.host.isEditText(field)) continue;
        menu.manager.setMenuFXText(field, text.c_str(), true, false);
    }
}

// Widgets::Help::SetIcon 0x2ecb01: RenderFX::GotoFrame("widgetHelp.icon" 0x41a9ac, icon, false).
void RetailMenuWidget::helpSetIcon(const char* icon)
{
    menu.gotoFrame("widgetHelp.icon", icon, false);
}

// Widgets::Help::UpdateLocalization 0x2ed541 (no MenuWidget::UpdateLocalization call): unless +0x14 is -1,
// RenderFX::SetText("widgetHelp.text" 0x41abdc, getString(+0x14), true) 0x3eec4d.
void RetailMenuWidget::helpUpdateLocalization()
{
    const char* site = "Widgets::Help::UpdateLocalization 0x2ed541";
    if (word(0x14) == -1) return;
    setPathText("widgetHelp.text", localizedString(word(0x14), site), true, word(0x14), site);
}

// ---------------------------------------------------------------- MenuState

RetailMenuState::RetailMenuState(RetailMenuFX& menu, const Kind& kind)
    : kind(kind), name(kind.name), character(menu.fx), savedFocus(menu.fx), widgets(kind.widgets), menu(menu),
      fields(kind.size, 0)
{
    // MenuFX::State::State 0x2e77d1: strcpy(+0x8, name), +0x48 = +0x4c = NULL, +0x50 = 0.
    // MenuState::MenuState 0x2e7d99: an empty +0x54 array, +0x64 = 0. The subclass constructors:
    const std::string cls = kind.className;
    if (cls == "Menus::ServiceCarRental") { // 0x2e8351
        setWord(0x68, floatBits(1.0f));
        setWord(0x6c, -1);
    } else if (cls == "Menus::InGameCarRental") { // 0x2ea14d (over ServiceCarRental)
        setWord(0x68, floatBits(0.75f));
        setWord(0x6c, -1);
    } else if (cls == "Menus::ServiceWeaponShop") { // 0x2e83a1
        setWord(0x68, floatBits(1.0f));
        setByte(0x6c, 0);
        setWord(0x70, -1);
    } else if (cls == "Menus::InGameWeaponShop") { // 0x2ea1b5 (over ServiceWeaponShop)
        setWord(0x68, floatBits(0.75f));
        setByte(0x6c, 1);
        setWord(0x70, -1);
    } else if (cls == "Menus::OptionVolumes") { // 0x2e8281
        setWord(0x68, -2);
    } else if (cls == "Menus::InfoAbout" || cls == "Menus::InfoAchievements" || cls == "Menus::InfoStatistics") {
        setByte(0x68, 0); // Menus::Infos::Infos 0x2e7f0d
        setByte(0x69, 1);
    } else if (cls == "Menus::InfoHelp") { // 0x2e8031
        setByte(0x68, 0);
        if (infoHelpPages == 0) {
            // The six (first, page, last) help entries at 0x41a654 (helpEntries): sum of last - page.
            int32_t pages = 0;
            for (const auto& entry : helpEntries) pages += entry[2] - entry[1];
            infoHelpPages = pages;
        }
    } else if (cls == "Menus::OptionGameSettings") { // 0x2e80e5
        for (uint32_t at = 0x68; at != 0x88; at += 4) setWord(at, 0);
        const auto chapters = chapterStartups(menu.host);
        if (0x88 + 4 * chapters.size() > kind.size)
            throw RetailMenuError("Menus::OptionGameSettings::OptionGameSettings 0x2e80e5: " +
                                  std::to_string(chapters.size()) + " chapter startups overrun the 0xa0-byte state.");
        for (size_t i = 0; i < chapters.size(); ++i) setWord(static_cast<uint32_t>(0x88 + 4 * i), chapters[i]);
    } else if (cls == "Menus::Map") { // 0x2e8451
        setWord(0x6c, 0);
        setByte(0x68, 0);
        setByte(0x69, 0);
    } else if (cls == "Menus::Achievement") { // 0x2e84a5
        setWord(0x68, 0);
    } else if (cls == "Menus::Confirm" || cls == "Menus::CarRepair" || cls == "Menus::CopBribe") {
        setByte(0x6c, 0); // Menus::Confirm::Confirm 0x2e7e8d
    } else if (cls == "Menus::MainMenu") { // 0x2e7dd1
        setByte(0x68, 0);
        setByte(0x69, 0);
        setByte(0x6a, 0);
    }
    // The removes of the derived constructors (gameswf::array<int>::remove 0x2e9529 of the first match).
    if (cls == "Menus::InGameCarRental" || cls == "Menus::InGameWeaponShop") {
        removeFirst(widgets, 0x13); // 0x2ea16c / 0x2ea1d4
    } else if (cls == "Menus::BlockingTutorial") { // Menus::BlockingTutorial::BlockingTutorial 0x2ea0d9
        removeFirst(widgets, 0x17);
        widgets.push_back(0x18);
    } else if (cls == "Menus::CarRepair" || cls == "Menus::CopBribe") { // Menus::ConfirmPayment 0x2ea221
        removeFirst(widgets, 0x15);
        widgets.push_back(0x1c);
    }
}

const RetailMenuState::Override* RetailMenuState::overridden(int32_t slot) const
{
    for (const auto& entry : kind.overrides)
        if (entry.slot == slot) return &entry;
    return nullptr;
}

void RetailMenuState::unported(int32_t slot) const
{
    const auto* entry = overridden(slot);
    throw RetailMenuError(std::string(kind.className) + " (\"" + name + "\") vt+" + hex(static_cast<uint32_t>(slot)) +
                          " " + slotName(slot, true) + ": " + entry->symbol + " " + hex(entry->address) +
                          " has no native owner (the Menus:: overrides are not ported).");
}

int32_t RetailMenuState::word(uint32_t offset) const
{
    checkField(offset, 4, menuStateBase, kind.size, kind.className);
    return readWord(fields, offset);
}

uint8_t RetailMenuState::byte(uint32_t offset) const
{
    checkField(offset, 1, menuStateBase, kind.size, kind.className);
    return fields[offset];
}

void RetailMenuState::setWord(uint32_t offset, int32_t value)
{
    checkField(offset, 4, menuStateBase, kind.size, kind.className);
    writeWord(fields, offset, value);
}

void RetailMenuState::setByte(uint32_t offset, uint8_t value)
{
    checkField(offset, 1, menuStateBase, kind.size, kind.className);
    fields[offset] = value;
}

// MenuManager +0x1a4[index] when 0 <= index < +0x1a8, else NULL: the original then calls through the
// NULL widget, so that throws.
RetailMenuWidget* RetailMenuState::widget(int32_t index, const char* site) const
{
    if (auto* found = menu.widget(index)) return found;
    throw RetailMenuError(std::string(site) + " of " + kind.className + ": widget " + std::to_string(index) +
                          " is outside MenuManager +0x1a4 / +0x1a8 (the original calls through NULL).");
}

void RetailMenuState::create() // MenuState::Create 0x2e9515: nothing
{
    if (overridden(0x8)) unported(0x8);
}

void RetailMenuState::show() // MenuState::Show 0x2e9519: +0x64 = MenuManager::getDepth()
{
    if (overridden(0xc)) unported(0xc);
    depth = menu.manager.getDepth();
    // OG-342: Menus::Tutorial::Show 0x2ea435 (Tutorial's and BlockingTutorial's vt+0xc): MenuState::Show,
    // then SoundManager +0x8c = 1, playEx(0xd5, NULL, false, 1.0f, 0, true, 1.0f, NULL) 0x352b69, +0x8c = 0
    // (RetailMenuHost::playSound is that bracketed call).
    if (isTutorialClass(kind.className)) menu.manager.renderFx().playSound(0xd5);
    // OG-401: Menus::Achievement::Show 0x2ea2e5: MenuState::Show, SoundManager +0x8c = 1, playEx(0xd9, NULL, false,
    // 1.0f, 0, true, 1.0f, NULL) 0x352b69, +0x8c = 0, then +0x68 = 5000 (0x1388, the display time).
    if (std::strcmp(kind.className, "Menus::Achievement") == 0) {
        menu.manager.renderFx().playSound(0xd9);
        setWord(0x68, 5000);
    }
}

namespace {
// The inline MenuManager +0x1a4[index] reads of the Menus:: overrides: the widget while +0x1a8 > index (signed), else
// NULL. Menus::Tutorial::GotFocus 0x2e9255 / LostFocus 0x2e94e5 / Notify 0x2ea33d read 0x17; OG-388:
// Menus::BlockingTutorial::GotFocus 0x2e9229 / LostFocus 0x2e94b9 / Notify 0x2ea3b9 read 0x18; Menus::Confirm::GetWidget
// 0x2e7439 reads 0x15 and Menus::ConfirmPayment::GetWidget 0x2e7415 reads 0x1c.
RetailMenuWidget* menuWidgetAt(const RetailMenuFX& menu, int32_t index)
{
    return menu.widgetCount() > index ? menu.widget(index) : nullptr;
}

// MenuWidget::SetListener 0x2ebe49 on widget `index`; a NULL widget is read through (+0xc) in the original.
void setWidgetListener(const RetailMenuFX& menu, int32_t index, RetailMenuState* listener, const char* site)
{
    auto* widget = menuWidgetAt(menu, index);
    if (!widget)
        throw RetailMenuError(std::string(site) + ": MenuManager +0x1a8 has no widget " +
                              hex(static_cast<uint32_t>(index)) + " and MenuWidget::SetListener 0x2ebe49 reads +0xc "
                                                                  "of NULL.");
    widget->setListener(listener);
}

// OG-388: the Menus::Dialog subclasses whose vt+0x14 / +0x18 / +0x34 are Menus::Confirm::GotFocus 0x2e8899,
// Menus::Dialog::LostFocus 0x2e92b1 and Menus::Confirm::Notify 0x2e7591 (vtables 0x4a9050 Confirm, 0x4a9008
// ConfirmPayment, 0x4a97e8 CarRepair, 0x4a97a0 CopBribe).
bool isConfirmClass(const std::string& cls)
{
    return cls == "Menus::Confirm" || cls == "Menus::ConfirmPayment" || cls == "Menus::CarRepair" ||
           cls == "Menus::CopBribe";
}

// The vt+0x3c GetWidget of those classes: Menus::Confirm::GetWidget 0x2e7439 (widget 0x15 while +0x1a8 > 0x15) and
// Menus::ConfirmPayment::GetWidget 0x2e7415 (ConfirmPayment / CarRepair / CopBribe: widget 0x1c while +0x1a8 > 0x1c);
// else NULL.
RetailMenuWidget* confirmGetWidget(const RetailMenuFX& menu, const std::string& cls)
{
    return menuWidgetAt(menu, cls == "Menus::Confirm" ? 0x15 : 0x1c);
}

// MenuWidget::SetListener 0x2ebe49 on the vt+0x3c widget; a NULL widget is read through (+0xc) in the original.
void setConfirmListener(const RetailMenuFX& menu, const std::string& cls, RetailMenuState* listener, const char* site)
{
    auto* widget = confirmGetWidget(menu, cls);
    if (!widget)
        throw RetailMenuError(std::string(site) + " of " + cls +
                              ": the vt+0x3c GetWidget is NULL (MenuManager +0x1a8 too short) and MenuWidget::SetListener "
                              "0x2ebe49 reads +0xc of NULL.");
    widget->setListener(listener);
}
} // namespace

// OG-388: MenuManager::clearFocus 0x2e44ed: +0xc5 = 1, MyMenuFX::ClearFocus 0x2e44dd (RenderFX::SetFocus(NULL, 0)
// 0x3ef201 on MenuManager +0xbc), +0xc5 = 0.
void retailMenuClearFocus(RetailMenuFX& menu)
{
    menu.manager.clearingFocus = true;
    try {
        menu.renderFX.setFocus(nullptr, 0);
    } catch (...) {
        menu.manager.clearingFocus = false;
        throw;
    }
    menu.manager.clearingFocus = false;
}

bool RetailMenuState::isTutorialClass(const char* className)
{
    return std::strcmp(className, "Menus::Tutorial") == 0 || std::strcmp(className, "Menus::BlockingTutorial") == 0;
}

// MenuState::Hide 0x2e8655: at depth 1, every present, visible, auto-hiding widget of the 32 hides
// (MenuManager::areAnimsEnabled +0x199); then +0x64 = 0.
void RetailMenuState::hide()
{
    if (overridden(0x10)) unported(0x10);
    const bool animate = menu.manager.animsEnabled;
    if (depth == 1) {
        for (int32_t i = 0; i < 32; ++i) {
            if (i >= menu.widgetCount()) continue;
            auto* w = menu.widgets[static_cast<size_t>(i)].get();
            if (!w || !w->isVisible() || !w->autoHide()) continue;
            w->hide(animate);
        }
    }
    depth = 0;
    // OG-483: Menus::InGameCarRental::Hide 0x2e86bd / InGameWeaponShop::Hide 0x2e86dd: MenuState::Hide, then
    // StateMachine::getInstance 0x2d63c5 ->popState 0x2d63f9 (the GSCarRentalMenu / GSWeaponShopMenu that pushed it;
    // its dtor shows the HUD again and resumes the scripts).
    const std::string cls = kind.className;
    if (cls == "Menus::InGameCarRental" || cls == "Menus::InGameWeaponShop") menu.manager.renderFx().popApplicationState();
}

// MenuState::GotFocus 0x2e86fd. The first loop reads widgets[i] for i < 32 (NULL past +0x1a8, which
// the original dereferences).
void RetailMenuState::baseGotFocus()
{
    const auto count = widgets.size();
    const bool animate = menu.manager.animsEnabled;
    for (int32_t i = 0; i < 32; ++i) {
        auto* w = i < menu.widgetCount() ? menu.widgets[static_cast<size_t>(i)].get() : nullptr;
        if (!w)
            throw RetailMenuError("MenuState::GotFocus 0x2e86fd of " + std::string(kind.className) + ": widget " +
                                  std::to_string(i) + " is NULL (the original calls MenuWidget::IsVisible on it).");
        if (!w->isVisible()) continue;
        bool listed = false;
        for (size_t k = 0; k < count && !listed; ++k) listed = widgets[k] == i;
        if (listed) w->enable();
        else if (isModal()) w->disable();
        else if (w->autoHide()) w->hide(animate);
    }
    for (size_t k = 0; k < count; ++k) {
        auto* w = widget(widgets[k], "MenuState::GotFocus 0x2e86fd");
        if (!w->isVisible()) w->show();
    }
}

void RetailMenuState::gotFocus()
{
    if (overridden(0x14)) unported(0x14);
    const std::string cls = kind.className;
    // OG-395: Menus::OptionVolumes::GotFocus 0x2e8cc1 runs MenuState::GotFocus inside Menus::Options::GotFocus.
    if (cls == "Menus::OptionVolumes") {
        optionVolumesGotFocus();
        return;
    }
    // OG-398: Menus::OptionLanguage::GotFocus 0x2e8c15 runs MenuState::GotFocus inside Menus::Options::GotFocus.
    if (cls == "Menus::OptionLanguage") {
        optionLanguageGotFocus();
        return;
    }
    // OG-478: Menus::Map::GotFocus 0x2e90cd runs MenuState::GotFocus inside Menus::InGameMenu::GotFocus.
    if (cls == "Menus::Map") {
        mapGotFocus();
        return;
    }
    // OG-479: these run MenuState::GotFocus inside Menus::InGameMenu::GotFocus too.
    if (cls == "Menus::ServiceMissions") {
        serviceMissionsGotFocus();
        return;
    }
    if (cls == "Menus::InfoAchievements") {
        infoAchievementsGotFocus();
        return;
    }
    // OG-481: Menus::InfoStatistics::GotFocus 0x2e8991 / InfoAbout::GotFocus 0x2e8a25: Menus::Infos::GotFocus, then
    // Widgets::IGMenu::SetActiveButton(widget 1, 1 / 3, true) 0x2ecc4d. Menus::InfoHelp::GotFocus 0x2e8a55.
    if (cls == "Menus::InfoStatistics" || cls == "Menus::InfoAbout") {
        infoPageGotFocus(cls == "Menus::InfoAbout");
        return;
    }
    if (cls == "Menus::InfoHelp") {
        infoHelpGotFocus();
        return;
    }
    if (cls == "Menus::ServiceCorruption") {
        serviceCorruptionGotFocus();
        return;
    }
    // OG-483: the shops.
    if (cls == "Menus::ServiceCarRental" || cls == "Menus::ServiceWeaponShop") {
        shopGotFocus(cls == "Menus::ServiceCarRental");
        return;
    }
    if (cls == "Menus::InGameCarRental" || cls == "Menus::InGameWeaponShop") {
        inGameShopGotFocus(cls == "Menus::InGameCarRental");
        return;
    }
    if (cls == "Menus::OptionControls") {
        optionControlsGotFocus();
        return;
    }
    if (cls == "Menus::OptionGameSettings") {
        optionGameSettingsGotFocus();
        return;
    }
    baseGotFocus();
    // OG-398: Menus::MainMenu::GotFocus 0x2e87f5.
    if (cls == "Menus::MainMenu") {
        mainMenuGotFocus();
        return;
    }
    // OG-342: Menus::Tutorial::GotFocus 0x2e9255: MenuState::GotFocus, then widget 0x17 SetListener(this).
    if (cls == "Menus::Tutorial") {
        setWidgetListener(menu, 0x17, this, "Menus::Tutorial::GotFocus 0x2e9255");
    } else if (cls == "Menus::BlockingTutorial") {
        // OG-388: Menus::BlockingTutorial::GotFocus 0x2e9229: MenuState::GotFocus, then widget 0x18 SetListener(this).
        setWidgetListener(menu, 0x18, this, "Menus::BlockingTutorial::GotFocus 0x2e9229");
    } else if (cls == "Menus::Achievement") {
        // OG-401: Menus::Achievement::GotFocus 0x2e91fd: MenuState::GotFocus, then widget 10 (NULL while +0x1a8 <= 10)
        // SetListener(this).
        setWidgetListener(menu, 10, this, "Menus::Achievement::GotFocus 0x2e91fd");
    } else if (isConfirmClass(cls)) {
        // OG-388: Menus::Confirm::GotFocus 0x2e8899: Menus::Dialog::GotFocus 0x2e8879 (MenuState::GotFocus, the
        // vt+0x3c GetWidget's SetListener(this), MenuManager::clearFocus 0x2e44ed), then the byte +0x6c = 0.
        setConfirmListener(menu, cls, this, "Menus::Dialog::GotFocus 0x2e8879");
        retailMenuClearFocus(menu);
        setByte(0x6c, 0);
    }
}

void RetailMenuState::lostFocus() // MenuState::LostFocus 0x2e9281: nothing
{
    if (overridden(0x18)) unported(0x18);
    const std::string cls = kind.className;
    // OG-342: Menus::Tutorial::LostFocus 0x2e94e5: MenuState::LostFocus, then widget 0x17 SetListener(NULL).
    if (cls == "Menus::Tutorial") {
        setWidgetListener(menu, 0x17, nullptr, "Menus::Tutorial::LostFocus 0x2e94e5");
    } else if (cls == "Menus::BlockingTutorial") {
        // OG-388: Menus::BlockingTutorial::LostFocus 0x2e94b9: MenuState::LostFocus, widget 0x18 SetListener(NULL).
        setWidgetListener(menu, 0x18, nullptr, "Menus::BlockingTutorial::LostFocus 0x2e94b9");
    } else if (cls == "Menus::Achievement") {
        // OG-401: Menus::Achievement::LostFocus 0x2e948d: MenuState::LostFocus, then widget 10 (NULL while +0x1a8 <= 10)
        // SetListener(NULL).
        setWidgetListener(menu, 10, nullptr, "Menus::Achievement::LostFocus 0x2e948d");
    } else if (isConfirmClass(cls)) {
        // OG-388: Menus::Dialog::LostFocus 0x2e92b1: MenuState::LostFocus, then the vt+0x3c GetWidget's
        // SetListener(NULL) (which notifies this state, the previous listener, with message 0).
        setConfirmListener(menu, cls, nullptr, "Menus::Dialog::LostFocus 0x2e92b1");
    } else if (cls == "Menus::OptionVolumes") {
        // OG-395: Menus::OptionVolumes::LostFocus 0x2e8c95 calls Menus::Options::GotFocus 0x2e8ac9 (not LostFocus: `bl
        // 0x2e8ac8` at 0x2e8c98), then widget 7 (NULL while +0x1a8 <= 7) SetListener(NULL).
        optionsGotFocus();
        setWidgetListener(menu, 7, nullptr, "Menus::OptionVolumes::LostFocus 0x2e8c95");
    } else if (cls == "Menus::MainMenu") {
        // OG-398: Menus::MainMenu::LostFocus 0x2e9285: MenuState::LostFocus, then widget 0 (NULL while +0x1a8 <= 0)
        // SetListener(NULL).
        setWidgetListener(menu, 0, nullptr, "Menus::MainMenu::LostFocus 0x2e9285");
    } else if (cls == "Menus::Map") {
        mapLostFocus(); // OG-478: Menus::Map::LostFocus 0x2e92f5
    } else if (cls == "Menus::ServiceMissions") {
        // OG-479: Menus::ServiceMissions::LostFocus 0x2e92c9: MenuState::LostFocus, then widget 0x12 SetListener(NULL)
        // (widget 1 keeps its listener).
        setWidgetListener(menu, 0x12, nullptr, "Menus::ServiceMissions::LostFocus 0x2e92c9");
    } else if (cls == "Menus::ServiceCorruption") {
        // OG-481: Menus::ServiceCorruption::LostFocus 0x2e9409: Menus::InGameMenu::LostFocus 0x2e9309, then widget 5
        // (NULL while +0x1a8 <= 5) SetListener(NULL).
        setWidgetListener(menu, 1, nullptr, "Menus::InGameMenu::LostFocus 0x2e9309");
        setWidgetListener(menu, 5, nullptr, "Menus::ServiceCorruption::LostFocus 0x2e9409");
    } else if (cls == "Menus::InfoHelp") {
        // OG-481: Menus::InfoHelp::LostFocus 0x2e9381: Menus::InGameMenu::LostFocus 0x2e9309 (widget 1 SetListener(NULL)),
        // then widget 0x12 (NULL while +0x1a8 <= 0x12) SetListener(NULL).
        setWidgetListener(menu, 1, nullptr, "Menus::InGameMenu::LostFocus 0x2e9309");
        setWidgetListener(menu, 0x12, nullptr, "Menus::InfoHelp::LostFocus 0x2e9381");
    } else if (cls == "Menus::ServiceCarRental" || cls == "Menus::InGameCarRental") {
        shopLostFocus(true); // OG-483: 0x2e9435
    } else if (cls == "Menus::ServiceWeaponShop" || cls == "Menus::InGameWeaponShop") {
        shopLostFocus(false); // OG-483: 0x2e9461
    } else if (cls == "Menus::InfoAchievements") {
        infoAchievementsLostFocus(); // OG-479
    } else if (cls == "Menus::OptionGameSettings") {
        optionGameSettingsLostFocus(); // OG-479
    } else if (cls == "Menus::OptionControls" || cls == "Menus::OptionLanguage" || cls == "Menus::InfoAbout" ||
               cls == "Menus::InfoStatistics") {
        // OG-395: Menus::InGameMenu::LostFocus 0x2e9309 (their vt+0x18): MenuState::LostFocus, then widget 1 (NULL while
        // +0x1a8 <= 1) SetListener(NULL).
        setWidgetListener(menu, 1, nullptr, "Menus::InGameMenu::LostFocus 0x2e9309");
    }
}

void RetailMenuState::update() // MenuState::Update 0x2e9511: nothing
{
    if (overridden(0x1c)) unported(0x1c);
    const std::string cls = kind.className;
    if (cls == "Menus::MainMenu") mainMenuUpdate(); // OG-398: 0x2ea699
    else if (cls == "Menus::Map") mapUpdate();      // OG-478: 0x2ebb31
    else if (cls == "Menus::InfoAchievements" || cls == "Menus::InfoAbout" || cls == "Menus::InfoHelp" ||
             cls == "Menus::InfoStatistics")
        infosUpdate(); // OG-479: Menus::Infos::Update 0x2eab21
    else if (cls == "Menus::ServiceWeaponShop" || cls == "Menus::InGameWeaponShop")
        weaponShopUpdate(); // OG-483: 0x2eb45d
    else if (cls == "Menus::ServiceCarRental" || cls == "Menus::InGameCarRental")
        carRentalUpdate(); // OG-483: 0x2eb12d
    else if (cls == "Menus::Achievement")
        achievementUpdate(); // OG-401: 0x2e7659
}

void RetailMenuState::update(int32_t) // MenuFX::State::Update(int) 0x2e7329: vt+0x1c
{
    if (overridden(0x20)) unported(0x20);
    update();
}

// MenuState::OnEvent 0x2e8551 (event +0x4 name, +0x8 type, +0x24 handled).
void RetailMenuState::onEvent(RetailFxEvent& event)
{
    if (overridden(0x24)) unported(0x24);
    // Menus::Map::OnEvent 0x2e8639: while +0x6c > 0 the event is only marked handled.
    if (std::strcmp(kind.className, "Menus::Map") == 0 && word(0x6c) > 0) {
        event.handled = true;
        return;
    }
    const auto count = widgets.size();
    bool focused = false;
    if (event.type == 8 && event.name.rfind("btn", 0) == 0) {
        // A roll-over on a "btn" character: RenderFX::SetFocus(GetCharacterPath(event), 0) 0x3ef4f5.
        menu.renderFX.setFocus(menu.host.find(menu.characterPath(event.character).c_str()), 0);
        focused = true;
    }
    for (size_t k = 0; k < count && !event.handled; ++k) {
        auto* w = widget(widgets[k], "MenuState::OnEvent 0x2e8551");
        if (w->isVisible()) w->onEvent(event);
    }
    if (event.handled) {
        menu.manager.consumeCursor();
    } else if (focused) {
        event.handled = true;
        menu.manager.consumeCursor();
    }
}

void RetailMenuState::onFSCommand(const char* command, const char*) // MenuFX::State::OnFSCommand 0x2e733d: nothing
{
    if (overridden(0x28)) unported(0x28);
    // OG-479: Menus::InfoAchievements::OnFSCommand 0x2e7a25: for "UpdateAchievements" (strcmp), widget 0xb
    // (Widgets::Achievements) Update(+0x69) 0x2ebf79, then +0x69 = 0.
    if (std::strcmp(kind.className, "Menus::InfoAchievements") == 0 && std::strcmp(command, "UpdateAchievements") == 0) {
        auto* achievements = menuWidgetAt(menu, 0xb);
        if (!achievements)
            throw RetailMenuError("Menus::InfoAchievements::OnFSCommand 0x2e7a25: MenuManager +0x1a8 has no widget 0xb "
                                  "and Widgets::Achievements::Update 0x2ebf79 runs on NULL.");
        achievements->achievementsUpdate(byte(0x69) != 0);
        setByte(0x69, 0);
    }
    // OG-481: Menus::InfoStatistics::OnFSCommand 0x2e79d5 ("UpdateStatistics" 0x419e34: widget 0xc Widgets::Statistics
    // Update(+0x69) 0x2ebfc5) and Menus::InfoAbout::OnFSCommand 0x2e7a75 ("UpdateAbout" 0x419e5c: widget 0xe
    // Widgets::About Update(+0x69) 0x2ebf35); then +0x69 = 0. The widget is NULL while MenuManager +0x1a8 is not above
    // its index, and Update reads +0x24 of it.
    if (std::strcmp(kind.className, "Menus::InfoStatistics") == 0 && std::strcmp(command, "UpdateStatistics") == 0) {
        auto* statistics = menuWidgetAt(menu, 0xc);
        if (!statistics)
            throw RetailMenuError("Menus::InfoStatistics::OnFSCommand 0x2e79d5: MenuManager +0x1a8 has no widget 0xc "
                                  "and Widgets::Statistics::Update 0x2ebfc5 runs on NULL.");
        statistics->statisticsUpdate(byte(0x69) != 0);
        setByte(0x69, 0);
    } else if (std::strcmp(kind.className, "Menus::InfoAbout") == 0 && std::strcmp(command, "UpdateAbout") == 0) {
        auto* about = menuWidgetAt(menu, 0xe);
        if (!about)
            throw RetailMenuError("Menus::InfoAbout::OnFSCommand 0x2e7a75: MenuManager +0x1a8 has no widget 0xe and "
                                  "Widgets::About::Update 0x2ebf35 runs on NULL.");
        about->aboutUpdate(byte(0x69) != 0);
        setByte(0x69, 0);
    }
}

bool RetailMenuState::canHandleEvent(RetailFxEvent&) // MenuFX::State::CanHandleEvent 0x2e7341: 1
{
    if (overridden(0x2c)) unported(0x2c);
    return true;
}

// MenuState::UpdateLocalization 0x2e7cfd: vt+0x18 of each listed widget.
void RetailMenuState::updateLocalization()
{
    if (overridden(0x30)) unported(0x30);
    for (const auto index : widgets) widget(index, "MenuState::UpdateLocalization 0x2e7cfd")->updateLocalization();
}

int32_t RetailMenuState::notify(const RetailMenuWidget* source, int32_t message) // MenuState::Notify 0x2e734d: 0
{
    if (overridden(0x34)) unported(0x34);
    // OG-342: Menus::Tutorial::Notify 0x2ea33d: MenuState::Notify (0); a message 1 from widget 0x17 (NULL
    // while +0x1a8 <= 0x17) is MenuManager::pop(true) 0x2e6371, then SoundManager +0x8c = 1,
    // playEx(0xd2, NULL, false, 1.0f, 0, true, 1.0f, NULL), +0x8c = 0, and returns 1.
    // OG-388: Menus::BlockingTutorial::Notify 0x2ea3b9 runs Menus::Tutorial::Notify first (returns 1 when it handled
    // the message), then the same message 1 test against widget 0x18 (NULL while +0x1a8 <= 0x18): MenuManager::pop(true)
    // 0x2e6371, sound 0xd2 in the SoundManager +0x8c bracket, returns 1.
    const std::string cls = kind.className;
    if (cls == "Menus::Tutorial" || cls == "Menus::BlockingTutorial") {
        if (menuWidgetAt(menu, 0x17) == source && message == 1) {
            menu.manager.pop(true);
            menu.manager.renderFx().playSound(0xd2);
            return 1;
        }
        if (cls == "Menus::BlockingTutorial" && menuWidgetAt(menu, 0x18) == source && message == 1) {
            menu.manager.pop(true);
            menu.manager.renderFx().playSound(0xd2);
            return 1;
        }
        return 0;
    }
    // OG-388: Menus::Confirm::Notify 0x2e7591: MenuState::Notify (0), then when the source is the vt+0x3c GetWidget and
    // the message is 1: the byte +0x6c = (Widgets::Dialog::GetPressedButton 0x2ebe89 (+0x18) == 0xb),
    // MenuManager::pop(true) 0x2e6371, returns 1. Anything else returns 0.
    if (isConfirmClass(cls)) {
        const RetailMenuWidget* widget = confirmGetWidget(menu, cls);
        if (source != widget || message != 1) return 0;
        if (!source)
            throw RetailMenuError("Menus::Confirm::Notify 0x2e7591 of " + cls +
                                  ": message 1 from a NULL widget (Widgets::Dialog::GetPressedButton 0x2ebe89 reads "
                                  "+0x18 of NULL).");
        setByte(0x6c, source->word(0x18) == 0xb ? 1 : 0);
        menu.manager.pop(true);
        return 1;
    }
    // OG-395: Menus::OptionVolumes::Notify 0x2eb085; Menus::Options::Notify 0x2eab95 is OptionControls' and
    // OptionLanguage's vt+0x34.
    if (cls == "Menus::OptionVolumes") return optionVolumesNotify(source, message);
    if (cls == "Menus::MainMenu") return mainMenuNotify(source, message); // OG-398
    if (cls == "Menus::Map") return mapNotify(source, message);           // OG-398
    if (cls == "Menus::OptionControls" || cls == "Menus::OptionLanguage") return optionsNotify(source, message);
    // OG-479
    if (cls == "Menus::ServiceMissions") return serviceMissionsNotify(source, message);
    if (cls == "Menus::InfoAchievements") return infoAchievementsNotify(source, message);
    if (cls == "Menus::InfoHelp") return infoHelpNotify(source, message); // OG-481
    if (cls == "Menus::ServiceCorruption") return serviceCorruptionNotify(source, message); // OG-481
    // OG-483
    if (cls == "Menus::ServiceWeaponShop" || cls == "Menus::InGameWeaponShop") return weaponShopNotify(source, message);
    if (cls == "Menus::ServiceCarRental" || cls == "Menus::InGameCarRental") return carRentalNotify(source, message);
    if (cls == "Menus::OptionGameSettings") return optionGameSettingsNotify(source, message);
    if (cls == "Menus::InfoAbout" || cls == "Menus::InfoStatistics") return infosNotify(source, message);
    return 0;
}

// ---------------------------------------------------------------- OG-395: Menus::InGameMenu / Options / OptionVolumes

// Menus::InGameMenu::GotFocus 0x2e88a9: MenuState::GotFocus, then widget 1 (NULL while +0x1a8 <= 1) SetListener(this).
void RetailMenuState::inGameMenuGotFocus()
{
    baseGotFocus();
    setWidgetListener(menu, 1, this, "Menus::InGameMenu::GotFocus 0x2e88a9");
}

// Menus::Options::GotFocus 0x2e8ac9: Menus::InGameMenu::GotFocus, then on widget 1 (Widgets::IGMenu; NULL while
// +0x1a8 <= 1): SetButtonInfo(0, 0x1011, true), (1, 0x100d, true), (2, 0x1000, true), (3, 0x1017, true) 0x2ec115,
// SetTitleText(0x1036) 0x2ebe8d (+0x3c), SetBackButtonText(0x1027) 0x2ebe91 (+0x40), GoToFrame("Show4" 0x419f0c)
// 0x2ecb9d; then Widgets::BlackBox::SetState(widget 0x1b, NULL while +0x1a8 <= 0x1b, 0) 0x2ecd0d.
void RetailMenuState::optionsGotFocus()
{
    const char* site = "Menus::Options::GotFocus 0x2e8ac9";
    inGameMenuGotFocus();
    auto* igMenu = menuWidgetAt(menu, 1);
    if (!igMenu)
        throw RetailMenuError(std::string(site) + ": MenuManager +0x1a8 has no widget 1 and "
                                                  "Widgets::IGMenu::SetButtonInfo 0x2ec115 writes +0x14 of NULL.");
    igMenu->igMenuSetButtonInfo(0, 0x1011, true);
    igMenu->igMenuSetButtonInfo(1, 0x100d, true);
    igMenu->igMenuSetButtonInfo(2, 0x1000, true);
    igMenu->igMenuSetButtonInfo(3, 0x1017, true);
    igMenu->setWord(0x3c, 0x1036); // Widgets::IGMenu::SetTitleText 0x2ebe8d: str r1, [r0, #0x3c]
    igMenu->setWord(0x40, 0x1027); // Widgets::IGMenu::SetBackButtonText 0x2ebe91: str r1, [r0, #0x40]
    igMenu->igMenuGoToFrame("Show4");
    auto* blackBox = menuWidgetAt(menu, 0x1b);
    if (!blackBox)
        throw RetailMenuError(std::string(site) + ": MenuManager +0x1a8 has no widget 0x1b and "
                                                  "Widgets::BlackBox::SetState 0x2ecd0d calls MenuWidget::IsVisible on "
                                                  "NULL.");
    blackBox->blackBoxSetState(0);
}

// Menus::OptionVolumes::GotFocus 0x2e8cc1: widget 7 (Widgets::Volumes; NULL while +0x1a8 <= 7):
// Widgets::Volumes::SetPlaylist(+0x68) 0x2ebf11 (the static s_playlist 0x4b53a4), SetListener(this);
// Menus::Options::GotFocus; then Widgets::IGMenu::SetActiveButton(widget 1, 0, true) 0x2ecc4d.
void RetailMenuState::optionVolumesGotFocus()
{
    auto* volumes = menuWidgetAt(menu, 7);
    menu.volumesPlaylist = word(0x68); // SetPlaylist does not read its NULL-able `this`
    if (!volumes)
        throw RetailMenuError("Menus::OptionVolumes::GotFocus 0x2e8cc1: MenuManager +0x1a8 has no widget 7 and "
                              "MenuWidget::SetListener 0x2ebe49 reads +0xc of NULL.");
    volumes->setListener(this);
    optionsGotFocus();
    auto* igMenu = menuWidgetAt(menu, 1);
    if (!igMenu)
        throw RetailMenuError("Menus::OptionVolumes::GotFocus 0x2e8cc1: MenuManager +0x1a8 has no widget 1 and "
                              "Widgets::IGMenu::SetActiveButton 0x2ecc4d reads +0x44 of NULL.");
    igMenu->igMenuSetActiveButton(0, true);
}

// Menus::InGameMenu::Notify 0x2e7815: only message 1 from widget 1 (NULL while +0x1a8 <= 1): when
// MenuManager::isInGameMenu 0x2e3f15 (MenuManager +0x44) < MenuState::GetDepth (+0x64), sound 0xdb in the
// SoundManager +0x8c bracket (playEx(0xdb, NULL, false, 1.0f, 0, true, 1.0f, NULL)); then MenuManager::pop(false)
// 0x2e6371 and 1. Anything else is 0.
int32_t RetailMenuState::inGameMenuNotify(const RetailMenuWidget* source, int32_t message)
{
    if (source != menuWidgetAt(menu, 1) || message != 1) return 0;
    if (menu.manager.mapView < depth) menu.manager.renderFx().playSound(0xdb);
    menu.manager.pop(false);
    return 1;
}

// Menus::Options::Notify 0x2eab95: Menus::InGameMenu::Notify (1 returns 1); then only message 2 from widget 1: sound
// 0xde in the SoundManager +0x8c bracket, and Widgets::IGMenu::GetLastPressedButton 0x2ebe95 (+0x48) 0 / 1 / 2 / 3 is
// MenuManager::switchTo("OptionVolumes" 0x419e10 / "OptionControls" 0x419ed0 / "OptionLanguage" 0x419ec0 /
// "OptionGameSettings" 0x418da0, false) 0x2e62cd; returns 1 for any button. Anything else is 0.
int32_t RetailMenuState::optionsNotify(const RetailMenuWidget* source, int32_t message)
{
    if (inGameMenuNotify(source, message)) return 1;
    const RetailMenuWidget* igMenu = menuWidgetAt(menu, 1);
    if (source != igMenu || message != 2) return 0;
    menu.manager.renderFx().playSound(0xde);
    if (!igMenu)
        throw RetailMenuError("Menus::Options::Notify 0x2eab95: message 2 from a NULL widget 1 "
                              "(Widgets::IGMenu::GetLastPressedButton 0x2ebe95 reads +0x48 of NULL).");
    static constexpr const char* pages[] = {"OptionVolumes", "OptionControls", "OptionLanguage", "OptionGameSettings"};
    const int32_t button = igMenu->word(0x48);
    if (button >= 0 && button < 4) menu.manager.switchTo(pages[button], false);
    return 1;
}

// Menus::OptionVolumes::Notify 0x2eb085 (+0x68 the playlist, constructed -2): Menus::Options::Notify (1 returns 1);
// then only messages from widget 7 (NULL while +0x1a8 <= 7):
//   1 (btnLeft): +0x68 = old - 1; unless that + 2 >= 0 (signed), +0x68 = SoundManager::getPlaylistCount 0x352821 - 1;
//   2 (btnRight): +0x68 = old + 1; unless that < getPlaylistCount (signed), +0x68 = -2;
//   another message: 0.
// An unchanged playlist returns 0; a changed one is Widgets::Volumes::SetPlaylist(+0x68) 0x2ebf11, the widget's vt+0x18
// (UpdateLocalization 0x2ef415) and 1.
int32_t RetailMenuState::optionVolumesNotify(const RetailMenuWidget* source, int32_t message)
{
    if (optionsNotify(source, message)) return 1;
    auto* volumes = menuWidgetAt(menu, 7);
    if (source != volumes) return 0;
    const int32_t old = word(0x68);
    int32_t playlist;
    if (message == 1) {
        playlist = static_cast<int32_t>(static_cast<uint32_t>(old) - 1u);
        setWord(0x68, playlist);
        if (int64_t{playlist} + 2 < 0) { // adds r2, r1, #2; bge
            playlist = static_cast<int32_t>(static_cast<uint32_t>(menu.manager.renderFx().playlistCount()) - 1u);
            setWord(0x68, playlist);
        }
    } else if (message == 2) {
        playlist = static_cast<int32_t>(static_cast<uint32_t>(old) + 1u);
        setWord(0x68, playlist);
        if (playlist >= menu.manager.renderFx().playlistCount()) {
            playlist = -2;
            setWord(0x68, playlist);
        }
    } else {
        return 0;
    }
    if (old == playlist) return 0;
    menu.volumesPlaylist = playlist;
    if (!volumes)
        throw RetailMenuError("Menus::OptionVolumes::Notify 0x2eb085: the playlist changed for a NULL widget 7 (the "
                              "original calls its vt+0x18).");
    volumes->updateLocalization();
    return 1;
}

// ---------------------------------------------------------------- OG-398: Menus::MainMenu / Map::Notify / OptionLanguage

// Menus::MainMenu::GotFocus 0x2e87f5 (after MenuState::GotFocus): widget 0 (Widgets::MainMenu; NULL while +0x1a8 <= 0)
// SetListener(this) 0x2ebe49, then FileStream::Exist(SaveGame::GetDefaultFilename 0x343f65) 0x34edd9 and
// Widgets::MainMenu::SetButtonInfo 0x2ec181 (0, 0x1025, exists, true), (1, 0x1022, true, true), (2, 0x102e, true,
// true), (3, 0x101d, true, true).
void RetailMenuState::mainMenuGotFocus()
{
    const char* site = "Menus::MainMenu::GotFocus 0x2e87f5";
    auto* mainMenu = menuWidgetAt(menu, 0);
    if (!mainMenu)
        throw RetailMenuError(std::string(site) + ": MenuManager +0x1a8 has no widget 0 and MenuWidget::SetListener "
                                                  "0x2ebe49 reads +0xc of NULL.");
    mainMenu->setListener(this);
    const bool exists = menu.manager.renderFx().saveGameExists();
    mainMenu->mainMenuSetButtonInfo(0, 0x1025, exists, true);
    mainMenu->mainMenuSetButtonInfo(1, 0x1022, true, true);
    mainMenu->mainMenuSetButtonInfo(2, 0x102e, true, true);
    mainMenu->mainMenuSetButtonInfo(3, 0x101d, true, true);
}

// Menus::MainMenu::Notify 0x2ea479 (+0x68 GameContinue 0x2e738d, +0x69 the new-game confirm, +0x6a the exit confirm):
// MenuState::Notify 0x2e734d (0); then only messages from widget 0 (NULL while +0x1a8 <= 0):
//   1: Widgets::MainMenu::GetPressedButton 0x2ec011 (+0x34):
//     0: sound 0xd6, +0x68 = 1, StateMachine::switchState<GSLoading> 0x2e7479; 1.
//     1: FileStream::Exist(SaveGame::GetDefaultFilename()): +0x69 = 1, Menus::Dialog::SetMessage(getState("Confirm"
//        0x418138), 0x1023) 0x2e75dd, MenuManager::push("Confirm", false) 0x2e64bd; else sound 0xd6 and
//        switchState<GSLoading>; 1.
//     2: MenuManager::push("OptionVolumes" 0x419e10, false) (0x2ea5c0); 1.
//     3: +0x6a = 1, SetMessage(getState("Confirm"), 0x101e), push("Confirm", false), then sound 0xd6; 1.
//     another (negative too): 1.
//   2: sound 0xd6; 0.   3: push("InfoAchievements" 0x419e20, false); 0.
//   4: sound 0xd6, MenuManager::clearFocus 0x2e44ed, nativeOpenBrowser(0x419f14) 0x2d1869; 0.   another: 0.
// Each sound is SoundManager +0x8c = 1, playEx(id, NULL, false, 1.0f, 0, true, 1.0f, NULL) 0x352b69, +0x8c = 0.
int32_t RetailMenuState::mainMenuNotify(const RetailMenuWidget* source, int32_t message)
{
    auto& host = menu.manager.renderFx();
    if (source != menuWidgetAt(menu, 0)) return 0;
    switch (message) {
    case 1: {
        if (!source)
            throw RetailMenuError("Menus::MainMenu::Notify 0x2ea479: message 1 from a NULL widget 0 "
                                  "(Widgets::MainMenu::GetPressedButton 0x2ec011 reads +0x34 of NULL).");
        const int32_t button = source->word(0x34);
        if (button == 0) {
            host.playSound(0xd6);
            setByte(0x68, 1);
            host.switchToLoading();
        } else if (button == 1) {
            if (host.saveGameExists()) {
                setByte(0x69, 1);
                retailMenuDialogSetMessage(menu, menu.getState("Confirm"), 0x1023);
                menu.manager.push("Confirm", false);
            } else {
                host.playSound(0xd6);
                host.switchToLoading();
            }
        } else if (button == 2) {
            menu.manager.push("OptionVolumes", false);
        } else if (button == 3) {
            setByte(0x6a, 1);
            retailMenuDialogSetMessage(menu, menu.getState("Confirm"), 0x101e);
            menu.manager.push("Confirm", false);
            host.playSound(0xd6);
        }
        return 1;
    }
    case 2:
        host.playSound(0xd6);
        return 0;
    case 3:
        menu.manager.push("InfoAchievements", false);
        return 0;
    case 4:
        host.playSound(0xd6);
        retailMenuClearFocus(menu);
        host.openBrowser("http://ingameads.gameloft.com/redir/?from=GAHP&op=TBFV&lg=EN&ver=2.1");
        return 0;
    default:
        return 0;
    }
}

// Menus::MainMenu::Update 0x2ea699 (after MenuState::Update 0x2e9511, nothing):
//   +0x69: +0x69 = 0; Menus::Confirm::Confirmed 0x2e7385 of MenuManager::getState("Confirm"): +0x68 = 0, sound 0xd6,
//     StateMachine::switchState<GSLoading>; else sound 0xdb.
//   then +0x6a: +0x6a = 0; Confirmed: sound 0xd6, Application::Quit 0x2d4cd0, nativeExit 0x2d18c5; else sound 0xdb.
//   else +0x6b (SetPause 0x2e7395): +0x6b = 0, getState("Confirm") (unused), nativeNotifyPause 0x2d1835.
void RetailMenuState::mainMenuUpdate()
{
    auto& host = menu.manager.renderFx();
    if (byte(0x69)) {
        setByte(0x69, 0);
        if (retailMenuConfirmConfirmed(menu.getState("Confirm"))) {
            setByte(0x68, 0);
            host.playSound(0xd6);
            host.switchToLoading();
        } else {
            host.playSound(0xdb);
        }
    }
    if (byte(0x6a)) {
        setByte(0x6a, 0);
        if (retailMenuConfirmConfirmed(menu.getState("Confirm"))) {
            host.playSound(0xd6);
            host.quitApplication();
        } else {
            host.playSound(0xdb);
        }
    } else if (byte(0x6b)) {
        setByte(0x6b, 0);
        host.notifyPause();
    }
}

// Menus::Map::Notify 0x2e78ad (+0x68 the quit confirm): Menus::InGameMenu::Notify 0x2e7815 (1 returns 1); then only
// message 2 from widget 1 (NULL while +0x1a8 <= 1): Widgets::IGMenu::GetLastPressedButton 0x2ebe95 (+0x48)
//   0: MenuManager::push("ServiceMissions" 0x419e00, false);  1: push("OptionVolumes" 0x419e10, false) (0x2e794e);
//   2: push("InfoAchievements" 0x419e20, false);
//   3: +0x68 = 1, Menus::Dialog::SetMessage(getState("Confirm"), ScriptManager::getMission 0x33d08d ->
//      Mission::getState 0x335c99 == 4 ? 0x1021 : 0x1020), push("Confirm", false);
// and returns 1 for any button. Anything else is 0.
int32_t RetailMenuState::mapNotify(const RetailMenuWidget* source, int32_t message)
{
    if (inGameMenuNotify(source, message)) return 1;
    if (source != menuWidgetAt(menu, 1) || message != 2) return 0;
    if (!source)
        throw RetailMenuError("Menus::Map::Notify 0x2e78ad: message 2 from a NULL widget 1 "
                              "(Widgets::IGMenu::GetLastPressedButton 0x2ebe95 reads +0x48 of NULL).");
    switch (source->word(0x48)) {
    case 0: menu.manager.push("ServiceMissions", false); break;
    case 1: menu.manager.push("OptionVolumes", false); break;
    case 2: menu.manager.push("InfoAchievements", false); break;
    case 3: {
        setByte(0x68, 1);
        RetailMenuState* confirm = menu.getState("Confirm");
        const int32_t state = menu.manager.renderFx().missionState();
        retailMenuDialogSetMessage(menu, confirm, state == 4 ? 0x1021 : 0x1020);
        menu.manager.push("Confirm", false);
        break;
    }
    default: break;
    }
    return 1;
}

// OG-478: Menus::Map::GotFocus 0x2e90cd (+0x6c the input delay, +0x69, +0x68 the quit confirm):
//   Menus::InGameMenu::GotFocus 0x2e88a9; +0x6c = 250 (0xfa); the byte +0x69 = 1;
//   widget 1 (Widgets::IGMenu; NULL while +0x1a8 <= 1): SetButtonInfo(0, 0x102d, true), (1, 0x102e, true),
//     (2, 0x102f, true), (3, 0x1009, true) 0x2ec115, SetTitleText(0x1051) 0x2ebe8d (+0x3c), SetBackButtonText(0x1026)
//     0x2ebe91 (+0x40), GoToFrame("Show4" 0x419f0c) 0x2ecb9d;
//   widget 2 (Widgets::Objective; NULL while +0x1a8 <= 2): SetObjectiveText 0x2ebe99 of ScriptManager::getInstance
//     0x33d361 ->getMission 0x33d08d ->Mission::getLastObjectiveText 0x335c35, read a second time when the first is not
//     -1 (0x2e9162), else 0x1055;
//   MenuManager::initMap 0x2e7165;
//   Widgets::BlackBox::SetState(widget 0x1b, NULL while +0x1a8 <= 0x1b, 1) 0x2ecd0d;
//   Widgets::IGMenu::SetActiveButton(widget 1, 5, false) 0x2ecc4d (5: no button is selected).
void RetailMenuState::mapGotFocus()
{
    const char* site = "Menus::Map::GotFocus 0x2e90cd";
    inGameMenuGotFocus();
    setWord(0x6c, 0xfa);
    setByte(0x69, 1);
    auto* igMenu = menuWidgetAt(menu, 1);
    if (!igMenu)
        throw RetailMenuError(std::string(site) + ": MenuManager +0x1a8 has no widget 1 and "
                                                  "Widgets::IGMenu::SetButtonInfo 0x2ec115 writes +0x14 of NULL.");
    igMenu->igMenuSetButtonInfo(0, 0x102d, true);
    igMenu->igMenuSetButtonInfo(1, 0x102e, true);
    igMenu->igMenuSetButtonInfo(2, 0x102f, true);
    igMenu->igMenuSetButtonInfo(3, 0x1009, true);
    igMenu->setWord(0x3c, 0x1051); // Widgets::IGMenu::SetTitleText 0x2ebe8d
    igMenu->setWord(0x40, 0x1026); // Widgets::IGMenu::SetBackButtonText 0x2ebe91
    igMenu->igMenuGoToFrame("Show4");
    auto* objective = menuWidgetAt(menu, 2);
    auto& host = menu.manager.renderFx();
    const int32_t text = host.lastObjectiveText() == -1 ? 0x1055 : host.lastObjectiveText();
    if (!objective)
        throw RetailMenuError(std::string(site) + ": MenuManager +0x1a8 has no widget 2 and "
                                                  "Widgets::Objective::SetObjectiveText 0x2ebe99 writes +0x14 of NULL.");
    objective->objectiveSetText(text);
    host.initMap();
    auto* blackBox = menuWidgetAt(menu, 0x1b);
    if (!blackBox)
        throw RetailMenuError(std::string(site) + ": MenuManager +0x1a8 has no widget 0x1b and "
                                                  "Widgets::BlackBox::SetState 0x2ecd0d calls MenuWidget::IsVisible on "
                                                  "NULL.");
    blackBox->blackBoxSetState(1);
    igMenu->igMenuSetActiveButton(5, false);
}

// Menus::Map::LostFocus 0x2e92f5: MenuState::LostFocus 0x2e9281 (nothing), then MenuManager::cleanupMap 0x2e66b5. It
// leaves widget 1's listener (Menus::InGameMenu::LostFocus 0x2e9309 is not called).
void RetailMenuState::mapLostFocus()
{
    menu.manager.renderFx().cleanupMap();
}

// Menus::Map::Update 0x2ebb31: MenuState::Update 0x2e9511 (nothing); +0x6c = d2iz(i2d(+0x6c) - StateMachine::
// getTimeStamp 0x2d6195) (the application StateMachine, 0x2ebb5a); then when the byte +0x68 is set: +0x68 = 0 and
// Menus::Confirm::Confirmed 0x2e7385 of MenuManager::getState("Confirm"):
//   true: the quit to the main menu (0x2ebb96..0x2ebc36, RetailMenuHost::quitToMainMenu) and return (0x2ebc38);
//   false: SoundManager +0x8c = 1, playEx(0xdb, NULL, false, 1.0f, 0, true, 1.0f, NULL) 0x352b69, +0x8c = 0.
// Then, while MenuManager::consumedCursors 0x2e3f19 (+0x19c) <= 0: MenuManager::updateMap 0x2e6fe1 and updateMarkers
// 0x2e6949.
void RetailMenuState::mapUpdate()
{
    auto& host = menu.manager.renderFx();
    setWord(0x6c, retailD2iz(static_cast<double>(word(0x6c)) - host.timeStamp()));
    if (byte(0x68)) {
        setByte(0x68, 0);
        if (retailMenuConfirmConfirmed(menu.getState("Confirm"))) {
            host.quitToMainMenu();
            return;
        }
        host.playSound(0xdb);
    }
    if (menu.manager.consumedCursorCount > 0) return;
    host.updateMap();
    host.updateMarkers();
}

// Menus::OptionLanguage::GotFocus 0x2e8c15: Menus::Options::GotFocus 0x2e8ac9; Widgets::IGMenu::SetActiveButton(widget 1,
// NULL while +0x1a8 <= 1, 2, true) 0x2ecc4d; then widget 9 (Widgets::Language; NULL while +0x1a8 <= 9) SetListener(this).
void RetailMenuState::optionLanguageGotFocus()
{
    const char* site = "Menus::OptionLanguage::GotFocus 0x2e8c15";
    optionsGotFocus();
    auto* igMenu = menuWidgetAt(menu, 1);
    if (!igMenu)
        throw RetailMenuError(std::string(site) + ": MenuManager +0x1a8 has no widget 1 and "
                                                  "Widgets::IGMenu::SetActiveButton 0x2ecc4d reads +0x44 of NULL.");
    igMenu->igMenuSetActiveButton(2, true);
    setWidgetListener(menu, 9, this, site);
}

// ---------------------------------------------------------------- OG-479: the pause-menu submenus

namespace {
// The inline IGMenu configuration of Menus::Services::GotFocus 0x2e8d19 and Menus::Infos::GotFocus 0x2e88d5 (the
// configureFourButtonMenu template Menus::Options::GotFocus 0x2e8ac9 shares): on widget 1 (Widgets::IGMenu; NULL while
// +0x1a8 <= 1) SetButtonInfo(0..3, ids, true) 0x2ec115, SetTitleText(title) 0x2ebe8d (+0x3c), SetBackButtonText(0x1027)
// 0x2ebe91 (+0x40), GoToFrame(frame) 0x2ecb9d; then Widgets::BlackBox::SetState(widget 0x1b, 0) 0x2ecd0d.
void configureFourButtonMenu(RetailMenuFX& menu, const char* site, const std::array<int32_t, 4>& ids, int32_t title,
                             const char* frame)
{
    auto* igMenu = menuWidgetAt(menu, 1);
    if (!igMenu)
        throw RetailMenuError(std::string(site) + ": MenuManager +0x1a8 has no widget 1 and "
                                                  "Widgets::IGMenu::SetButtonInfo 0x2ec115 writes +0x14 of NULL.");
    for (int32_t i = 0; i < 4; ++i) igMenu->igMenuSetButtonInfo(i, ids[static_cast<size_t>(i)], true);
    igMenu->setWord(0x3c, title);
    igMenu->setWord(0x40, 0x1027);
    igMenu->igMenuGoToFrame(frame);
    auto* blackBox = menuWidgetAt(menu, 0x1b);
    if (!blackBox)
        throw RetailMenuError(std::string(site) + ": MenuManager +0x1a8 has no widget 0x1b and "
                                                  "Widgets::BlackBox::SetState 0x2ecd0d calls MenuWidget::IsVisible on "
                                                  "NULL.");
    blackBox->blackBoxSetState(0);
}

// A widget the original calls through without a NULL test (MenuManager +0x1a4[index] while +0x1a8 > index, else NULL).
RetailMenuWidget& requiredWidget(const RetailMenuFX& menu, int32_t index, const char* site, const char* callee)
{
    auto* widget = menuWidgetAt(menu, index);
    if (!widget)
        throw RetailMenuError(std::string(site) + ": MenuManager +0x1a8 has no widget " +
                              hex(static_cast<uint32_t>(index)) + " and the original calls " + callee + " on NULL.");
    return *widget;
}

void igMenuSetActiveButton(const RetailMenuFX& menu, int32_t button, const char* site)
{
    requiredWidget(menu, 1, site, "Widgets::IGMenu::SetActiveButton 0x2ecc4d").igMenuSetActiveButton(button, true);
}

// Menus::OptionGameSettings::s_gameSettings 0x47b114 (7 x 0x14 bytes): id, type (0 toggle, 1 button, 2 choice),
// title text id, title, count.
struct GameSettingEntry { int32_t id, type, titleId; const char* title; int32_t count; };
constexpr GameSettingEntry gameSettings[7] = {
    {0, 0, 0x100b, "Show Tutorials", 2},        {1, 0, -1, "CHEAT\nGOD Mode", 2},
    {2, 0, -1, "CHEAT\nInfinite Ammo", 2},      {3, 0, -1, "CHEAT\nInfinite Money", 2},
    {4, 2, -1, "CHEAT\nWeapons", 2},            {6, 1, -1, "CHEAT\nRestart Mission", 0},
    {7, 2, -1, "CHEAT\nJump To", 6},
};

// retail_achievement_menu::icons (Menus::InfoAchievements::Notify 0x2ea925): the category title and icon frame.
struct AchievementCategory { int32_t textId; const char* icon; };
constexpr AchievementCategory achievementCategories[3] = {
    {0x308d, "story"}, {0x309a, "discovery"}, {0x30a1, "performance"}};

// Menus::InfoHelp's ten (page text id, icon) entries at 0x47b1b8 (the six entries at 0x41a654 are helpEntries); a page
// without an icon shows "empty" (0x409c2c). OG-401: in .data.rel.ro they follow achievementCategories (0x47b1a0, three
// 8-byte entries) directly, so Menus::Achievement::SetAchievement 0x2e7d51 reads category 3..12 from here.
struct HelpIcon { int32_t textId; const char* icon; };
constexpr HelpIcon helpIcons[10] = {{0x1062, "controle"}, {0x1065, "getin"},  {0x1066, "carControlB"},
                                    {0x1067, "carControlA"}, {0x106b, "Attack"}, {0x106c, "weapon"},
                                    {0x106f, "repair"},   {0x1072, "Radio"},  {0x1073, "CB"},
                                    {0x107c, "wanted"}};
} // namespace

// ---------------------------------------------------------------- OG-401: Menus::Achievement and its widget

// Menus::Achievement::Update 0x2e7659 (no MenuState::Update call): +0x68 = d2iz(i2d(+0x68) - StateMachine::getTimeStamp
// 0x2d6195) (the application StateMachine through the GOT, 0x2e7670); ScriptManager::getInstance 0x33d361; then
// MenuManager::pop(true) 0x2e6371 when +0x68 < 0 (signed), else when ScriptManager::isInCinematic 0x33d04d, else when
// Mission::getState 0x335c99 (ScriptManager::getMission 0x33d08d) is neither 0 nor 4 (read twice when not 0), else
// when CHudManager::isAnyMessageDisplayed 0x2e7639 (Application +0x4c, 0x2e76c2) is set.
void RetailMenuState::achievementUpdate()
{
    auto& host = menu.manager.renderFx();
    setWord(0x68, retailD2iz(static_cast<double>(word(0x68)) - host.timeStamp()));
    bool pop = word(0x68) < 0 || host.scriptInCinematic();
    if (!pop && host.missionState() != 0) pop = host.missionState() != 4;
    if (!pop) pop = host.hudMessageDisplayed();
    if (pop) menu.manager.pop(true);
}

void retailMenuAchievementSetAchievement(RetailMenuFX& menu, const RetailMenuAchievement& achievement)
{
    const char* site = "Menus::Achievement::SetAchievement 0x2e7d51";
    RetailMenuWidget* widget = menuWidgetAt(menu, 10);
    if (!widget)
        throw RetailMenuError(std::string(site) + ": MenuManager +0x1a8 has no widget 10 and Widgets::Achievement::"
                                                  "SetTitle 0x2ebe79 stores +0x14 of NULL.");
    // The icon word at 0x47b1a4 + 8 * category: categories 0..2 are retail_achievement_menu::icons; 3..12 read on
    // into Menus::s_helpSpecializedEntries 0x47b1b8, which follows it (the retail Achievements.gmap has only 0..2).
    constexpr auto categories = static_cast<int32_t>(std::size(achievementCategories));
    constexpr auto adjacent = categories + static_cast<int32_t>(std::size(helpIcons));
    if (achievement.category < 0 || achievement.category >= adjacent)
        throw RetailMenuError(std::string(site) + ": achievement category " + std::to_string(achievement.category) +
                              " is outside retail_achievement_menu::icons 0x47b1a0 and the adjacent "
                              "Menus::s_helpSpecializedEntries 0x47b1b8 (0..12); the original reads the icon word at "
                              "0x47b1a4 + 8 * category, past both tables.");
    widget->achievementSetTitle(achievement.title);
    widget->achievementSetIcon(achievement.category < categories ? achievementCategories[achievement.category].icon
                                                                 : helpIcons[achievement.category - categories].icon);
}

RetailMenuFX& retailMenuManagerFX(const RetailMenuManager& manager, const char* site, const char* what)
{
    try {
        return manager.renderFx().menuFXStack();
    } catch (const RetailMenuError& error) {
        throw RetailMenuError(std::string(site) + ": " + what + " live in the MenuManager +0xbc MenuFX: " + error.what());
    }
}

RetailMenuFX& retailMenuAchievementWidgetOwner(const RetailMenuManager& manager, const char* site)
{
    return retailMenuManagerFX(manager, site, "MenuManager +0x1a4 widgets[10] (Widgets::Achievement)");
}

namespace {
const char* const tutorialStateOwner = "MenuManager::getState(\"Tutorial\") 0x2e4229 and its MenuState::GetDepth 0x2e7351";
}

int32_t retailMenuScriptTutorialDepth(const RetailMenuManager& manager)
{
    return retailMenuStateDepth(retailMenuManagerFX(manager, "MenuState::GetDepth 0x2e7351 of \"Tutorial\"",
                                                    tutorialStateOwner),
                                "Tutorial");
}

void retailMenuScriptShowTutorial(RetailMenuManager& manager, int32_t first, int32_t second)
{
    const char* site = "Script::executeCommand case 47 ShowTutorial 0x33abc8";
    RetailMenuFX& menu = retailMenuManagerFX(manager, site, tutorialStateOwner); // before setTutorialIds' store
    manager.setTutorialIds(first, second);                                       // 0x33abd2
    if (retailMenuStateDepth(menu, "Tutorial") != 0) manager.popAll(true);        // 0x33abe0..0x33abec, 0x33c1c2
    manager.push("Tutorial", true);                                               // 0x33abf8
}

void retailMenuScriptHideTutorial(RetailMenuManager& manager)
{
    if (manager.getDepth() > 0) manager.popTo("Tutorial", true, true); // 0x33ab7c..0x33ab94
}

void retailMenuScriptShowAchievement(const RetailMenuManager& manager, const RetailMenuAchievement& achievement)
{
    const char* site = "ScriptManager::update 0x33f84e (the achievement popup)";
    RetailMenuFX& menu = retailMenuAchievementWidgetOwner(manager, site);
    RetailMenuWidget* widget = menuWidgetAt(menu, 10);
    (void)retailMenuGetState(menu, "Achievement"); // 0x33f86e: SetAchievement does not read it
    retailMenuAchievementSetAchievement(menu, achievement); // stops on a NULL widget before the Show through it
    widget->show();
    widget->updateLocalization();
    menu.manager.renderFx().playSound(0xd9);
    menu.manager.allWidgetsHidden = false; // MenuManager::resetWidgetVisibility 0x2e3e7c: +0xc4 = 0
}

void retailMenuScriptHideAchievement(const RetailMenuManager& manager)
{
    const char* site = "ScriptManager::update 0x33f6de (the achievement popup timeout)";
    RetailMenuFX& menu = retailMenuAchievementWidgetOwner(manager, site);
    RetailMenuWidget* widget = menuWidgetAt(menu, 10);
    if (!widget)
        throw RetailMenuError(std::string(site) + ": MenuManager +0x1a8 has no widget 10 and the original calls vt+8 "
                                                  "Hide through NULL.");
    widget->hide(true);
}

// Menus::Services::GotFocus 0x2e8d19: Menus::InGameMenu::GotFocus, then the IGMenu buttons 0x103d / 0x1039 / 0x103a /
// 0x103c, title 0x1035, back 0x1027, "Show4" (0x419f0c) and BlackBox::SetState(0).
void RetailMenuState::servicesGotFocus()
{
    inGameMenuGotFocus();
    configureFourButtonMenu(menu, "Menus::Services::GotFocus 0x2e8d19", {0x103d, 0x1039, 0x103a, 0x103c}, 0x1035,
                            "Show4");
}

// Menus::Infos::GotFocus 0x2e88d5: Menus::InGameMenu::GotFocus; MenuManager::getState("Map")->GetDepth() 0x2e88ec (the
// result is unused); then the IGMenu buttons 0x105e / 0x105f / 0x1060 / 0x100e, title 0x1037, back 0x1027, "Show5"
// and BlackBox::SetState(0).
void RetailMenuState::infosGotFocus()
{
    inGameMenuGotFocus();
    retailMenuStateDepth(menu, "Map");
    configureFourButtonMenu(menu, "Menus::Infos::GotFocus 0x2e88d5", {0x105e, 0x105f, 0x1060, 0x100e}, 0x1037, "Show5");
}

// Menus::ServiceMissions::GotFocus 0x2e8fe9: Menus::Services::GotFocus; Widgets::IGMenu::SetActiveButton(widget 1, 0,
// true); ScriptManager::getAvailableMissionScripts into an empty vector; count = the scripts whose
// Mission::mission(getMissionId()) record is not NULL; widget 0x12 (Widgets::Arrows) SetListener(this) and
// SetPageCount(count, 0, true) 0x2ebe9d (whose Notify(this, 2) fills the page).
void RetailMenuState::serviceMissionsGotFocus()
{
    const char* site = "Menus::ServiceMissions::GotFocus 0x2e8fe9";
    servicesGotFocus();
    igMenuSetActiveButton(menu, 0, site);
    auto& host = menu.manager.renderFx();
    int32_t count = 0;
    for (const uint32_t script : host.availableMissionScripts())
        if (host.scriptMission(script)) ++count;
    auto& arrows = requiredWidget(menu, 0x12, site, "MenuWidget::SetListener 0x2ebe49");
    arrows.setListener(this);
    retailMenuArrowsSetPageCount(menu, arrows, count, 0, true);
}

// Menus::Services::Notify 0x2eb5d9: Menus::InGameMenu::Notify (1 returns 1); then only message 2 from widget 1: sound
// 0xde in the SoundManager +0x8c bracket, and Widgets::IGMenu::GetLastPressedButton (+0x48) 0 / 1 / 2 / 3 is
// MenuManager::switchTo("ServiceMissions" / "ServiceWeaponShop" / "ServiceCarRental" / "ServiceCorruption", false);
// returns 1 for any button. Anything else is 0.
int32_t RetailMenuState::servicesNotify(const RetailMenuWidget* source, int32_t message)
{
    if (inGameMenuNotify(source, message)) return 1;
    const RetailMenuWidget* igMenu = menuWidgetAt(menu, 1);
    if (source != igMenu || message != 2) return 0;
    menu.manager.renderFx().playSound(0xde);
    if (!igMenu)
        throw RetailMenuError("Menus::Services::Notify 0x2eb5d9: message 2 from a NULL widget 1 "
                              "(Widgets::IGMenu::GetLastPressedButton 0x2ebe95 reads +0x48 of NULL).");
    static constexpr const char* pages[] = {"ServiceMissions", "ServiceWeaponShop", "ServiceCarRental",
                                            "ServiceCorruption"};
    const int32_t button = igMenu->word(0x48);
    if (button >= 0 && button < 4) menu.manager.switchTo(pages[button], false);
    return 1;
}

// Menus::ServiceMissions::Notify 0x2eb9dd: Menus::Services::Notify (1 returns 1); then only messages 1 / 2 from widget
// 0x12 (Widgets::Arrows): the available scripts again; walking them while valid <= GetCurrentPage (re-read each
// step), record = Mission::mission(getMissionId()) of each (the last one read, also a NULL one), chosen = the last
// script with a record (valid += 1); then widget 6 (Widgets::Mission) SetScript(chosen) and vt+0x18, widget 0xf
// (Widgets::Title) SetTextId(record ? record +16 : 0x104a) and vt+0x18; returns 1.
int32_t RetailMenuState::serviceMissionsNotify(const RetailMenuWidget* source, int32_t message)
{
    const char* site = "Menus::ServiceMissions::Notify 0x2eb9dd";
    if (servicesNotify(source, message)) return 1;
    const RetailMenuWidget* arrows = menuWidgetAt(menu, 0x12);
    if (source != arrows || (message != 1 && message != 2)) return 0;
    if (!arrows)
        throw RetailMenuError(std::string(site) + ": message " + std::to_string(message) +
                              " from a NULL widget 0x12 (Widgets::Arrows::GetCurrentPage reads +0x18 of NULL).");
    auto& host = menu.manager.renderFx();
    const std::vector<uint32_t> scripts = host.availableMissionScripts();
    std::optional<uint32_t> chosen;
    std::optional<RetailMenuMissionRecord> record;
    int32_t valid = 0;
    for (size_t i = 0; i < scripts.size() && valid <= arrows->arrowsCurrentPage(); ++i) {
        record = host.scriptMission(scripts[i]);
        if (record) {
            chosen = scripts[i];
            ++valid;
        }
    }
    auto& mission = requiredWidget(menu, 6, site, "Widgets::Mission::SetScript 0x2ebf05");
    mission.missionSetScript(chosen);
    mission.updateLocalization();
    auto& title = requiredWidget(menu, 0xf, site, "Widgets::Title::SetTextId 0x2ebe6d");
    title.titleSetTextId(record ? record->title : 0x104a);
    title.updateLocalization();
    return 1;
}

// Menus::Infos::Notify 0x2ea7f5 (+0x68 the twitter confirm): Menus::InGameMenu::Notify (1 returns 1); then only message 2
// from widget 1: sound 0xde in the SoundManager +0x8c bracket, then by Widgets::IGMenu::GetLastPressedButton (+0x48):
// 0 / 1 / 2 / 3 MenuManager::switchTo("InfoAchievements" / "InfoStatistics" / "InfoHelp" / "InfoAbout", false);
// 4: MenuManager::clearFocus 0x2e44ed; with GSLoading::isGameLoaded: +0x68 = 1, Menus::Dialog::SetMessage(getState(
// "Confirm"), Mission::getState() == 4 ? 0x1021 : 0x1020), push("Confirm", false); else launchTwitter. Returns 1 for any
// button; anything else is 0.
int32_t RetailMenuState::infosNotify(const RetailMenuWidget* source, int32_t message)
{
    if (inGameMenuNotify(source, message)) return 1;
    const RetailMenuWidget* igMenu = menuWidgetAt(menu, 1);
    if (source != igMenu || message != 2) return 0;
    auto& host = menu.manager.renderFx();
    host.playSound(0xde);
    if (!igMenu)
        throw RetailMenuError("Menus::Infos::Notify 0x2ea7f5: message 2 from a NULL widget 1 "
                              "(Widgets::IGMenu::GetLastPressedButton 0x2ebe95 reads +0x48 of NULL).");
    static constexpr const char* pages[] = {"InfoAchievements", "InfoStatistics", "InfoHelp", "InfoAbout"};
    const int32_t button = igMenu->word(0x48);
    if (button >= 0 && button < 4) {
        menu.manager.switchTo(pages[button], false);
    } else if (button == 4) {
        retailMenuClearFocus(menu);
        if (menu.host.gameLoaded()) {
            setByte(0x68, 1);
            RetailMenuState* confirm = menu.getState("Confirm");
            retailMenuDialogSetMessage(menu, confirm, host.missionState() == 4 ? 0x1021 : 0x1020);
            menu.manager.push("Confirm", false);
        } else {
            host.launchTwitter();
        }
    }
    return 1;
}

// Menus::Infos::Update 0x2eab21 (InfoAchievements / InfoAbout / InfoHelp / InfoStatistics): MenuState::Update (nothing);
// with +0x68: +0x68 = 0, then Menus::Confirm::Confirmed of getState("Confirm"): launchTwitter, else sound 0xdb.
void RetailMenuState::infosUpdate()
{
    if (!byte(0x68)) return;
    setByte(0x68, 0);
    auto& host = menu.manager.renderFx();
    if (retailMenuConfirmConfirmed(menu.getState("Confirm"))) host.launchTwitter();
    else host.playSound(0xdb);
}

// Menus::InfoAchievements::GotFocus 0x2e89c1: Menus::Infos::GotFocus; widget 0x12 (Widgets::Arrows) SetListener(this)
// and SetPageCount(3, 0, !+0x68) (whose Notify(this, 2) fills the page); Widgets::IGMenu::SetActiveButton(widget 1, 0,
// true).
void RetailMenuState::infoAchievementsGotFocus()
{
    const char* site = "Menus::InfoAchievements::GotFocus 0x2e89c1";
    infosGotFocus();
    auto& arrows = requiredWidget(menu, 0x12, site, "MenuWidget::SetListener 0x2ebe49");
    arrows.setListener(this);
    retailMenuArrowsSetPageCount(menu, arrows, 3, 0, byte(0x68) == 0);
    igMenuSetActiveButton(menu, 0, site);
}

// Menus::InfoAchievements::LostFocus 0x2e9335: Widgets::Title::SetIcon(widget 0xf, NULL); Menus::InGameMenu::LostFocus
// (widget 1 SetListener(NULL)); widget 0x12 SetListener(NULL).
void RetailMenuState::infoAchievementsLostFocus()
{
    const char* site = "Menus::InfoAchievements::LostFocus 0x2e9335";
    requiredWidget(menu, 0xf, site, "Widgets::Title::SetIcon 0x2ecbdd").titleSetIcon(nullptr);
    setWidgetListener(menu, 1, nullptr, "Menus::InGameMenu::LostFocus 0x2e9309");
    setWidgetListener(menu, 0x12, nullptr, site);
}

// OG-481: Menus::ServiceCorruption::GotFocus 0x2e8dc9: Menus::Services::GotFocus; Widgets::IGMenu::SetActiveButton(
// widget 1, 3, true); widget 5 (Widgets::Corruption; NULL while +0x1a8 <= 5) SetListener(this) and
// SetWantedLevel(WantedLevelManager::getInstance 0x2dba05 +8) 0x2ebf25.
void RetailMenuState::serviceCorruptionGotFocus()
{
    const char* site = "Menus::ServiceCorruption::GotFocus 0x2e8dc9";
    servicesGotFocus();
    igMenuSetActiveButton(menu, 3, site);
    auto& corruption = requiredWidget(menu, 5, site, "MenuWidget::SetListener 0x2ebe49");
    corruption.setListener(this);
    corruption.corruptionSetWantedLevel(menu.manager.renderFx().wantedLevel());
}

// OG-481: Menus::ServiceCorruption::Notify 0x2eb6a9: Menus::Services::Notify (1 returns 1); then only message 1 from
// widget 5 (else 0): level = WantedLevelManager +8; PlayerTest::GetPlayer; level <= 0 is 0; unless
// PlayerTest::isRichAsCroesus, PlayerTest +0x1a4 <= 1499 is 0; else WantedLevelManager +8 = clamp(level - 1, 0, 5),
// _processWantedLevel 0x342e05, PlayerTest::subCash(1500) 0x30189d, widget 5 SetWantedLevel(level - 1), this vt+0x30
// (MenuState::UpdateLocalization); 1.
int32_t RetailMenuState::serviceCorruptionNotify(const RetailMenuWidget* source, int32_t message)
{
    const char* site = "Menus::ServiceCorruption::Notify 0x2eb6a9";
    if (servicesNotify(source, message)) return 1;
    RetailMenuWidget* corruption = menuWidgetAt(menu, 5);
    if (source != corruption || message != 1) return 0;
    auto& host = menu.manager.renderFx();
    const int32_t level = host.wantedLevel();
    if (level <= 0) return 0;
    if (!host.richAsCroesus() && host.playerCash() <= 0x5db) return 0;
    const int32_t lowered = level - 1;
    host.setWantedLevel(lowered > 5 ? 5 : (lowered < 0 ? 0 : lowered));
    host.processWantedLevel();
    host.subPlayerCash(0x5dc);
    if (!corruption)
        throw RetailMenuError(std::string(site) + ": MenuManager +0x1a8 has no widget 5 and "
                                                  "Widgets::Corruption::SetWantedLevel 0x2ebf25 writes +0x14 of NULL.");
    corruption->corruptionSetWantedLevel(lowered);
    updateLocalization();
    return 1;
}

// ---------------------------------------------------------------- OG-483: the shops

// The +0x68 price scale of the shop states (ServiceCarRental 0x2e8351 / ServiceWeaponShop 0x2e83a1 store 1.0f, the
// InGame constructors 0x2ea14d / 0x2ea1b5 0.75f).
float RetailMenuState::shopScale() const
{
    const int32_t bits = word(0x68);
    float value;
    std::memcpy(&value, &bits, sizeof value);
    return value;
}

namespace {
// MenuManager::s_WeaponShopDataCount 0x41922c (8) and s_WeaponShopData 0x47b074 (retail_weapon_manager.h).
constexpr int32_t weaponShopCount = static_cast<int32_t>(retailWeaponShopData.size());

const RetailWeaponShopEntry& weaponShopEntry(int32_t index, const char* site)
{
    if (index < 0 || index >= weaponShopCount)
        throw RetailMenuError(std::string(site) + ": MenuManager::s_WeaponShopData index " + std::to_string(index) +
                              " is outside the 8 records (the original reads past the table).");
    return retailWeaponShopData[static_cast<size_t>(index)];
}

const RetailMenuFX::CarRental& carRentalEntry(const RetailMenuFX& menu, int32_t index, const char* site)
{
    if (index < 0 || index >= static_cast<int32_t>(menu.carRentals.size()))
        throw RetailMenuError(std::string(site) + ": MenuManager::s_CarRentalData index " + std::to_string(index) +
                              " is outside the " + std::to_string(menu.carRentals.size()) +
                              " ./CarRentals.gmap records (the original reads a NULL or stray record).");
    return menu.carRentals[static_cast<size_t>(index)];
}

// sprintf(buf, "%s%s" 0x419e70, frame, selected ? "_sel" 0x419e68 : "" 0x44d91c).
std::string shopFrame(const char* frame, bool selected) { return std::string(frame) + (selected ? "_sel" : ""); }

// The Widgets::Arrows GetCurrentPage 0x2ebf01 read of widget 0x12 (NULL while +0x1a8 <= 0x12, dereferenced).
int32_t shopPage(const RetailMenuWidget* arrows, const char* site)
{
    if (!arrows)
        throw RetailMenuError(std::string(site) + ": MenuManager +0x1a8 has no widget 0x12 and "
                                                  "Widgets::Arrows::GetCurrentPage 0x2ebf01 reads +0x18 of NULL.");
    return arrows->arrowsCurrentPage();
}

RetailMenuWidget& shopWidget(RetailMenuWidget* shop, const char* site, const char* callee)
{
    if (!shop)
        throw RetailMenuError(std::string(site) + ": MenuManager +0x1a8 has no widget 3 and the original calls " + callee +
                              " on NULL.");
    return *shop;
}

// widget 16 (Widgets::Money; NULL while +0x1a8 <= 16) vt+0x18 UpdateLocalization, called without a test.
void shopMoneyUpdate(RetailMenuFX& menu, const char* site)
{
    requiredWidget(menu, 16, site, "Widgets::Money::UpdateLocalization 0x2edaf1").updateLocalization();
}
} // namespace

// Menus::ServiceCarRental::GotFocus 0x2e8e31 / Menus::ServiceWeaponShop::GotFocus 0x2e8f0d: Menus::Services::GotFocus;
// widget 3 (Widgets::Shop; NULL while +0x1a8 <= 3) SetListener(this); Widgets::IGMenu::SetActiveButton(widget 1, 2 / 1,
// true); widget 0x12 (Widgets::Arrows) SetListener(this) and SetPageCount((count - 1) / 4 + 1, selection < 0 ? 0 :
// selection >> 2, true) 0x2ebe9d (count: s_CarRentalDataCount 0x4b716c / s_WeaponShopDataCount 0x41922c; selection
// +0x6c / +0x70). SetPageCount's Notify(this, 2) fills the page.
void RetailMenuState::shopGotFocus(bool rental)
{
    const char* site = rental ? "Menus::ServiceCarRental::GotFocus 0x2e8e31" : "Menus::ServiceWeaponShop::GotFocus 0x2e8f0d";
    servicesGotFocus();
    requiredWidget(menu, 3, site, "MenuWidget::SetListener 0x2ebe49").setListener(this);
    igMenuSetActiveButton(menu, rental ? 2 : 1, site);
    auto& arrows = requiredWidget(menu, 0x12, site, "MenuWidget::SetListener 0x2ebe49");
    arrows.setListener(this);
    const int32_t count = rental ? static_cast<int32_t>(menu.carRentals.size()) : weaponShopCount;
    const int32_t selection = word(rental ? 0x6c : 0x70);
    retailMenuArrowsSetPageCount(menu, arrows, (count - 1) / 4 + 1, selection < 0 ? 0 : selection >> 2, true);
}

// Menus::InGameCarRental::GotFocus 0x2e8ed9 / Menus::InGameWeaponShop::GotFocus 0x2e8fb5: the Service shop's GotFocus;
// then on widget 1 (Widgets::IGMenu; NULL while +0x1a8 <= 1) HideButtons 0x2ec2c5 and SetTitleText(0x103a / 0x3020)
// 0x2ebe8d.
void RetailMenuState::inGameShopGotFocus(bool rental)
{
    const char* site = rental ? "Menus::InGameCarRental::GotFocus 0x2e8ed9" : "Menus::InGameWeaponShop::GotFocus 0x2e8fb5";
    shopGotFocus(rental);
    auto& igMenu = requiredWidget(menu, 1, site, "Widgets::IGMenu::HideButtons 0x2ec2c5");
    igMenu.igMenuHideButtons();
    igMenu.igMenuSetTitleText(rental ? 0x103a : 0x3020);
}

// Menus::ServiceCarRental::LostFocus 0x2e9435 / Menus::ServiceWeaponShop::LostFocus 0x2e9461: Menus::InGameMenu::LostFocus
// 0x2e9309 (widget 1 SetListener(NULL)), then widget 0x12 SetListener(NULL); widget 3 keeps this state as listener.
void RetailMenuState::shopLostFocus(bool rental)
{
    setWidgetListener(menu, 1, nullptr, "Menus::InGameMenu::LostFocus 0x2e9309");
    setWidgetListener(menu, 0x12, nullptr,
                      rental ? "Menus::ServiceCarRental::LostFocus 0x2e9435" : "Menus::ServiceWeaponShop::LostFocus 0x2e9461");
}

// Menus::ServiceWeaponShop::Refresh 0x2e7ac5: shop = widget 3, arrows = widget 0x12 (each NULL past +0x1a8); Shop::Reset
// 0x2eef25; SetAvailabilityText(WeaponManager::getWeaponLimitedTo(-1) 0x3311d1 != -1 ? 0x104a : 0x103b) 0x2ebf09; then
// for i 0..3 (stopping when s_WeaponShopDataCount <= i: the original compares i, not the index): index =
// GetCurrentPage (re-read each item) * 4 + i; price = f2iz(i2f(price) * +0x68); getWeaponLimitedTo(-1) again;
// flags = limit == -1 && (the +0x6c InGame byte || !restricted) ? (PlayerTest +0x1ac == 0 && (isRichAsCroesus ||
// price <= +0x1a4) ? 7 : 6) : 4; category 73 (low half of +4): value 1 (the vest) with PlayerTest +0x1fc[+0x1ac] ==
// 200, or value 2 (health) with (PlayerTest +4) vt+0x4c getMaxHealth == vt+0x50 getHealth, clears bit 0; SetItem(i,
// textId, price, "%s%s"(frame, flags & 1 ? "_sel" : ""), flags) 0x2ecb21. Then this vt+0x30 (UpdateLocalization).
void RetailMenuState::weaponShopRefresh()
{
    const char* site = "Menus::ServiceWeaponShop::Refresh 0x2e7ac5";
    RetailMenuWidget* shop = menuWidgetAt(menu, 3);
    RetailMenuWidget* arrows = menuWidgetAt(menu, 0x12);
    auto& host = menu.manager.renderFx();
    auto& items = shopWidget(shop, site, "Widgets::Shop::Reset 0x2eef25");
    items.shopReset();
    items.shopSetAvailabilityText(host.weaponLimitedTo() != -1 ? 0x104a : 0x103b);
    const float scale = shopScale();
    const bool inGame = byte(0x6c) != 0;
    for (int32_t i = 0; i < 4; ++i) {
        const int32_t page = shopPage(arrows, site);
        if (weaponShopCount <= i) break;
        const auto& entry = weaponShopEntry(page * 4 + i, site);
        const int32_t price = retailF2iz(static_cast<float>(entry.price) * scale);
        int32_t flags = 4;
        if (host.weaponLimitedTo() == -1 && (inGame || entry.restricted == 0))
            flags = host.playerContext() == 0 && (host.richAsCroesus() || price <= host.playerCash()) ? 7 : 6;
        if ((entry.code & 0xffff) == 73) {
            const int32_t value = static_cast<int32_t>(entry.code) >> 16;
            if (value == 1) {
                if (host.playerArmor() == 200) flags &= ~1;
            } else if (value == 2) {
                if (host.playerMaxHealth() == host.playerHealth()) flags &= ~1;
            }
        }
        const std::string frame = shopFrame(entry.frame, (flags & 1) != 0);
        items.shopSetItem(static_cast<uint32_t>(i), entry.textId, price, frame.c_str(), flags);
    }
    updateLocalization();
}

// Menus::ServiceCarRental::Notify 0x2eb761's page fill (a message 1 / 2 of widget 0x12): SetAvailabilityText(0x103b),
// Shop::Reset, then for i 0..3 with index = GetCurrentPage (re-read each item) * 4 + i, stopping at index >=
// s_CarRentalDataCount: price = f2iz(i2f(record +8) * +0x68); flags = PlayerTest +0x1ac != 0 ? 6 : isRichAsCroesus ||
// price <= +0x1a4 ? 7 : 6; SetItem(i, record +4, price, "%s%s"(record name, flags == 7 ? "_sel" : ""), flags); then
// this vt+0x30.
void RetailMenuState::carRentalFill(RetailMenuWidget& shop, RetailMenuWidget* arrows)
{
    const char* site = "Menus::ServiceCarRental::Notify 0x2eb761";
    auto& host = menu.manager.renderFx();
    shop.shopSetAvailabilityText(0x103b);
    shop.shopReset();
    const float scale = shopScale();
    const auto count = static_cast<int32_t>(menu.carRentals.size());
    for (int32_t i = 0; i < 4; ++i) {
        const int32_t index = shopPage(arrows, site) * 4 + i;
        if (index >= count) break;
        const auto& rental = carRentalEntry(menu, index, site);
        const int32_t price = retailF2iz(static_cast<float>(rental.price) * scale);
        int32_t flags = 6;
        if (host.playerContext() == 0 && (host.richAsCroesus() || price <= host.playerCash())) flags = 7;
        const std::string frame = shopFrame(rental.name.c_str(), flags == 7);
        shop.shopSetItem(static_cast<uint32_t>(i), rental.textId, price, frame.c_str(), flags);
    }
    updateLocalization();
}

// Menus::ServiceWeaponShop::Notify 0x2eb921 / Menus::ServiceCarRental::Notify 0x2eb761: Menus::Services::Notify (1
// returns 1); then, against widget 0x12 (Widgets::Arrows) first: messages 1 / 2 are the weapon shop's Refresh / the
// rental page fill, 1; against widget 3 (Widgets::Shop): message 1 stores GetCurrentPage * 4 + GetSelectedItem (+0x44)
// at +0x70 / +0x6c, Menus::Dialog::SetMessage(getState("Confirm" 0x418138), 0x1024 / 0x1020) 0x2e75dd and
// MenuManager::push("Confirm", false), 1. Anything else is 0.
int32_t RetailMenuState::weaponShopNotify(const RetailMenuWidget* source, int32_t message)
{
    const char* site = "Menus::ServiceWeaponShop::Notify 0x2eb921";
    if (servicesNotify(source, message)) return 1;
    RetailMenuWidget* arrows = menuWidgetAt(menu, 0x12);
    RetailMenuWidget* shop = menuWidgetAt(menu, 3);
    if (source == arrows) {
        if (message != 1 && message != 2) return 0;
        weaponShopRefresh();
        return 1;
    }
    if (source != shop || message != 1) return 0;
    const int32_t selected = shopWidget(shop, site, "Widgets::Shop::GetSelectedItem 0x2ebf0d").shopSelectedItem();
    setWord(0x70, shopPage(arrows, site) * 4 + selected);
    retailMenuDialogSetMessage(menu, menu.getState("Confirm"), 0x1024);
    menu.manager.push("Confirm", false);
    return 1;
}

int32_t RetailMenuState::carRentalNotify(const RetailMenuWidget* source, int32_t message)
{
    const char* site = "Menus::ServiceCarRental::Notify 0x2eb761";
    if (servicesNotify(source, message)) return 1;
    RetailMenuWidget* arrows = menuWidgetAt(menu, 0x12);
    RetailMenuWidget* shop = menuWidgetAt(menu, 3);
    if (source == arrows) {
        if (message != 1 && message != 2) return 0;
        carRentalFill(shopWidget(shop, site, "Widgets::Shop::SetAvailabilityText 0x2ebf09"), arrows);
        return 1;
    }
    if (source != shop || message != 1) return 0;
    const int32_t selected = shopWidget(shop, site, "Widgets::Shop::GetSelectedItem 0x2ebf0d").shopSelectedItem();
    setWord(0x6c, shopPage(arrows, site) * 4 + selected);
    retailMenuDialogSetMessage(menu, menu.getState("Confirm"), 0x1020);
    menu.manager.push("Confirm", false);
    return 1;
}

// Menus::ServiceWeaponShop::Update 0x2eb45d: MenuState::Update (nothing); with +0x70 >= 0: Menus::Confirm::Confirmed
// 0x2e7385 of getState("Confirm"):
//   yes: price = f2iz(i2f(price) * +0x68); unless isRichAsCroesus, price > PlayerTest +0x1a4 buys nothing (silent);
//     else category 73: value 1 stores 200 at PlayerTest +0x1fc[+0x1ac], value 2 stores (PlayerTest +4) vt+0x4c
//     getMaxHealth at PlayerTest +0xe0 (health); category 163: CHudManager::switchWeapon(WeaponManager::unlockWeapon(
//     value) 0x331665) 0x323d19; then PlayerTest::subCash(price) 0x30189d, widget 16 vt+0x18, sound 0x8f in the
//     SoundManager +0x8c bracket, Refresh.
//   no: sound 0xdb in the bracket.
// then +0x70 = -1.
void RetailMenuState::weaponShopUpdate()
{
    const char* site = "Menus::ServiceWeaponShop::Update 0x2eb45d";
    const int32_t selection = word(0x70);
    if (selection < 0) return;
    auto& host = menu.manager.renderFx();
    if (retailMenuConfirmConfirmed(menu.getState("Confirm"))) {
        const auto& entry = weaponShopEntry(selection, site);
        const int32_t price = retailF2iz(static_cast<float>(entry.price) * shopScale());
        if (host.richAsCroesus() || price <= host.playerCash()) {
            const int32_t category = static_cast<int32_t>(entry.code & 0xffff);
            const int32_t value = static_cast<int32_t>(entry.code) >> 16;
            if (category == 73) {
                if (value == 1) host.setPlayerArmor(200);
                else if (value == 2) host.setPlayerHealth(host.playerMaxHealth());
            } else if (category == 163) {
                host.unlockAndSwitchWeapon(value);
            }
            host.subPlayerCash(price);
            shopMoneyUpdate(menu, site);
            host.playSound(0x8f);
            weaponShopRefresh();
        }
    } else {
        host.playSound(0xdb);
    }
    setWord(0x70, -1);
}

// Menus::ServiceCarRental::Update 0x2eb12d: MenuState::Update (nothing); with +0x6c >= 0: Menus::Confirm::Confirmed of
// getState("Confirm"):
//   yes: price = f2iz(i2f(record +8) * +0x68); unless isRichAsCroesus, price > PlayerTest +0x1a4 rents nothing
//     (silent); else the rented Vehicle of record +0xc (RetailMenuHost::rentVehicle, the world's
//     retailWorldMenuRentVehicle), PlayerTest::subCash(price), widget 16 vt+0x18, sound 0x93 in the bracket and
//     MenuManager::popTo("Map" 0x40b608, false, true).
//   no: sound 0xdb in the bracket.
// then +0x6c = -1.
void RetailMenuState::carRentalUpdate()
{
    const char* site = "Menus::ServiceCarRental::Update 0x2eb12d";
    const int32_t selection = word(0x6c);
    if (selection < 0) return;
    auto& host = menu.manager.renderFx();
    if (retailMenuConfirmConfirmed(menu.getState("Confirm"))) {
        const auto& rental = carRentalEntry(menu, selection, site);
        const int32_t price = retailF2iz(static_cast<float>(rental.price) * shopScale());
        if (host.richAsCroesus() || price <= host.playerCash()) {
            host.rentVehicle(rental.metatype);
            host.subPlayerCash(price);
            shopMoneyUpdate(menu, site);
            host.playSound(0x93);
            menu.manager.popTo("Map", false, true);
        }
    } else {
        host.playSound(0xdb);
    }
    setWord(0x6c, -1);
}

// OG-481: Menus::InfoStatistics::GotFocus 0x2e8991 / Menus::InfoAbout::GotFocus 0x2e8a25.
void RetailMenuState::infoPageGotFocus(bool about)
{
    const char* site = about ? "Menus::InfoAbout::GotFocus 0x2e8a25" : "Menus::InfoStatistics::GotFocus 0x2e8991";
    infosGotFocus();
    igMenuSetActiveButton(menu, about ? 3 : 1, site);
}

// OG-481: Menus::InfoHelp::GotFocus 0x2e8a55: Menus::Infos::GotFocus; widget 0x12 (Widgets::Arrows; NULL while +0x1a8 <=
// 0x12) SetListener(this) and SetPageCount(Menus::InfoHelp's page count 0x4b7cec, 0, !+0x68) (whose Notify(this, 2) fills
// the page); Widgets::IGMenu::SetActiveButton(widget 1, 2, true).
void RetailMenuState::infoHelpGotFocus()
{
    const char* site = "Menus::InfoHelp::GotFocus 0x2e8a55";
    infosGotFocus();
    auto& arrows = requiredWidget(menu, 0x12, site, "MenuWidget::SetListener 0x2ebe49");
    arrows.setListener(this);
    retailMenuArrowsSetPageCount(menu, arrows, infoHelpPages, 0, byte(0x68) == 0);
    igMenuSetActiveButton(menu, 2, site);
}

// OG-481: Menus::InfoHelp::Notify 0x2eaa05: Menus::Infos::Notify (1 returns 1); then only messages 1 / 2 from widget 0x12
// (Widgets::Arrows): page = GetCurrentPage; walking the six entries with first = the pages before them, the entry whose
// end - page exceeds page - first is chosen (none: returns 1); widget 0xf (Widgets::Title) SetTextId(entry title) and
// vt+0x18; widget 0xd (Widgets::Help) SetTextId(page - first + entry page), SetIcon(the matching icon, else "empty") and
// vt+0x18; returns 1. Widgets 0xf / 0xd are called through without a NULL test.
int32_t RetailMenuState::infoHelpNotify(const RetailMenuWidget* source, int32_t message)
{
    const char* site = "Menus::InfoHelp::Notify 0x2eaa05";
    if (infosNotify(source, message)) return 1;
    const RetailMenuWidget* arrows = menuWidgetAt(menu, 0x12);
    if (source != arrows || (message != 1 && message != 2)) return 0;
    if (!arrows)
        throw RetailMenuError(std::string(site) + ": message " + std::to_string(message) +
                              " from a NULL widget 0x12 (Widgets::Arrows::GetCurrentPage reads +0x18 of NULL).");
    const int32_t page = arrows->arrowsCurrentPage();
    int32_t first = 0;
    for (const auto& entry : helpEntries) {
        const int32_t span = entry[2] - entry[1];
        const int32_t offset = page - first;
        if (span <= offset) {
            first += span;
            continue;
        }
        auto& title = requiredWidget(menu, 0xf, site, "Widgets::Title::SetTextId 0x2ebe6d");
        title.titleSetTextId(entry[0]);
        title.updateLocalization();
        const int32_t text = offset + entry[1];
        auto& help = requiredWidget(menu, 0xd, site, "Widgets::Help::SetTextId 0x2ebf31");
        help.helpSetTextId(text);
        const char* icon = "empty";
        for (const auto& candidate : helpIcons)
            if (candidate.textId == text) {
                icon = candidate.icon;
                break;
            }
        help.helpSetIcon(icon);
        help.updateLocalization();
        return 1;
    }
    return 1;
}

// Menus::InfoAchievements::Notify 0x2ea925: Menus::Infos::Notify (1 returns 1); then only messages 1 / 2 from widget
// 0x12 (Widgets::Arrows): page = GetCurrentPage; widget 0xf (Widgets::Title) SetTextId(icons[page].textId),
// SetIcon(icons[page].icon), vt+0x18; widget 0xb (Widgets::Achievements) SetCategory(page) and, for message 1, Reset and
// vt+0x18; returns 1.
int32_t RetailMenuState::infoAchievementsNotify(const RetailMenuWidget* source, int32_t message)
{
    const char* site = "Menus::InfoAchievements::Notify 0x2ea925";
    if (infosNotify(source, message)) return 1;
    const RetailMenuWidget* arrows = menuWidgetAt(menu, 0x12);
    if (source != arrows || (message != 1 && message != 2)) return 0;
    if (!arrows)
        throw RetailMenuError(std::string(site) + ": message " + std::to_string(message) +
                              " from a NULL widget 0x12 (Widgets::Arrows::GetCurrentPage reads +0x18 of NULL).");
    const int32_t page = arrows->arrowsCurrentPage();
    if (page < 0 || page > 2)
        throw RetailMenuError(std::string(site) + ": the page " + std::to_string(page) +
                              " is outside the three retail_achievement_menu::icons entries.");
    auto& title = requiredWidget(menu, 0xf, site, "Widgets::Title::SetTextId 0x2ebe6d");
    title.titleSetTextId(achievementCategories[page].textId);
    title.titleSetIcon(achievementCategories[page].icon);
    title.updateLocalization();
    auto& achievements = requiredWidget(menu, 0xb, site, "Widgets::Achievements::SetCategory 0x2ee67d");
    achievements.achievementsSetCategory(arrows->arrowsCurrentPage());
    if (message == 1) {
        achievements.achievementsReset();
        achievements.updateLocalization();
    }
    return 1;
}

// Menus::OptionControls::GotFocus 0x2e8c65: Menus::Options::GotFocus, then Widgets::IGMenu::SetActiveButton(widget 1, 1,
// true).
void RetailMenuState::optionControlsGotFocus()
{
    optionsGotFocus();
    igMenuSetActiveButton(menu, 1, "Menus::OptionControls::GotFocus 0x2e8c65");
}

// Menus::OptionGameSettings::GotFocus 0x2e8b75: Menus::Options::GotFocus; MenuManager::allowCheatsUnlock(true) 0x2e3ec5
// (+0x19b = 1 and MenuManager::s_currentSequenceId = 0); Widgets::IGMenu::SetActiveButton(widget 1, 3, true); widget
// 0x12 (Widgets::Arrows) SetListener(this) and SetPageCount(isGameLoaded && areCheatsUnlocked ? 7 : 1, 0, true) (whose
// Notify(this, 2) fills the page); widget 0x1a (Widgets::GameSetting) SetListener(this).
void RetailMenuState::optionGameSettingsGotFocus()
{
    const char* site = "Menus::OptionGameSettings::GotFocus 0x2e8b75";
    optionsGotFocus();
    menu.manager.cheatsUnlockAllowed = true;
    menu.manager.cheatSequenceIndex = 0;
    igMenuSetActiveButton(menu, 3, site);
    auto& arrows = requiredWidget(menu, 0x12, site, "MenuWidget::SetListener 0x2ebe49");
    arrows.setListener(this);
    const int32_t count = menu.host.gameLoaded() && menu.manager.cheatsUnlocked ? 7 : 1;
    retailMenuArrowsSetPageCount(menu, arrows, count, 0, true);
    setWidgetListener(menu, 0x1a, this, site);
}

// Menus::OptionGameSettings::LostFocus 0x2e93ad: Menus::InGameMenu::LostFocus (widget 1 SetListener(NULL));
// MenuManager::allowCheatsUnlock(false); widget 0x12 and widget 0x1a SetListener(NULL) (the second notifies this state
// with message 0 from widget 0x1a: Notify's Preferences::SampleAndSave).
void RetailMenuState::optionGameSettingsLostFocus()
{
    const char* site = "Menus::OptionGameSettings::LostFocus 0x2e93ad";
    setWidgetListener(menu, 1, nullptr, "Menus::InGameMenu::LostFocus 0x2e9309");
    menu.manager.cheatsUnlockAllowed = false;
    menu.manager.cheatSequenceIndex = 0;
    setWidgetListener(menu, 0x12, nullptr, site);
    setWidgetListener(menu, 0x1a, nullptr, site);
}

// Menus::OptionGameSettings::Notify 0x2eac65 (+0x68 the eight selections, +0x88 the chapter startups): Menus::Options::
// Notify (1 returns 1); id = s_gameSettings[widget 0x12 GetCurrentPage].id (read first). Then:
//   from widget 0x12, messages 1 / 2 only (else 0): widget 0x1a SetTitle(title) and SetTitleId(titleId); type 0:
//     ShowSelection, HideButtonOk, the selection read (id 0 ScriptManager +0x4e, 1 PlayerTest +0x17e damageDisabled, 2
//     WeaponManager::areAmmoUnlimited, 3 PlayerTest::isRichAsCroesus), SetValueId(selection ? 0x1029 : 0x102a); type 1:
//     HideSelection, ShowButtonOk; type 2: selection = 0, ShowSelection, ShowButtonOk, id 4 SetValue("None"), id 7
//     SetValue("Chapter 1"); then the arrows' and the setting's vt+0x18; 1.
//   from widget 0x1a (else 0): message 3 steps +1, 2 steps -1; 1 runs the button (id 4 WeaponManager::unlockAllWeapons
//     with the selection, else lockAllWeapons; 5 ScriptManager::reachRunningCommand(3); 6 rewindRunningScripts; 7
//     resetGame(false, chapterStartup[selection])) and returns 1; any other message (0: the LostFocus SetListener(NULL))
//     is a stack Preferences, Preferences::SampleAndSave(GetDefaultFilename()) 0x3438e5, and 0. A step on a count > 0
//     wraps the selection (0 at count, count - 1 below 0); type 0: SetValueId(selection ? 0x1029 : 0x102a) and the store
//     (id 0 ScriptManager +0x4e, 1 damageDisabled, 2 WeaponManager::unlimitedAmmo, 3 PlayerTest::richAsCroesus); type 2:
//     id 4 SetValue(selection ? "All" : "None"), id 7 sprintf(text[16], "Chapter %d", selection + 1) and SetValue; then
//     the setting's vt+0x18; 1.
int32_t RetailMenuState::optionGameSettingsNotify(const RetailMenuWidget* source, int32_t message)
{
    const char* site = "Menus::OptionGameSettings::Notify 0x2eac65";
    if (optionsNotify(source, message)) return 1;
    RetailMenuWidget* arrows = menuWidgetAt(menu, 0x12);
    RetailMenuWidget* setting = menuWidgetAt(menu, 0x1a);
    if (!arrows)
        throw RetailMenuError(std::string(site) + ": MenuManager +0x1a8 has no widget 0x12 and "
                                                  "Widgets::Arrows::GetCurrentPage reads +0x18 of NULL.");
    const auto entry = [&]() -> const GameSettingEntry& {
        const int32_t page = arrows->arrowsCurrentPage();
        if (page < 0 || page > 6)
            throw RetailMenuError(std::string(site) + ": the page " + std::to_string(page) +
                                  " is outside the seven Menus::OptionGameSettings::s_gameSettings entries.");
        return gameSettings[page];
    };
    const int32_t id = entry().id;
    const uint32_t selectionAt = 0x68 + 4 * static_cast<uint32_t>(id);
    auto& host = menu.manager.renderFx();
    const auto needSetting = [&]() -> RetailMenuWidget& {
        if (!setting)
            throw RetailMenuError(std::string(site) + ": MenuManager +0x1a8 has no widget 0x1a and the original calls "
                                                      "the Widgets::GameSetting setters on NULL.");
        return *setting;
    };
    if (source == arrows) {
        if (message != 1 && message != 2) return 0;
        auto& widget = needSetting();
        widget.gameSettingSetTitle(entry().title);
        widget.gameSettingSetTitleId(entry().titleId);
        switch (entry().type) {
        case 0: {
            widget.gameSettingShowSelection();
            widget.gameSettingHideButtonOk();
            switch (id) {
            case 0: setWord(selectionAt, host.showTutorials() ? 1 : 0); break;
            case 1: setWord(selectionAt, host.playerDamageDisabled() ? 1 : 0); break;
            case 2: setWord(selectionAt, host.ammoUnlimited() ? 1 : 0); break;
            case 3: setWord(selectionAt, host.richAsCroesus() ? 1 : 0); break;
            default: break;
            }
            widget.gameSettingSetValueId(word(selectionAt) ? 0x1029 : 0x102a);
            break;
        }
        case 1:
            widget.gameSettingHideSelection();
            widget.gameSettingShowButtonOk();
            break;
        case 2:
            setWord(selectionAt, 0);
            widget.gameSettingShowSelection();
            widget.gameSettingShowButtonOk();
            if (id == 4) widget.gameSettingSetValue("None");
            else if (id == 7) widget.gameSettingSetValue("Chapter 1");
            break;
        default: break;
        }
        arrows->updateLocalization();
        widget.updateLocalization();
        return 1;
    }
    if (source != setting) return 0;
    int32_t step;
    switch (message) {
    case 3: step = 1; break;
    case 2: step = -1; break;
    case 1:
        switch (id) {
        case 4:
            if (word(selectionAt)) host.unlockAllWeapons();
            else host.lockAllWeapons();
            break;
        case 5: host.reachRunningCommand(3); break;
        case 6: host.rewindRunningScripts(); break;
        case 7: {
            const int32_t chapter = word(selectionAt);
            if (chapter < 0 || 0x88 + 4 * static_cast<uint32_t>(chapter) + 4 > kind.size)
                throw RetailMenuError(std::string(site) + ": the chapter selection " + std::to_string(chapter) +
                                      " reads chapterStartup outside the 0xa0-byte state.");
            host.resetGame(false, word(0x88 + 4 * static_cast<uint32_t>(chapter)));
            break;
        }
        default: break;
        }
        return 1;
    default:
        host.sampleAndSavePreferences();
        return 0;
    }
    const GameSettingEntry& current = entry();
    if (current.count > 0) {
        int32_t selection = static_cast<int32_t>(static_cast<uint32_t>(word(selectionAt)) + static_cast<uint32_t>(step));
        if (selection >= current.count) selection = 0;
        else if (selection < 0) selection = current.count - 1;
        setWord(selectionAt, selection);
    }
    auto& widget = needSetting();
    const int32_t selection = word(selectionAt);
    if (current.type == 0) {
        widget.gameSettingSetValueId(selection ? 0x1029 : 0x102a);
        switch (id) {
        case 0: host.setShowTutorials(selection != 0); break;
        case 1: host.setPlayerDamageDisabled(selection != 0); break;
        case 2: host.setAmmoUnlimited(selection != 0); break;
        case 3: host.setRichAsCroesus(selection != 0); break;
        default: break;
        }
    } else if (current.type == 2) {
        if (id == 4) {
            widget.gameSettingSetValue(selection ? "All" : "None");
        } else if (id == 7) {
            char text[16];
            std::snprintf(text, sizeof text, "Chapter %d", selection + 1);
            widget.gameSettingSetValue(text);
        }
    }
    widget.updateLocalization();
    return 1;
}

bool RetailMenuState::isModal() // MenuState::IsModal 0x2e7345: 0 (Menus::Confirm 0x2e7349: 1)
{
    if (overridden(0x38)) unported(0x38);
    return kind.modal;
}

// ---------------------------------------------------------------- MenuFX

RetailMenuFX::RetailMenuFX(RetailRenderFX& renderFX, RetailRenderFXHost& fx, RetailMenuFXHost& host,
                           RetailMenuManager& manager)
    : renderFX(renderFX), fx(fx), host(host), manager(manager)
{
}

RetailMenuFX::~RetailMenuFX() = default;

const std::vector<int32_t>& retailMenuWidgetSetupOrder()
{
    static const std::vector<int32_t> order{0,    1,    2,    3,    4,    5,    6,    7,    8,    9,    10,
                                            11,   12,   13,   14,   15,   16,   17,   18,   19,   20,   21,
                                            22,   23,   24,   0x19, 0x1d, 0x1a, 0x1b, 0x1c, 0x1e, 0x1f};
    return order;
}

void RetailMenuFX::setup()
{
    // OG-483: MenuManager::setup 0x2e574d first reads ResStream("./CarRentals.gmap" 0x418f5c, 1), DataStream big-endian:
    // ReadInt count; a positive count allocates s_CarRentalData (count + 1 zeroed pointers) and, per record, ReadInt
    // length, then Structs::CarRental::Read 0x2e4459 (ReadAndAllocateString: ReadInt n and n bytes; ReadInt text id,
    // price, metatype), then Seek(start + length) when the record ended elsewhere.
    carRentals = retailMenuReadCarRentals(host);
    // +0x1a4 resized to 32 (NULL slots), then each slot's constructor in setup's order.
    const auto& kinds = retailMenuWidgetKinds();
    widgets.clear();
    widgets.resize(kinds.size());
    for (const auto slot : retailMenuWidgetSetupOrder())
        widgets[static_cast<size_t>(slot)] = std::make_unique<RetailMenuWidget>(*this, kinds[static_cast<size_t>(slot)]);
    for (const auto& kind : retailMenuStateKinds())
        registerState(std::make_unique<RetailMenuState>(*this, kind), "dummy");
}

std::vector<RetailMenuFX::CarRental> retailMenuReadCarRentals(RetailMenuFXHost& host)
{
    static constexpr const char* site = "MenuManager::setup 0x2e574d";
    const auto bytes = host.resource("CarRentals.gmap");
    if (!bytes)
        throw RetailMenuError(std::string(site) + " reads ./CarRentals.gmap, which is missing (ResStream 0x34ef95).");
    size_t at = 0;
    const auto need = [&](size_t n) {
        if (at + n > bytes->size())
            throw RetailMenuError(std::string(site) + ": DataStream read past the end of ./CarRentals.gmap.");
    };
    const auto readInt = [&] {
        need(4);
        const auto* b = bytes->data() + at;
        at += 4;
        return static_cast<int32_t>((uint32_t{b[0]} << 24) | (uint32_t{b[1]} << 16) | (uint32_t{b[2]} << 8) | b[3]);
    };
    std::vector<RetailMenuFX::CarRental> rentals;
    const int32_t count = readInt();
    for (int32_t i = 0; i < count; ++i) {
        const int32_t length = readInt();
        const size_t next = at + static_cast<size_t>(length);
        RetailMenuFX::CarRental rental;
        const int32_t size = readInt(); // DataStream::ReadAndAllocateString
        if (size < 0) throw RetailMenuError(std::string(site) + ": a negative ./CarRentals.gmap string length.");
        need(static_cast<size_t>(size));
        rental.name.assign(reinterpret_cast<const char*>(bytes->data() + at), static_cast<size_t>(size));
        at += static_cast<size_t>(size);
        rental.textId = readInt();
        rental.price = readInt();
        rental.metatype = readInt();
        if (at != next) at = next; // DataStream::Seek(next, 0)
        rentals.push_back(std::move(rental));
    }
    return rentals;
}

RetailMenuWidget* RetailMenuFX::widget(int32_t index) const
{
    if (index < 0 || index >= widgetCount()) return nullptr;
    return widgets[static_cast<size_t>(index)].get();
}

// MenuFX::RegisterState 0x3edfb9: +0x4 = this, append to +0xd0, +0x48 = Find(character or the state
// name), its vt+0x144(false), then the state's Create (vt+0x8).
void RetailMenuFX::registerState(std::unique_ptr<RetailMenuState> state, const char* character)
{
    auto* registered = state.get();
    states.push_back(std::move(state));
    registered->character = host.find(character ? character : registered->name.c_str());
    if (!registered->character)
        throw RetailMenuError("MenuFX::RegisterState 0x3edfb9 of \"" + registered->name + "\": RenderFX::Find(\"" +
                              (character ? character : registered->name) +
                              "\") is NULL (the original calls its vt+0x144).");
    host.setVisible(registered->character, false);
    registered->create();
}

RetailMenuState* RetailMenuFX::getState(const char* name) const // 0x3ecd89: strcmp(+0x8, name)
{
    for (const auto& state : states)
        if (state->name == name) return state.get();
    return nullptr;
}

RetailMenuState* RetailMenuFX::getCurrentState() const // 0x3ecaa9
{
    return stack.empty() ? nullptr : stack.back();
}

bool RetailMenuFX::isStateInStack(const RetailMenuState* state) const // 0x3ecac5
{
    for (const auto* entry : stack)
        if (entry == state) return true;
    return false;
}

// MenuFX::SetMenu 0x3ed3e1.
void RetailMenuFX::setMenu(const char* name, bool push)
{
    auto* next = getState(name);
    if (!next) return;
    if (!stack.empty()) {
        auto* top = stack.back();
        top->lostFocus();
        bool hideAnim = !push;
        if (push) {
            if (renderFX.playAnim(top->character, "focus_out")) top->animState = 4;
            else hideAnim = true;
        } else {
            top->hide();
        }
        // A switch, or a push whose "focus_out" did not play: PlayAnim(character, "hide") (no Hide call
        // on the push path, 0x3ed41c).
        if (hideAnim && renderFX.playAnim(top->character, "hide")) top->animState = 2;
        top->savedFocus = renderFX.controllers[0].focus; // +0x4c = controller 0 focus (+0x34)
    }
    if (!push) {
        // gameswf::array::resize(depth - 1): with an empty stack the original resizes to -1.
        if (stack.empty())
            throw RetailMenuError("MenuFX::SwitchMenu 0x3ed4f1 (SetMenu 0x3ed3e1) of \"" + std::string(name) +
                                  "\" with an empty state stack: the original resizes +0xe0 to -1.");
        stack.pop_back();
    }
    stack.push_back(next);
    if (!next->character)
        throw RetailMenuError("MenuFX::SetMenu 0x3ed3e1: the state \"" + next->name + "\" has no character.");
    host.setVisible(next->character, true);
    renderFX.context = next->character;          // RenderFX::SetContext 0x3ec3cd
    renderFX.playAnim(next->character, "show");
    if (renderFX.inputBehavior & 1) setFocusDefault(); // vt+0x20
    next->show();
    next->gotFocus();
    next->animState = 1;
}

// MenuFX::PopMenu 0x3ef375. The original reads stack[depth - 1] with no empty check.
void RetailMenuFX::popMenu()
{
    if (stack.empty())
        throw RetailMenuError("MenuFX::PopMenu 0x3ef375 with an empty state stack: the original reads +0xe0[-1].");
    auto* top = stack.back();
    top->lostFocus();
    top->hide();
    renderFX.playAnim(top->character, "hide");
    top->animState = 2;
    renderFX.context = fx.rootMovie(); // SetContext(root +0x10)
    stack.pop_back();
    if (stack.empty()) return;
    auto* back = stack.back();
    host.setVisible(back->character, true);
    renderFX.context = back->character;
    if (!renderFX.playAnim(back->character, "focus_in")) renderFX.playAnim(back->character, "show");
    if ((renderFX.inputBehavior & 1) && back->savedFocus) {
        renderFX.resetFocus(0);
        renderFX.setFocus(back->savedFocus, 0);
    }
    back->gotFocus();
    back->animState = 3;
}

// MenuFX::PopAll 0x3ed60d: Hide (no LostFocus) and +0x50 = 2 down the stack, then SetContext(root movie).
void RetailMenuFX::popAll()
{
    while (!stack.empty()) {
        stack.back()->hide();
        stack.back()->animState = 2;
        stack.pop_back();
    }
    renderFX.context = fx.rootMovie();
}

// MenuFX::SetFocusDefault 0x3ef4b9: the first FindCharacters(context, "btn", 3), else ResetFocus(0).
void RetailMenuFX::setFocusDefault()
{
    const auto buttons = fx.findCharacters(renderFX.context, "btn", 3);
    if (buttons.empty()) renderFX.resetFocus(0);
    else renderFX.setFocus(buttons.front(), 0);
}

// MenuFX::Update 0x3f0139: RenderFX::Update, the top state's Update(int) (vt+0x20), then every
// registered state hiding (+0x50 == 2) whose character stopped (vt+0x8c == 1) and is visible is
// hidden once no controller holds a pressed character (+0x40 + 0x28 * i).
void RetailMenuFX::update(int32_t milliseconds, bool paused)
{
    renderFX.update(milliseconds, paused);
    if (!stack.empty()) stack.back()->update(milliseconds);
    for (const auto& state : states) {
        if (state->animState != 2) continue;
        if (fx.playState(state->character) != 1) continue;
        if (!host.visible(state->character)) continue;
        bool pressed = false;
        for (const auto& controller : renderFX.controllers) pressed = pressed || controller.pressed;
        if (!pressed) host.setVisible(state->character, false);
    }
}

// MenuFX::GetStateHandler 0x3f01d1: from the top down, the state whose character is the event
// character or one of its live parents; else GetCurrentState.
RetailMenuState* RetailMenuFX::getStateHandler(RetailFxRef character)
{
    for (auto it = stack.rbegin(); it != stack.rend(); ++it) {
        for (RetailFxRef at = character; at; at = host.parent(at))
            if (at == (*it)->character) return *it;
    }
    return getCurrentState();
}

void RetailMenuFX::onEvent(RetailFxEvent& event) // 0x3f02a9
{
    if (stack.empty()) return;
    getStateHandler(event.character)->onEvent(event);
}

// OG-481: MenuFX::OnFSCommand 0x3eca89: with +0xe4 > 0, the top state (+0xe0[+0xe4 - 1]) vt+0x28 OnFSCommand.
void RetailMenuFX::onFSCommand(const char* command, const char* arguments)
{
    if (stack.empty()) return;
    stack.back()->onFSCommand(command, arguments);
}

bool RetailMenuFX::canHandleEvent(RetailFxEvent& event) // 0x3f0275
{
    if (stack.empty()) return true;
    return getStateHandler(event.character)->canHandleEvent(event);
}

// RenderFX::GotoFrame(character*, int, bool) 0x3ec2dd: a sprite goes to the frame (vt+0x13c) and
// stops unless play (vt+0x88 with !play).
void RetailMenuFX::gotoFrame(RetailFxRef character, int32_t frame, bool play)
{
    if (!character || !fx.isSprite(character)) return;
    fx.gotoFrame(character, frame);
    fx.setPlayState(character, play ? 0 : 1);
}

// RenderFX::SetVisible(const char*, bool) 0x3ee2ad: Find, then vt+0x144 when found.
void RetailMenuFX::setVisible(const char* path, bool visible)
{
    if (const auto found = host.find(path)) host.setVisible(found, visible);
}

// OG-395: RenderFX::GotoFrame(const char*, const char*, bool) 0x3ee1c1: Find, then GotoFrame(character, label, play)
// 0x3ec219 (which ignores a NULL character).
bool RetailMenuFX::gotoFrame(const char* path, const char* label, bool play)
{
    return renderFX.gotoFrame(host.find(path), label, play);
}

// OG-395: RenderFX::GotoFrame(const char*, int, bool) 0x3ee1a1: Find, then GotoFrame(character, frame, play) 0x3ec2dd
// when found.
void RetailMenuFX::gotoFrame(const char* path, int32_t frame, bool play)
{
    if (const auto found = host.find(path)) gotoFrame(found, frame, play);
}

// OG-395: RenderFX::SetEnabled(const char*, bool) 0x3ee275: Find, then SetEnabled(character, enabled) 0x3ec271.
void RetailMenuFX::setEnabled(const char* path, bool enabled)
{
    renderFX.setEnabled(host.find(path), enabled);
}

// OG-395: RenderFX::SetFocus(const char*, int) 0x3ef4f5: Find, then SetFocus(character, index) 0x3ef201 (a missing path
// clears the focus).
void RetailMenuFX::setFocus(const char* path, int32_t index)
{
    renderFX.setFocus(host.find(path), index);
}

// RenderFX::Event::GetCharacterPath 0x2e76e9: the non-empty names from the root down, joined by '.'.
std::string RetailMenuFX::characterPath(RetailFxRef character)
{
    std::vector<std::string> names;
    for (RetailFxRef at = character; at; at = host.parent(at)) {
        auto name = fx.name(at);
        if (!name.empty()) names.push_back(std::move(name));
    }
    std::string path;
    for (auto it = names.rbegin(); it != names.rend(); ++it) {
        if (!path.empty()) path += '.';
        path += *it;
    }
    return path;
}

// ---------------------------------------------------------------- MenuManager callees

int32_t retailMenuStateDepth(const RetailMenuFX& menu, const char* name)
{
    const auto* state = menu.getState(name);
    if (!state)
        throw RetailMenuError(std::string("MenuManager::getState(\"") + name +
                              "\") 0x2e4229: MenuFX::GetState 0x3ecd89 found no registered state, and "
                              "MenuState::GetDepth 0x2e7351 reads +0x64 of NULL.");
    return state->getDepth();
}

void retailMenuArrowsSetPageCount(RetailMenuFX& menu, RetailMenuWidget& arrows, int32_t count, int32_t page, bool force)
{
    const bool changed = arrows.word(0x14) != count;
    arrows.setWord(0x14, count);
    if (changed || force) arrows.setWord(0x18, (page < 0 || count <= page || force) ? 0 : page);
    if (arrows.listener && (force || changed)) arrows.listener->notify(&arrows, 2);
    if (!arrows.character)
        throw RetailMenuError("Widgets::Arrows::SetPageCount 0x2ebe9d: the widgetArrows character is NULL "
                              "(the original calls its vt+0x144).");
    menu.host.setVisible(arrows.character, arrows.word(0x14) > 1);
}

void retailMenuRefreshOptionSettings(RetailMenuFX& menu)
{
    auto* arrows = menu.widgetCount() > 0x12 ? menu.widget(0x12) : nullptr;
    const bool loaded = menu.host.gameLoaded();
    const int32_t count = loaded && menu.manager.cheatsUnlocked ? 7 : 1; // MenuManager::areCheatsUnlocked +0x19a
    if (!arrows)
        throw RetailMenuError("Menus::OptionGameSettings::Refresh 0x2e7989: MenuManager +0x1a8 has no widget 0x12 "
                              "(Widgets::Arrows::SetPageCount runs on NULL).");
    retailMenuArrowsSetPageCount(menu, *arrows, count, 0, true);
}

bool retailMenuTutorialCursorPressed(const RetailMenuWidget& tutorial)
{
    return tutorial.byte(0x20) != 0;
}

void retailMenuPreloadGlyphs(RetailMenuFX& menu, bool all)
{
    const char* language = menu.host.languageName(); // StringManager::LANGUAGES[Application +0x44 +0x4]
    if (all) menu.renderFX.clearFonts(); // 0x2e5fde: RenderFX::ClearFonts(NULL) 0x3eee95
    if (menu.manager.asianFont) return; // +0x198
    // Every edit text under the root movie (FindCharacters(root movie, NULL, 0), is(0x1e)) is emptied.
    for (const auto character : menu.fx.findCharacters(menu.fx.rootMovie(), nullptr, 0))
        if (menu.host.isEditText(character)) menu.manager.setMenuFXText(character, "", false, false);
    // s_GlypOptimizerData 0x47afcc {sheet +0, style +4, field +8}: sprintf("%s.%s.%s.glyph" 0x419004, sheet,
    // language, style) (0x2e5f80..0x2e5f8a: r2 = +0, r3 = the language, [sp] = +4), read whole into the named field.
    static const char* const glyphs[14][3] = {
        {"init", "default", "Texts.txtLoadingPerc"},
        {"menu", "button", "widgetMainMenu.btnMain0.text"},
        {"menu", "labelmedium", "widgetMission.txtMessage"},
        {"menu", "labelsmall", "widgetMission.txtLocationTitle"},
        {"menu", "labeltiny", "widgetMapLegend.group.txt0"},
        {"menu", "title", "widgetIGMenu.txtTitle.text"},
        {"global", "carname", "Texts.txtCarName"},
        {"global", "dialog", "Texts.txtCutsceneDialog"},
        {"global", "labelbig", "Texts.txtMissionCompleted"},
        {"global", "labelmedium", "Texts.txtFailureCause"},
        {"global", "labelsmall", "Texts.txtTimer"},
        {"global", "labeltiny", "Texts.txtCopyright"},
        {"global", "tutorialcontent", "widgetTutorial.group.btnScroll.txtContent"},
        {"global", "tutorialtitle", "widgetTutorial.group.txtTitle"},
    };
    for (const auto& entry : glyphs) {
        const std::string file = std::string(entry[0]) + "." + language + "." + entry[1] + ".glyph";
        const auto bytes = menu.host.resource(file.c_str());
        if (!bytes)
            throw RetailMenuError("MenuManager::preloadGlyphs 0x2e5e4d: fopen(\"" + file +
                                  "\") failed and the original reads the NULL FILE (fseek 0x2e5f3c).");
        if (bytes->size() > 1024)
            throw RetailMenuError("MenuManager::preloadGlyphs 0x2e5e4d: \"" + file + "\" has " +
                                  std::to_string(bytes->size()) + " bytes and the original's buffer is char[1025].");
        const std::string text(bytes->begin(), bytes->end());
        // MenuManager::setMenuFXText(const char*, ...) 0x2e462d: RenderFX::Find, then the character form.
        menu.manager.setMenuFXText(menu.host.find(entry[2]), text.c_str(), false, false);
    }
    menu.renderFX.preloadGlyphs(); // 0x2e5fb0: RenderFX::PreloadGlyphs() 0x3edc7d
    // 0x2e5fb4..0x2e5fd8: setText(slot, -1, NULL) 0x2e564d of the 17 slots.
    for (int32_t slot = 0; slot < retailMenuTextSlots; ++slot) menu.manager.setText(slot, -1, nullptr);
}

// ---------------------------------------------------------------- OG-285b: the GS* menu callees

// OG-398: MenuManager::updateLocalization 0x2e56b1: for the 32 widget slots (NULL past +0x1a8, which MenuWidget::IsVisible
// 0x2ebe35 reads through), each visible one's vt+0x18; then for the 17 text slots, the previous +0xc8 id is reread
// through setText(slot, -1, NULL) and setText(slot, id, NULL) 0x2e564d.
void retailMenuUpdateLocalization(RetailMenuFX& menu)
{
    for (int32_t i = 0; i < 32; ++i) {
        auto* w = menu.widget(i);
        if (!w)
            throw RetailMenuError("MenuManager::updateLocalization 0x2e56b1: widget " + std::to_string(i) +
                                  " is outside MenuManager +0x1a4 / +0x1a8 (MenuWidget::IsVisible 0x2ebe35 reads NULL).");
        if (w->isVisible()) w->updateLocalization();
    }
    for (int32_t slot = 0; slot < retailMenuTextSlots; ++slot) {
        const int32_t id = menu.manager.textIds[static_cast<size_t>(slot)];
        menu.manager.setText(slot, -1, nullptr);
        menu.manager.setText(slot, id, nullptr);
    }
}

RetailMenuState* retailMenuGetState(const RetailMenuFX& menu, const char* name)
{
    return menu.getState(name); // 0x2e4229: MenuFX::GetState(+0xbc, name)
}

bool retailMenuIsCurrentState(const RetailMenuFX& menu, const char* name)
{
    return menu.getState(name) == menu.getCurrentState(); // 0x2e4239: cmp r6, r0
}

void retailMenuTopSetVisible(RetailMenuFX& menu, bool visible)
{
    if (menu.depth() <= 0) return; // 0x2e4674: MenuManager::getDepth, ble
    auto* current = menu.getCurrentState();
    if (!current)
        throw RetailMenuError("MenuManager::topSetVisible 0x2e4669: MenuFX::GetCurrentState 0x3ecaa9 is NULL "
                              "with a non-empty stack (the original reads its +0x48).");
    if (!current->character)
        throw RetailMenuError("MenuManager::topSetVisible 0x2e4669: the current state \"" + current->name +
                              "\" has no +0x48 character (the original calls its vt+0x144).");
    menu.host.setVisible(current->character, visible); // vt+0x144
}

void retailMenuShowTexts(RetailMenuFX& menu) { menu.setVisible("Texts", true); }  // 0x2e4161
void retailMenuHideTexts(RetailMenuFX& menu) { menu.setVisible("Texts", false); } // 0x2e4185

namespace {
// MenuManager +0xbc (ldr r0, [this, #0xbc]) of showTexts / hideTexts: an unbound
// RetailMenuHost::menuFXStack rethrows its error, same type, naming the original callee.
RetailMenuFX& textsMenuFX(const RetailMenuManager& manager, const char* symbol)
{
    try {
        return manager.renderFx().menuFXStack();
    } catch (const RetailMenuError& error) {
        throw RetailMenuError(std::string(symbol) + " (MenuManager +0xbc): " + error.what());
    } catch (const std::logic_error& error) {
        throw std::logic_error(std::string(symbol) + " (MenuManager +0xbc): " + error.what());
    }
}
} // namespace

void retailMenuShowTexts(const RetailMenuManager& manager)
{
    retailMenuShowTexts(textsMenuFX(manager, "MenuManager::showTexts 0x2e4161"));
}
void retailMenuHideTexts(const RetailMenuManager& manager)
{
    retailMenuHideTexts(textsMenuFX(manager, "MenuManager::hideTexts 0x2e4185"));
}

// Menus::Confirm::GetWidget 0x2e7439 / Menus::ConfirmPayment::GetWidget 0x2e7415: menuWidgetAt (above).
void retailMenuDialogSetMessage(RetailMenuFX& menu, RetailMenuState* dialog, int32_t message)
{
    if (!dialog)
        throw RetailMenuError("Menus::Dialog::SetMessage 0x2e75dd on a NULL state (MenuManager::getState found no "
                              "registered state; the original calls its vt+0x3c).");
    const std::string cls = dialog->kind.className;
    RetailMenuWidget* widget = nullptr;
    const char* getter = nullptr;
    if (cls == "Menus::Confirm") {
        getter = "Menus::Confirm::GetWidget 0x2e7439";
        widget = menuWidgetAt(menu, 0x15);
    } else if (cls == "Menus::CarRepair" || cls == "Menus::CopBribe" || cls == "Menus::ConfirmPayment") {
        getter = "Menus::ConfirmPayment::GetWidget 0x2e7415";
        widget = menuWidgetAt(menu, 0x1c);
    } else {
        throw RetailMenuError("Menus::Dialog::SetMessage 0x2e75dd on " + cls +
                              ": its vtable has no Menus::Dialog GetWidget at vt+0x3c.");
    }
    if (!widget)
        throw RetailMenuError(std::string("Menus::Dialog::SetMessage 0x2e75dd: ") + getter +
                              " is NULL and Widgets::Dialog::SetMessage 0x2ebe85 writes its +0x14.");
    widget->setWord(0x14, message); // Widgets::Dialog::SetMessage 0x2ebe85: str r1, [r0, #0x14]
}

void retailMenuConfirmPaymentSetPrice(RetailMenuFX& menu, int32_t price)
{
    auto* widget = menuWidgetAt(menu, 0x1c);
    if (!widget)
        throw RetailMenuError("Menus::ConfirmPayment::SetPrice 0x2e8529: MenuManager +0x1a8 has no widget 0x1c and "
                              "Widgets::ConfirmPayment::SetPrice 0x2ebe81 writes +0x1c of NULL.");
    widget->setWord(0x1c, price); // Widgets::ConfirmPayment::SetPrice 0x2ebe81: str r1, [r0, #0x1c]
}

RetailMenuAchievement retailMenuAchievement(const RetailAchievementState& state, int32_t id)
{
    if (id < 0 || static_cast<size_t>(id) >= state.achievementCount())
        throw RetailMenuError("AchievementManager::getAchievementFromID(" + std::to_string(id) +
                              ") 0x344d91: outside the " + std::to_string(state.achievementCount()) +
                              "-entry catalogue.");
    const RetailAchievement& entry = state.achievement(static_cast<size_t>(id));
    return {entry.category, entry.textId1, entry.textId2, state.completed(static_cast<size_t>(id))};
}

int32_t retailMenuStatCount(const RetailAchievementState& state)
{
    const auto count = state.statCount();
    if (count > 0x7fffffffu) throw std::length_error("AchievementManager::s_statCount exceeds an int.");
    return static_cast<int32_t>(count);
}

RetailMenuStat retailMenuStat(const RetailAchievementState& state, int32_t id)
{
    if (id < 0 || static_cast<size_t>(id) >= state.statCount())
        throw RetailMenuError("AchievementManager::getStatFromID(" + std::to_string(id) + ") 0x344dc9: outside the " +
                              std::to_string(state.statCount()) + "-entry catalogue.");
    const RetailAchievementStat& entry = state.statInfo(static_cast<size_t>(id));
    return {entry.type, entry.format, entry.textId, state.stat(static_cast<size_t>(id))};
}

bool retailMenuConfirmConfirmed(const RetailMenuState* confirm)
{
    if (!confirm)
        throw RetailMenuError("Menus::Confirm::Confirmed 0x2e7385 on a NULL state (the original reads +0x6c of it).");
    return confirm->byte(0x6c) != 0; // ldrb r0, [r0, #0x6c]
}
