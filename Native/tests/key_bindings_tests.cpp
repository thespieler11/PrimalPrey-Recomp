// v1.0.15 KEYS tab click-to-rebind unit tests.
#include "input/key_bindings.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

namespace {
int g_failures = 0;
void check(bool ok, const char* what) {
    if (!ok) {
        ++g_failures;
        std::cerr << "FAIL: " << what << "\n";
    } else {
        std::cout << "PASS: " << what << "\n";
    }
}
std::string readAll(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::ostringstream b;
    b << in.rdbuf();
    return b.str();
}
}

int main() {
    using namespace pp::keybind;

    KeyBindings b;
    check(b.isDefault(), "fresh bindings are the original defaults");
    check(b.get(KeyAction::MoveForward) == 'W', "default Move Forward is W");
    check(b.get(KeyAction::Fire) == kMouseLeft, "default Fire is Left Mouse");
    check(b.get(KeyAction::Scope) == kMouseRight, "default Scope is Right Mouse");
    check(b.get(KeyAction::Reload) == 'R', "default Reload is R");
    check(b.get(KeyAction::Claim) == 'Q', "default Claim is Q");
    check(b.get(KeyAction::Map) == 'M', "default Map is M");
    check(b.get(KeyAction::Crouch) == 0xA2, "default Crouch is Left Ctrl");
    check(b.get(KeyAction::Pause) == 0x1B, "default Pause is Esc");

    const int other = b.bind(KeyAction::Reload, 'Q');
    check(other == static_cast<int>(KeyAction::Claim), "binding Reload to Q reports Claim as the conflict");
    check(b.get(KeyAction::Reload) == 'Q', "Reload now Q");
    check(b.get(KeyAction::Claim) == 'R', "Claim receives Reload's previous key R (swap)");

    b.bind(KeyAction::Map, 'K');
    check(b.get(KeyAction::Map) == 'K', "Map rebound to K");
    check(b.get(KeyAction::Reload) == 'Q', "unrelated Reload unchanged");

    liveBindings() = b;
    int mouseOut = 0;
    check(translateKeyDown('K', mouseOut) == 'M' && mouseOut == 0, "K translates to default Map key M");
    check(translateKeyDown('M', mouseOut) == 0, "old Map key M is swallowed after rebind");
    check(translateKeyDown('Q', mouseOut) == 'R', "Q translates to default Reload key R");
    check(translateKeyDown('R', mouseOut) == 'Q', "R translates to default Claim key Q");
    check(translateKeyDown('W', mouseOut) == 'W', "unbound default W passes through");
    check(translateKeyDown('Z', mouseOut) == 'Z', "unrelated Z passes through");

    liveBindings().bind(KeyAction::Fire, 'F');
    mouseOut = 0;
    const int f = translateKeyDown('F', mouseOut);
    check(f == 0 && mouseOut == kMouseLeft, "F bound to Fire produces Left Mouse");

    liveBindings().bind(KeyAction::Reload, kMouseMiddle);
    int keyOut = 0;
    const int m = translateMouse(kMouseMiddle, keyOut);
    check(m == 0 && keyOut == 'R', "Middle Mouse bound to Reload produces R");
    liveBindings().resetDefaults();
    keyOut = 0;
    check(translateMouse(kMouseLeft, keyOut) == kMouseLeft, "Left Mouse still fires by default");

    KeyBindings s;
    s.bind(KeyAction::Reload, kMouseRight);
    check(s.get(KeyAction::Reload) == kMouseRight, "Reload bound to Right Mouse");
    check(s.get(KeyAction::Scope) == 'R', "Scope takes Reload's previous key R");

    liveBindings().resetDefaults();
    mouseOut = 0;
    check(translateKeyDown('W', mouseOut) == 'W', "default bindings translate W to W");
    check(translateKeyDown(0x1B, mouseOut) == 0x1B, "default bindings translate Esc to Esc");

    check(isLockedKey(0x1B), "Esc is locked (cancels rebind)");
    check(isLockedKey(0x76) && isLockedKey(0x77) && isLockedKey(0x78), "F7/F8/F9 are locked");
    check(!isLockedKey('K'), "K is not locked");

    liveBindings().bind(KeyAction::Crouch, 'V');
    check(!liveBindings().isDefault(), "changed bindings are not default");
    liveBindings().resetDefaults();
    check(liveBindings().isDefault(), "reset restores defaults");

    const auto dir = std::filesystem::temp_directory_path() / "pp_keybind_test_v115";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    const auto cfg = dir / "config.cfg";
    {
        std::ofstream out(cfg, std::ios::binary);
        out << "set last_hunter \"TEST 99999\"\r\nset inp_sensitivity 100\r\nbind x \"set weapon bait\" \"\"\r\n";
    }
    KeyBindings saved;
    saved.bind(KeyAction::Reload, 'K');
    saved.bind(KeyAction::Fire, 'G');
    check(saveToFile(cfg, saved), "save bindings to config.cfg");
    const std::string text = readAll(cfg);
    check(text.find("set last_hunter \"TEST 99999\"") != std::string::npos, "existing last_hunter preserved");
    check(text.find("set inp_sensitivity 100") != std::string::npos, "existing sensitivity preserved");
    check(text.find("bind x \"set weapon bait\"") != std::string::npos, "unmanaged bait bind preserved");
    check(text.find("bind k \"reload\" \"\"") != std::string::npos, "Reload saved as bind k reload");
    check(text.find("bind g \"use\" \"\"") != std::string::npos, "Fire saved as bind g use");
    KeyBindings loaded;
    check(loadFromFile(cfg, loaded), "load bindings from config.cfg");
    check(loaded == saved, "loaded bindings equal saved bindings");

    KeyBindings orig;
    applyConfigText("bind w \"forward\" \"\"\nbind s \"back\" \"\"\nbind a \"left\" \"\"\nbind d \"right\" \"\"\n"
                    "bind left \"tleft\" \"\"\nbind right \"tright\" \"\"\nbind mouse1 \"use\" \"Use Item\"\n"
                    "bind mouse2 \"use2\" \"scopenext\"\nbind lctrl \"crouch\" \"\"\nbind esc \"exit\" \"\"\n"
                    "bind r \"reload\" \"\"\nbind q \"claim\" \"\"\nbind e \"weapnext\" \"\"\n"
                    "bind m \"set weapon TSU\" \"\"\nbind c \"set weapon callbox\" \"\"\n"
                    "bind b \"usebinoculars\" \"\"\nbind t \"usethermal\" \"\"\nbind n \"usenightvision\" \"\"\n",
                    orig);
    KeyBindings defs;
    check(orig == defs, "original config.cfg binds parse to the defaults");

    KeyBindings missing;
    check(!loadFromFile(dir / "nope.cfg", missing) && missing.isDefault(), "missing config keeps defaults");

    check(saveToFile(cfg, saved), "second save");
    const std::string text2 = readAll(cfg);
    std::size_t count = 0, pos = 0;
    while ((pos = text2.find("\"reload\"", pos)) != std::string::npos) { ++count; pos += 8; }
    check(count == 1, "reload bind appears once after second save");

    check(hitTestKeysRow(70.0f, 190.0f) == 0, "top-left row is Move Forward");
    check(hitTestKeysRow(350.0f, 190.0f) == 10, "top-right row is Claim");
    check(hitTestKeysRow(350.0f, 186.0f + 9 * 22.0f + 5.0f) == kKeysResetRow, "bottom-right row is Reset Defaults");
    check(hitTestKeysRow(10.0f, 10.0f) == -1, "outside grid misses");
    check(actionIndexForRow(kKeysJumpRow) == -1 && actionIndexForRow(kKeysResetRow) == -1, "Jump and Reset are not bindable actions");

    std::filesystem::remove_all(dir);
    if (g_failures == 0) {
        std::cout << "All key binding tests passed\n";
        return 0;
    }
    std::cerr << g_failures << " key binding tests failed\n";
    return 1;
}
