#define MOUSEFIX_TEST
#include "mousefix.cpp"
#include <cstdio>
using namespace pp::mousefix;
static int fails = 0;
static void expect(const char* name, POINT got, long x, long y) { const bool ok = got.x == x && got.y == y; if (!ok) ++fails; std::printf("%s %s: got %ld,%ld want %ld,%ld\n", ok ? "PASS" : "FAIL", name, got.x, got.y, x, y); }
int main() {
    testSetApp(1720, 720);
    RECT mon{0, 0, 3440, 1440};
    expect("3440x1440 centre", testMap(mon, POINT{1720, 720}), 860, 360);
    expect("3440x1440 top-left", testMap(mon, POINT{0, 0}), 0, 0);
    expect("3440x1440 bottom-right", testMap(mon, POINT{3439, 1439}), 1719, 719);
    expect("3440x1440 OPTIONS-ish (2x)", testMap(mon, POINT{1720, 922}), 860, 461);
    expect("3440x1440 beyond right clamps", testMap(mon, POINT{4000, 10}), 1719, 5);
    RECT m1080{0, 0, 1920, 1080};            // letterboxed 16:9: image 1920x803 at y=138
    RECT img = testImage(m1080);
    std::printf("1920x1080 image %ld,%ld %ldx%ld\n", img.left, img.top, img.right - img.left, img.bottom - img.top);
    expect("1920x1080 centre", testMap(m1080, POINT{960, 540}), 860, 360);
    expect("1920x1080 in top bar clamps y", testMap(m1080, POINT{960, 10}), 860, 0);
    RECT m2{3440, 0, 3440 + 2560, 1440};      // second monitor at x=3440
    expect("secondary monitor centre", testMap(m2, POINT{3440 + 1280, 720}), 860, 360);
    RECT win{860, 360, 860 + 1720, 360 + 720};   // windowed fallback, 1x
    expect("windowed 1x centre", testMap(win, POINT{860 + 400, 360 + 300}), 400, 300);
    RECT c{0, 0, 3450, 1460};                    // 16:21:10 geometry: covers monitor => handled as monitor output; unit check of the layout only
    img = testImage(c);
    std::printf("3450x1460 image %ld,%ld %ldx%ld\n", img.left, img.top, img.right - img.left, img.bottom - img.top);
    std::printf("%s\n", fails ? "FAILED" : "ALL PASS");
    return fails;
}
