// The packs of textures: the sum in their files' names, the names, PNG and DDS files read, and a pack looked at, read and given.
// g++ -std=gnu++20 -O1 -pthread tests/textures.cpp src/mods/textures.cpp src/gx/texture.cpp src/front/picture.cpp -o textures && ./textures
#include "../src/mods/textures.h"

#include <sys/stat.h>

#include <chrono>
#include <cstdio>
#include <cstring>

#include "../src/gx/render.h"

void log_line(const char *f, ...) { (void)f; }
void plat_slow_starts() {}
static int bad, done;
template <class A, class B> static void is(const char *what, A got, B want) { done++; if (!(got == (A)want)) bad++, printf("%s: %llx, not %llx\n", what, (unsigned long long)got, (unsigned long long)want); }
static u64 sum(const char *s) { return xxh64((const u8 *)s, strlen(s)); }
static void put(const std::string &path, const std::vector<u8> &d) { FILE *f = fopen(path.c_str(), "wb"); fwrite(d.data(), 1, d.size(), f), fclose(f); }
static std::vector<u8> dds(u32 w, u32 h, u32 levels, const char *code, u32 bytes) {
    std::vector<u8> f(128 + bytes);
    const auto le = [&](u32 at, u32 v) { memcpy(&f[at], &v, 4); };
    memcpy(&f[0], "DDS ", 4), le(4, 124), le(8, 0x20000), le(12, h), le(16, w), le(28, levels), le(76, 32), le(80, 4), memcpy(&f[84], code, 4);
    for (u32 k = 0; k < bytes; k++) f[128 + k] = k;
    return f;
}

int main() {
    is("nothing", sum(""), 0xEF46DB3751D8E999u), is("a letter", sum("a"), 0xD24EC4F1A98C6E5Bu), is("three", sum("abc"), 0x44BC2CF5AD770999u), is("more", sum("Nobody inspects the spammish repetition"), 0xFBCEA83C8A378BF1u);
    Textures::Name n;
    u32 mip = 9;
    is("a name", Textures::read_name("tex1_64x32_m_0123456789abcdef_fedcba9876543210_9_mip2.png", n, mip), true), is("its size", n.w == 64 && n.h == 32 && n.mips, true);
    is("its sums", n.hash == 0x0123456789abcdef && n.colors == 0xfedcba9876543210 && n.format == 9 && mip == 2, true), is("back", n.text() == "tex1_64x32_m_0123456789abcdef_fedcba9876543210_9", true);
    is("without colors", Textures::read_name("tex1_8x8_0123456789abcdef_14_arb.DDS", n, mip) && n.format == 14 && !n.colors && !mip && !n.mips, true), is("whatever colors", Textures::read_name("tex1_8x8_0123456789abcdef_$_8.png", n, mip) && n.any_colors && !n.any, true);
    for (const char *s : {"tex1_8x8.png", "tex1_8x8_123_4.png", "tex2_8x8_0123456789abcdef_14.png", "tex1_8x8_0123456789abcdef_14.txt", "tex1_x8_0123456789abcdef_14.png", "tex1_8x8_0123456789abcdef_.png", "tex1_"}) is(s, Textures::read_name(s, n, mip), false);
    // only the colors that are used count
    std::vector<u8> px(32), colors(32);
    for (u32 k = 0; k < 32; k++) px[k] = 0x35, colors[k] = k;
    const Textures::Name a = Textures::name_of(px.data(), 32, 8, 8, 8, false, colors.data());
    colors[0] = 99, colors[31] = 99, is("other colors", Textures::name_of(px.data(), 32, 8, 8, 8, false, colors.data()).colors, a.colors);
    colors[8] = 99, is("one of its own", Textures::name_of(px.data(), 32, 8, 8, 8, false, colors.data()).colors != a.colors, true);
    // files
    Textures::Image i;
    std::string why;
    is("DDS", Textures::read_image(dds(16, 8, 5, "DXT1", 64 + 16 + 8 + 8 + 8), i, why), true), is("its levels", i.at.size() == 5 && i.at[1] == 64 && i.at[2] == 80 && i.at[4] == 96 && i.kind == Textures::Image::BC1 && i.bytes.size() == 104, true);
    is("a short one", Textures::read_image(dds(16, 8, 5, "DXT5", 128 + 32), i, why) && i.at.size() == 2, true), is("half of one", Textures::read_image(dds(16, 8, 1, "DXT5", 100), i, why), false), is("another's", Textures::read_image(dds(16, 8, 1, "ATI2", 128), i, why), false);
    is("not one", Textures::read_image({1, 2, 3}, i, why), false);
    // a pack
    if (system("rm -rf textures-test && mkdir -p textures-test/Load/Textures/GAM/deep/er textures-test/Load/Textures/Any/gameids textures-test/Load/Textures/Other")) return 1;
    put("textures-test/Load/Textures/Any/gameids/GAME01.txt", {}), put("textures-test/Load/Textures/GAM/deep/er/" + a.text() + ".dds", dds(32, 32, 1, "DXT1", 512));
    is("folders", Textures::folders("textures-test", "GAME01").size(), 2u);
    std::vector<u8> raw(8 * 8 * 4);
    for (u32 k = 0; k < raw.size(); k++) raw[k] = k * 7;
    const Textures::Name b = Textures::name_of(raw.data(), 256, 8, 8, 6, true, nullptr);
    {
        Textures keep("textures-test", "GAME01", false, true);
        keep.keep(b, raw.data(), 256, nullptr, 0), keep.keep(b, raw.data(), 256, nullptr, 0);
        colors[8] = 8, keep.keep(a, px.data(), 32, colors.data(), 2);
        for (u32 k = 0; k < 200 && keep.kept < 2; k++) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        is("kept", keep.kept.load(), 2u);
    }
    if (system(("mv textures-test/Dump/Textures/GAME01/" + b.text() + ".png textures-test/Load/Textures/Any/").c_str())) return 1;
    Textures t("textures-test", "GAME01", true, false);
    const auto wait = [&](Textures::Asked &who) { Textures::Got g; for (u32 k = 0; k < 300 && !t.next(who, g); k++) std::this_thread::sleep_for(std::chrono::milliseconds(10)); return g; };
    Textures::Asked who{};
    is("not at once", t.get(b, {5, 77}, 4) == nullptr, true);
    Textures::Got g = wait(who);
    is("it comes", g && who.id == 5 && who.hash == 77 && g->w == 8 && g->at.size() == 4 && t.files == 2, true);
    std::vector<u8> same(256);
    decode_texture(same.data(), raw.data(), 8, 8, 6, nullptr, 0);
    is("as it was", g && !memcmp(same.data(), g->bytes.data(), 256), true), is("again, at once", t.get(b, {6, 78}, 4) == g, true);
    Textures::Name c = a;
    is("the other", t.get(c, {7, 1}, 1) == nullptr && (g = wait(who)) && g->w == 32 && g->kind == Textures::Image::BC1, true);
    c.hash++, is("none", t.get(c, {8, 1}, 1) == nullptr && !t.next(who, g), true);
    printf("%d of %d right\n", done - bad, done);
    return bad != 0;
}
