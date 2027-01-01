// A game's folders are opened, and its program read into the memory there is.
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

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
    module_places(entries);
    for (u32 p = DATA_BASE; p < g_cafe.data_end; p += 4) if (const u32 v = *at<b32>(p); v - lo < hi - lo && !(v & 3)) entries.push_back(v);
    if (!translate(g_cafe.code, g_mem, lo, hi, entries)) return false;
    LOG("[code] translated in %.2f s: %u bytes, %u of %u instructions left to C++, %zu places to jump to\n", (double)(now() - t0) / TICKS, g_cafe.code.size, g_cafe.code.rare_words, g_cafe.code.guest_words, entries.size());
#endif
    return true;
}
// What was in one folder goes to another, but for what's there already: that stays where it was
static void move_all(const std::string &from, const std::string &to) {
    struct stat a, b;
    if (stat(from.c_str(), &a)) return;
    if (stat(to.c_str(), &b)) {
        for (size_t k = to.find('/', 1); k != std::string::npos; k = to.find('/', k + 1)) mkdir(to.substr(0, k).c_str(), 0777);
        LOG("[saves] from %s to %s%s\n", from.c_str(), to.c_str(), rename(from.c_str(), to.c_str()) ? ": it couldn't be" : "");
        return;
    }
    if (!S_ISDIR(a.st_mode) || !S_ISDIR(b.st_mode)) return;
    std::vector<std::string> names;
    if (DIR *d = opendir(from.c_str())) { while (const dirent *e = readdir(d)) if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) names.push_back(e->d_name); closedir(d); }
    for (const std::string &n : names) move_all(from + "/" + n, to + "/" + n);
    rmdir(from.c_str());
}
// home: where the user's keys are, and wiiu/mlc01: the console's memory as it was, and as others have it (Cemu's folder of that name): usr/save/xxxxxxxx/xxxxxxxx/user
// is what a game saved. saves: another folder for that; or, ending in /, where each game had one before 0.1.3: this one's goes to its new place
bool start_game(const std::string &path, const std::string &home, const std::string &saves, std::string &why) {
    static std::unique_ptr<Tree> tree;
    if (!(tree = open_tree(path, home, why))) return false;
    g_tree = tree.get();
    std::vector<u8> cos, app, meta, rpx;
    tree->read_all("code/cos.xml", cos), tree->read_all("code/app.xml", app), tree->read_all("meta/meta.xml", meta);
    std::string program = xml::value(cos, "argstr");
    program = program.substr(0, program.find(' '));
    g_cafe.console_folder = home + "/wiiu/mlc01", g_cafe.title_id = xml::value(app, "title_id"), g_cafe.name = xml::value(meta, "shortname_en");
    g_cafe.save_folder = saves, g_cafe.shared_folder = saves + "/shared";
    if (saves.back() == '/') {
        std::string id = g_cafe.title_id;
        for (char &c : id) c |= 32;  // (letters: digits have it already)
        g_cafe.shared_folder = g_cafe.console_folder + "/usr", g_cafe.save_folder = g_cafe.shared_folder + "/save/" + id.substr(0, 8) + "/" + (id.size() > 8 ? id.substr(8) : id) + "/user";
        move_all(saves + g_cafe.title_id, g_cafe.save_folder), move_all(saves + "shared", g_cafe.shared_folder);
    }
    // (the console's region is one of the game's: Europe's if it has it, or it would speak only one of its languages)
    if (const u32 r = strtoul(xml::value(meta, "region").c_str(), nullptr, 16); r) g_region = r & 4 ? 4 : r & 2 ? 2 : r & 1 ? 1 : g_region;
    if (program.empty() || !tree->read_all("code/" + program, rpx)) return why = "There's no code/" + program + " in it.", false;
    g_language = language::nearest(g_language, languages());  // (it was the one that's wanted)
    LOG("[game] %s, %s; %s, region %u, %s\n", g_cafe.name.c_str(), g_cafe.title_id.c_str(), program.c_str(), g_region, language::k_names[g_language]);
    std::vector<std::pair<std::string, std::vector<u8>>> beside;
    std::vector<Tree::Entry> code;
    tree->list("code", code);
    for (const Tree::Entry &e : code) if (std::vector<u8> f; !e.folder && e.name.ends_with(".rpl") && tree->read_all("code/" + e.name, f)) beside.push_back({e.name, std::move(f)});
    if (!load_program(program, rpx, beside, why)) return false;
    if (!translate_all()) return why = "There isn't enough memory for its code.", false;
    return start_program(), true;
}
