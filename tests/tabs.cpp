// g++ -std=c++20 tests/tabs.cpp -o /tmp/test-tabs && /tmp/test-tabs
#include "../src/front/tabs.h"
#include <cassert>
#include <filesystem>
int main() {
    char home[] = "/tmp/cachalote-tabs-XXXXXX";
    assert(mkdtemp(home));
    Tabs t;
    assert(!t.enabled(Tabs::Favorites));
    t.toggle(Tabs::Favorites);
    t.step(-1);
    assert(t.current == Tabs::Favorites);
    std::swap(t.order[0],t.order[5]);
    assert(t.save(home));
    Tabs v;
    v.load(home);
    assert(v.current == 5 && v.order[0] == 5 && std::string(v.label(5)) == "Favorites");
    // VI14 stored a language override between the current tab and the order.
    FILE *old = fopen((std::string(home)+"/tabs.txt").c_str(),"w");
    assert(old);
    fputs("63 5 5 5 1 2 3 4 0",old);
    fclose(old);
    v = Tabs{};
    v.load(home);
    assert(v.current == 5 && v.order == t.order && std::string(v.label(0)) == "All");
    for (int id=0;id<6;id++) v.toggle(id);
    assert(v.mask == 32 && v.enabled(v.current));
    assert(favorite_file(home,"a/game.iso") != favorite_file(home,"b/game.iso"));
    std::filesystem::remove_all(home);
}
