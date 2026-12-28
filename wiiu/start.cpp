// A game's folders are opened, and its program read into the memory there is.
#include "cafe.h"
#include "xml.h"
#include "zar.h"
#include "../src/input/language.h"

extern Tree *g_tree;
extern u32 g_region, g_language;
u32 languages() { return language::offered(language::WII_U, g_region == 1 ? 'J' : g_region == 2 ? 'E' : 'P'); }  // those the console could be put in where the game is from
u32 program_calls_end();

// All its code is made ours before it begins, or it would stop for each part the first time it's met
static bool translate_all() {
#ifdef __aarch64__
    const u64 t0 = now();
    const u32 lo = CODE_BASE, hi = program_calls_end();  // (with its calls of the system's, after it)
    std::vector<u32> entries{g_cafe.entry};
    if (g_cafe.before) entries.push_back(g_cafe.before);
    for (u32 p = DATA_BASE; p < g_cafe.data_end; p += 4) if (const u32 v = *at<b32>(p); v - lo < hi - lo && !(v & 3)) entries.push_back(v);
    if (!translate(g_cafe.code, g_mem, lo, hi, entries)) return false;
    LOG("[code] translated in %.2f s: %u bytes, %u of %u instructions left to C++, %zu places to jump to\n", (double)(now() - t0) / TICKS, g_cafe.code.size, g_cafe.code.rare_words, g_cafe.code.guest_words, entries.size());
#endif
    return true;
}
// home: where the user's keys are. saves: this game's, or, ending in /, where each game has a folder
bool start_game(const std::string &path, const std::string &home, const std::string &saves, std::string &why) {
    static std::unique_ptr<Tree> tree;
    if (!(tree = open_tree(path, home, why))) return false;
    g_tree = tree.get();
    std::vector<u8> cos, app, meta, rpx;
    tree->read_all("code/cos.xml", cos), tree->read_all("code/app.xml", app), tree->read_all("meta/meta.xml", meta);
    std::string program = xml::value(cos, "argstr");
    program = program.substr(0, program.find(' '));
    g_cafe.shared_folder = saves + (saves.back() == '/' ? "shared" : "/shared"), g_cafe.console_folder = home + "/wiiu/mlc01", g_cafe.title_id = xml::value(app, "title_id"), g_cafe.name = xml::value(meta, "shortname_en"), g_cafe.save_folder = saves.back() == '/' ? saves + g_cafe.title_id : saves;
    // (the console's region is one of the game's: Europe's if it has it, or it would speak only one of its languages)
    if (const u32 r = strtoul(xml::value(meta, "region").c_str(), nullptr, 16); r) g_region = r & 4 ? 4 : r & 2 ? 2 : r & 1 ? 1 : g_region;
    if (program.empty() || !tree->read_all("code/" + program, rpx)) return why = "There's no code/" + program + " in it.", false;
    g_language = language::nearest(g_language, languages());  // (it was the one that's wanted)
    LOG("[game] %s, %s, region %u, %s\n", g_cafe.title_id.c_str(), program.c_str(), g_region, language::k_names[g_language]);
    if (!load_program(rpx, why)) return false;
    if (!translate_all()) return why = "There isn't enough memory for its code.", false;
    return start_program(), true;
}
