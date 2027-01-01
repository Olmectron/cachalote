// What this version doesn't have: Wii U games, places on the network, pictures of covers from the internet, and Toronja Link.
#include "../src/gx/paint.h"
#include "../src/icon/cover.h"
#include "../src/icon/package.h"
#include "../src/input/link.h"
#include "../src/places/places.h"
#include "../switch/cafe.h"
#include "../switch/heap.h"
#include "../switch/places.h"

Painter *new_dk_painter(u32, void *, const std::function<void()> &, const std::function<void()> &) { return nullptr; }  // (it draws with OpenGL)
u64 icon::id_of(const std::string &) { return 0; }
heap::Seen heap::seen;
u64 heap::look() { return 0; }
std::unique_ptr<icon::Net> icon::new_net() { return nullptr; }
std::string cafe_next(const std::string &, const std::string &, const std::string &) { return "The Wii U's games aren't for this version."; }
Link *new_link(bool) { return nullptr; }
namespace places {
const char *const k_kinds[KINDS] = {}, *const k_about[KINDS] = {}, *const k_schemes[KINDS] = {};
Patience g_patience;
std::string good_name(const std::string &name, const std::vector<Where> &) { return name; }
bool parse(const std::string &, Where &) { return false; }
std::unique_ptr<Place> make(const Where &) { return nullptr; }
std::vector<Where> book() { return {}; }
bool keep(const std::vector<Where> &) { return false; }
Got look(const std::string &, std::vector<Entry> &, std::string &) { return NOT_THERE; }
void devices(const std::string &) {}
bool drive(std::string &, std::string &) { return false; }
bool news(std::string &) { return false; }
void let_go() {}
}  // namespace places
