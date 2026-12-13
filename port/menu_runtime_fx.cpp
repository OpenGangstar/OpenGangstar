#include "menu_runtime_fx.h"
#include "retail_libgcc.h"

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
        {"Widgets::Shop", "widgetShop", 0x4c,
         {{0x14, "Widgets::Shop::OnEvent", 0x2ed17d}, {0x18, "Widgets::Shop::UpdateLocalization", 0x2ed6bd}}},
        // OG-478: Widgets::MapLegend::Show 0x2ecf0d, OnEvent 0x2ed299 and UpdateLocalization 0x2edb61 are ported.
        {"Widgets::MapLegend", "widgetMapLegend", 0x38, {}},
        {"Widgets::Corruption", "widgetCorruption", 0x18,
         {{0x14, "Widgets::Corruption::OnEvent", 0x2ed139},
          {0x18, "Widgets::Corruption::UpdateLocalization", 0x2ef0b1}}},
        {"Widgets::Mission", "widgetMission", 0x18,
         {{0x14, "Widgets::Mission::OnEvent", 0x2ed215}, {0x18, "Widgets::Mission::UpdateLocalization", 0x2ed8ad}}},
        // OG-395: Widgets::Volumes::Show 0x2f01c5, Hide 0x2ecd99 and UpdateLocalization 0x2ef415 are ported.
        {"Widgets::Volumes", "widgetVolumes", 0x18, {}},
        {"Widgets::Controls", "widgetControls", 0x1c,
         {{0x14, "Widgets::Controls::OnEvent", 0x2efda5},
          {0x18, "Widgets::Controls::UpdateLocalization", 0x2ee6ed}}},
        // OG-398: Widgets::Language::Show 0x2ed6a1, OnEvent 0x2efc31 and UpdateLocalization 0x2ed615 are ported.
        {"Widgets::Language", "widgetLanguage", 0x18, {}},
        {"Widgets::Achievement", "widgetAchievement", 0x18,
         {{0x18, "Widgets::Achievement::UpdateLocalization", 0x2ede5d}}},
        {"Widgets::Achievements", "widgetAchievements", 0x90,
         {{0x4, "Widgets::Achievements::Show", 0x2ece59}, {0xc, "Widgets::Achievements::Enable", 0x2ed10d},
          {0x10, "Widgets::Achievements::Disable", 0x2ef01d}, {0x14, "Widgets::Achievements::OnEvent", 0x2eeda1},
          {0x18, "Widgets::Achievements::UpdateLocalization", 0x2ee489}}},
        {"Widgets::Statistics", "widgetStatistics", 0x164,
         {{0x4, "Widgets::Statistics::Show", 0x2ee409}, {0xc, "Widgets::Statistics::Enable", 0x2ed0f1},
          {0x10, "Widgets::Statistics::Disable", 0x2eeff9}, {0x14, "Widgets::Statistics::OnEvent", 0x2eec15},
          {0x18, "Widgets::Statistics::UpdateLocalization", 0x2ee2c1}}},
        {"Widgets::Help", "widgetHelp", 0x18, {{0x18, "Widgets::Help::UpdateLocalization", 0x2ed541}}},
        {"Widgets::About", "widgetAbout", 0x58,
         {{0x4, "Widgets::About::Show", 0x2ece95}, {0xc, "Widgets::About::Enable", 0x2ed11d},
          {0x10, "Widgets::About::Disable", 0x2ef041}, {0x14, "Widgets::About::OnEvent", 0x2ee811},
          {0x18, "Widgets::About::UpdateLocalization", 0x2ed459}}},
        {"Widgets::Title", "widgetTitle", 0x18, {{0x18, "Widgets::Title::UpdateLocalization", 0x2ec0dd}}},
        {"Widgets::Money", "widgetMoney", 0x14, {{0x18, "Widgets::Money::UpdateLocalization", 0x2edaf1}}},
        {"Widgets::ContentBox", "widgetContentBox", 0x14, {}},
        {"Widgets::Arrows", "widgetArrows", 0x1c,
         {{0x14, "Widgets::Arrows::OnEvent", 0x2f0249}, {0x18, "Widgets::Arrows::UpdateLocalization", 0x2ecc15}}},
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
        {"Widgets::GameSetting", "widgetGameSetting", 0x1c,
         {{0x14, "Widgets::GameSetting::OnEvent", 0x2efafd},
          {0x18, "Widgets::GameSetting::UpdateLocalization", 0x2ed575}}},
        {"Widgets::BlackBox", "widgetBlackBox", 0x18, {}},
        {"Widgets::ConfirmPayment", "widgetConfirm", 0x20, {}},
        {"MenuWidget", "widgetRetroEffect", 0x14, {}},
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
    const O infosUpdate{0x1c, "Menus::Infos::Update", 0x2eab21};
    const O infosNotify{0x34, "Menus::Infos::Notify", 0x2ea7f5};
    static const std::vector<RetailMenuState::Kind> kinds{
        // OG-398: Menus::MainMenu::GotFocus 0x2e87f5, LostFocus 0x2e9285, Update 0x2ea699 and Notify 0x2ea479 are
        // ported in RetailMenuState.
        {"Menus::MainMenu", "MainMenu", 0x6c, {0, 0x14}, {}},
        // OG-398: Menus::Map::Notify 0x2e78ad is ported in RetailMenuState. OG-478: so are Menus::Map::GotFocus
        // 0x2e90cd, LostFocus 0x2e92f5 and Update 0x2ebb31.
        {"Menus::Map", "Map", 0x70, {0x1b, 1, 2, 4}, {}},
        {"Menus::ServiceMissions", "ServiceMissions", 0x68, {0x1b, 1, 0x11, 0x13, 6, 0x12, 0xf},
         {{0x14, "Menus::ServiceMissions::GotFocus", 0x2e8fe9}, {0x18, "Menus::ServiceMissions::LostFocus", 0x2e92c9},
          {0x34, "Menus::ServiceMissions::Notify", 0x2eb9dd}}},
        {"Menus::ServiceWeaponShop", "ServiceWeaponShop", 0x74, {0x1b, 1, 0x11, 0x13, 0x11, 0x10, 3, 0x12},
         {{0x14, "Menus::ServiceWeaponShop::GotFocus", 0x2e8f0d}, {0x18, "Menus::ServiceWeaponShop::LostFocus", 0x2e9461},
          {0x1c, "Menus::ServiceWeaponShop::Update", 0x2eb45d}, {0x34, "Menus::ServiceWeaponShop::Notify", 0x2eb921}}},
        {"Menus::ServiceCarRental", "ServiceCarRental", 0x70, {0x1b, 1, 0x11, 0x13, 0x10, 3, 0x12},
         {{0x14, "Menus::ServiceCarRental::GotFocus", 0x2e8e31}, {0x18, "Menus::ServiceCarRental::LostFocus", 0x2e9435},
          {0x1c, "Menus::ServiceCarRental::Update", 0x2eb12d}, {0x34, "Menus::ServiceCarRental::Notify", 0x2eb761}}},
        {"Menus::ServiceCorruption", "ServiceCorruption", 0x68, {0x1b, 1, 0x11, 0x13, 0x10, 5},
         {{0x14, "Menus::ServiceCorruption::GotFocus", 0x2e8dc9},
          {0x18, "Menus::ServiceCorruption::LostFocus", 0x2e9409},
          {0x34, "Menus::ServiceCorruption::Notify", 0x2eb6a9}}},
        {"Menus::OptionVolumes", "OptionVolumes", 0x6c, {0x1b, 1, 0x11, 0x13, 7}, {}},
        {"Menus::OptionControls", "OptionControls", 0x68, {0x1b, 1, 0x11, 0x13, 8},
         {{0x14, "Menus::OptionControls::GotFocus", 0x2e8c65}}},
        // OG-398: Menus::OptionLanguage::GotFocus 0x2e8c15 is ported in RetailMenuState.
        {"Menus::OptionLanguage", "OptionLanguage", 0x68, {0x1b, 1, 0x11, 0x13, 9}, {}},
        {"Menus::OptionGameSettings", "OptionGameSettings", 0xa0, {0x1b, 1, 0x11, 0x13, 0x12, 0x1a},
         {{0x14, "Menus::OptionGameSettings::GotFocus", 0x2e8b75},
          {0x18, "Menus::OptionGameSettings::LostFocus", 0x2e93ad},
          {0x34, "Menus::OptionGameSettings::Notify", 0x2eac65}}},
        {"Menus::InfoHelp", "InfoHelp", 0x6c, {0x1b, 1, 0x11, 0x13, 0x12, 0xf, 0xd},
         {{0x14, "Menus::InfoHelp::GotFocus", 0x2e8a55}, {0x18, "Menus::InfoHelp::LostFocus", 0x2e9381}, infosUpdate,
          {0x34, "Menus::InfoHelp::Notify", 0x2eaa05}}},
        {"Menus::InfoAbout", "InfoAbout", 0x6c, {0x1b, 1, 0x11, 0x13, 0xe},
         {{0x14, "Menus::InfoAbout::GotFocus", 0x2e8a25}, infosUpdate,
          {0x28, "Menus::InfoAbout::OnFSCommand", 0x2e7a75}, infosNotify}},
        {"Menus::InfoAchievements", "InfoAchievements", 0x6c, {0x1b, 1, 0x11, 0x13, 0xb, 0x12, 0xf},
         {{0x14, "Menus::InfoAchievements::GotFocus", 0x2e89c1}, {0x18, "Menus::InfoAchievements::LostFocus", 0x2e9335},
          infosUpdate, {0x28, "Menus::InfoAchievements::OnFSCommand", 0x2e7a25},
          {0x34, "Menus::InfoAchievements::Notify", 0x2ea925}}},
        {"Menus::InfoStatistics", "InfoStatistics", 0x6c, {0x1b, 1, 0x11, 0x13, 0xc},
         {{0x14, "Menus::InfoStatistics::GotFocus", 0x2e8991}, infosUpdate,
          {0x28, "Menus::InfoStatistics::OnFSCommand", 0x2e79d5}, infosNotify}},
        {"Menus::Confirm", "Confirm", 0x70, {0x15}, {}, true},
        {"Menus::Achievement", "Achievement", 0x6c, {0xa},
         {{0xc, "Menus::Achievement::Show", 0x2ea2e5}, {0x14, "Menus::Achievement::GotFocus", 0x2e91fd},
          {0x18, "Menus::Achievement::LostFocus", 0x2e948d}, {0x1c, "Menus::Achievement::Update", 0x2e7659}}},
        {"Menus::BlockingTutorial", "BlockingTutorial", 0x68, {0x17}, {}},
        // OG-342: Menus::Tutorial::Show 0x2ea435 (also BlockingTutorial's vt+0xc), GotFocus 0x2e9255,
        // LostFocus 0x2e94e5 and Notify 0x2ea33d are ported in RetailMenuState.
        {"Menus::Tutorial", "Tutorial", 0x68, {0x17}, {}},
        {"Menus::InGameWeaponShop", "InGameWeaponShop", 0x74, {0x1b, 1, 0x11, 0x13, 0x11, 0x10, 3, 0x12},
         {{0x10, "Menus::InGameWeaponShop::Hide (StateMachine::popState 0x2d63f9)", 0x2e86dd},
          {0x14, "Menus::InGameWeaponShop::GotFocus", 0x2e8fb5},
          {0x18, "Menus::ServiceWeaponShop::LostFocus", 0x2e9461}, {0x1c, "Menus::ServiceWeaponShop::Update", 0x2eb45d},
          {0x34, "Menus::ServiceWeaponShop::Notify", 0x2eb921}}},
        {"Menus::InGameCarRental", "InGameCarRental", 0x70, {0x1b, 1, 0x11, 0x13, 0x10, 3, 0x12},
         {{0x10, "Menus::InGameCarRental::Hide (StateMachine::popState 0x2d63f9)", 0x2e86bd},
          {0x14, "Menus::InGameCarRental::GotFocus", 0x2e8ed9},
          {0x18, "Menus::ServiceCarRental::LostFocus", 0x2e9435}, {0x1c, "Menus::ServiceCarRental::Update", 0x2eb12d},
          {0x34, "Menus::ServiceCarRental::Notify", 0x2eb761}}},
        {"Menus::CarRepair", "CarRepair", 0x70, {0x15}, {}, true},
        {"Menus::CopBribe", "CopBribe", 0x70, {0x15}, {}, true},
        {"Menus::Splash", "Splash", 0x68, {0x19}, {}},
    };
    return kinds;
}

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

// ---------------------------------------------------------------- MenuState

RetailMenuState::RetailMenuState(RetailMenuFX& menu, const Kind& kind)
    : kind(kind), name(kind.name), widgets(kind.widgets), menu(menu), fields(kind.size, 0)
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
            // The six (first, page, last) help entries at 0x41a654: sum of last - page.
            const int32_t entries[6][3] = {{0x1061, 0x1062, 0x1063}, {0x1064, 0x1065, 0x1068},
                                           {0x1069, 0x106a, 0x106d}, {0x106e, 0x106f, 0x1070},
                                           {0x1071, 0x1072, 0x1074}, {0x107b, 0x107c, 0x107d}};
            int32_t pages = 0;
            for (const auto& entry : entries) pages += entry[2] - entry[1];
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
    if (std::strcmp(kind.className, "Menus::MainMenu") == 0) mainMenuUpdate(); // OG-398: 0x2ea699
    else if (std::strcmp(kind.className, "Menus::Map") == 0) mapUpdate();      // OG-478: 0x2ebb31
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

void RetailMenuState::onFSCommand(const char*, const char*) // MenuFX::State::OnFSCommand 0x2e733d: nothing
{
    if (overridden(0x28)) unported(0x28);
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
    // +0x1a4 resized to 32 (NULL slots), then each slot's constructor in setup's order.
    const auto& kinds = retailMenuWidgetKinds();
    widgets.clear();
    widgets.resize(kinds.size());
    for (const auto slot : retailMenuWidgetSetupOrder())
        widgets[static_cast<size_t>(slot)] = std::make_unique<RetailMenuWidget>(*this, kinds[static_cast<size_t>(slot)]);
    for (const auto& kind : retailMenuStateKinds())
        registerState(std::make_unique<RetailMenuState>(*this, kind), "dummy");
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
    if (all)
        throw RetailMenuError("MenuManager::preloadGlyphs 0x2e5e4d: RenderFX::ClearFonts 0x3eee95 "
                              "(gameswf::glyph_provider::clear 0x3b2ddd, bitmap_glyph_provider::clear 0x3a650d) "
                              "has no native owner.");
    if (menu.manager.asianFont) return; // +0x198
    // Every edit text under the root movie (FindCharacters(root movie, NULL, 0), is(0x1e)) is emptied.
    for (const auto character : menu.fx.findCharacters(menu.fx.rootMovie(), nullptr, 0))
        if (menu.host.isEditText(character)) menu.manager.setMenuFXText(character, "", false, false);
    // s_GlypOptimizerData 0x47afcc: "%s.%s.%s.glyph" read whole into the named field.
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
        const std::string file = std::string(entry[0]) + "." + entry[1] + "." + language + ".glyph";
        const auto bytes = menu.host.resource(file.c_str());
        if (!bytes)
            throw RetailMenuError("MenuManager::preloadGlyphs 0x2e5e4d: fopen(\"" + file +
                                  "\") failed and the original reads the NULL FILE (fseek 0x2e5f3c).");
        const std::string text(bytes->begin(), bytes->end());
        // MenuManager::setMenuFXText(const char*, ...) 0x2e462d: RenderFX::Find, then the character form.
        menu.manager.setMenuFXText(menu.host.find(entry[2]), text.c_str(), false, false);
    }
    throw RetailMenuError("MenuManager::preloadGlyphs 0x2e5e4d: RenderFX::PreloadGlyphs() 0x3edc7d "
                          "(gameswf::glyph_texture_cache::get_glyph_region 0x3b3491) has no native owner.");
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

bool retailMenuConfirmConfirmed(const RetailMenuState* confirm)
{
    if (!confirm)
        throw RetailMenuError("Menus::Confirm::Confirmed 0x2e7385 on a NULL state (the original reads +0x6c of it).");
    return confirm->byte(0x6c) != 0; // ldrb r0, [r0, #0x6c]
}
