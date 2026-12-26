// A game's icon in the Switch's HOME menu (icon/package.h): put there as an installed title, on the card, and taken out. As Toronja Loader does it.
#ifndef __SWITCH2__
#include "home.h"

#include <switch.h>

#include <algorithm>

#include "../src/input/jpeg_enc.h"
#include "../src/version.h"

namespace home {
namespace {
std::string failed(const char *what, Result r) {
    char b[96];
    snprintf(b, sizeof b, "%s (error %04d-%04d)", what, 2000 + R_MODULE(r), R_DESCRIPTION(r));
    return b;
}

struct Ncm {
    NcmContentStorage store = {};
    NcmContentMetaDatabase db = {};
    bool on = false, has_store = false, has_db = false;
    bool open(std::string &why) {
        Result r = ncmInitialize();
        if (R_FAILED(r)) return why = failed("the console's installer didn't open", r), false;
        on = true;
        if (R_FAILED(r = ncmOpenContentStorage(&store, NcmStorageId_SdCard))) return why = failed("the card's installed titles didn't open", r), false;
        has_store = true;
        if (R_FAILED(r = ncmOpenContentMetaDatabase(&db, NcmStorageId_SdCard))) return why = failed("the card's list of titles didn't open", r), false;
        return has_db = true;
    }
    ~Ncm() {
        if (has_db) ncmContentMetaDatabaseClose(&db);
        if (has_store) ncmContentStorageClose(&store);
        if (on) ncmExit();
    }
};

NcmContentInfo info(const icon::Content &c) {
    NcmContentInfo i = {};
    memcpy(&i.content_id, c.id, 16);
    ncmU64ToContentInfoSize(c.file.size(), &i);
    i.content_type = c.type;
    return i;
}

bool write(NcmContentStorage &store, const icon::Content &c, std::string &why) {
    NcmContentId id;
    memcpy(&id, c.id, 16);
    bool there = false;
    if (R_SUCCEEDED(ncmContentStorageHas(&store, &there, &id)) && there) return true;
    NcmPlaceHolderId place;
    Result r = ncmContentStorageGeneratePlaceHolderId(&store, &place);
    if (R_SUCCEEDED(r)) r = ncmContentStorageCreatePlaceHolder(&store, &id, &place, (s64)c.file.size());
    if (R_FAILED(r)) return why = failed("the card has no place for it", r), false;
    r = ncmContentStorageWritePlaceHolder(&store, &place, 0, c.file.data(), c.file.size());
    if (R_SUCCEEDED(r)) r = ncmContentStorageRegister(&store, &id, &place);
    if (R_FAILED(r)) return ncmContentStorageDeletePlaceHolder(&store, &place), why = failed("it couldn't be written", r), false;
    return true;
}

// IApplicationManagerInterface, for two of its commands that libnx doesn't have
struct Titles {
    Service s = {};
    const bool own = hosversionAtLeast(3, 0, 0);
    Result opened = 0;
    Titles() {
        if (own) opened = nsGetApplicationManagerInterface(&s);
        else s = *nsGetServiceSession_ApplicationManagerInterface();
    }
    ~Titles() { if (own && R_SUCCEEDED(opened)) serviceClose(&s); }
};

// PushApplicationRecord: the title shows in the HOME menu
Result show(u64 id, const NcmContentMetaKey &key) {
    const struct {
        NcmContentMetaKey key;
        u64 storage;
    } record = {key, NcmStorageId_SdCard};
    static_assert(sizeof record == 0x18);
    const struct {
        u8 event, pad[7];
        u64 id;
    } in = {3, {}, id};  // (3: installed)
    Titles t;
    if (R_FAILED(t.opened)) return t.opened;
    return serviceDispatchIn(&t.s, 16, in, .buffer_attrs = {SfBufferAttr_HipcMapAlias | SfBufferAttr_In}, .buffers = {{&record, sizeof record}});
}

// InvalidateApplicationControlCache: the console keeps an icon's name, its picture and what it asks for apart from its files
Result forget(u64 id) {
    Titles t;
    return R_FAILED(t.opened) ? t.opened : serviceDispatchIn(&t.s, 404, id);
}

u64 own_id() {
    u64 id = 0;
    svcGetInfo(&id, InfoType_ProgramId, CUR_PROCESS_HANDLE, 0);
    return id;
}

// The HOME menu itself goes on showing the name and the picture it first saw of a title, whatever is put under the same number afterwards and
// though the console has the new ones to give. So a game has eight numbers, and an icon put again takes another
u64 turn(u64 id, u32 n) { return (id & ~0xE000ull) | (u64)(n & 7) << 13; }
u64 g_last = 0;  // the one last taken out
u64 there(u64 id) {  // the one it has now; 0: none
    Ncm n;
    std::string why;
    if (!n.open(why)) return 0;
    for (u32 k = 0; k < 8; k++) {
        const NcmContentMetaKey key = {turn(id, k), 0, NcmContentMetaType_Application, NcmContentInstallType_Full, {}};
        bool has = false;
        if (R_SUCCEEDED(ncmContentMetaDatabaseHas(&n.db, &has, &key)) && has) return key.id;
    }
    return 0;
}

}  // namespace

bool from_icon() { return icon::ours(own_id()); }
bool installed(u64 id) { return there(id) != 0; }

bool remove(u64 id, std::string &why) {
    if (!(id = there(id))) return true;
    if (own_id() == id) return why = "this is the icon in use: open Cachalote from the Homebrew menu to take it out", false;
    Result r = nsInitialize();
    if (R_FAILED(r)) return why = failed("the console's list of titles didn't open", r), false;
    r = nsDeleteApplicationCompletely(id), g_last = id;
    forget(id);
    nsExit();
    LOG("[icon] %016llx deleted: %x\n", (unsigned long long)id, r);
    return R_SUCCEEDED(r) || (why = failed("the console didn't delete it", r), false);
}

bool install(const char *self, const icon::Shortcut &s, const std::vector<u32> &picture, std::string &why) {
    icon::Keys keys;
    if (!keys.load("sdmc:/switch/prod.keys")) return why = "the console's own keys aren't in the card's switch/prod.keys. Lockpick_RCM makes that file", false;
    icon::Icon icon;
    u32 n = (u32)(armGetSystemTick() >> 12);
    for (const u64 had = there(s.id); turn(s.id, n) == had || turn(s.id, n) == g_last;) n++;
    icon.id = turn(s.id, n), icon.name = s.name, icon.author = s.author;
    jpeg_enc::encode((const u8 *)picture.data(), 256, 256, false, 92, icon.picture);
    icon.nro = self ? self : "";
    if (icon.nro.rfind("sdmc:/", 0)) return why = "this program isn't running from the card", false;
    icon.args = "\"" + icon.nro + "\" \"" + s.game + "\"";
    icon::Package p;
    if (!icon::make(icon, keys, p, why) || !remove(s.id, why)) return false;

    const bool ok = [&] {
        Ncm n;
        if (!n.open(why)) return false;
        std::vector<u8> meta;  // what the console keeps of the record: every content, the record's own file first
        const auto add = [&](const void *d, size_t size) { meta.insert(meta.end(), (const u8 *)d, (const u8 *)d + size); };
        const NcmContentMetaHeader h = {sizeof(NcmApplicationMetaExtendedHeader), (u16)p.contents.size(), 0, 0, 0};
        const NcmApplicationMetaExtendedHeader x = {icon.id + 0x800, 0, 0};
        add(&h, sizeof h), add(&x, sizeof x);
        for (size_t k = 0; k < p.contents.size(); k++) {
            const icon::Content &c = p.contents[(k + p.contents.size() - 1) % p.contents.size()];
            if (!write(n.store, c, why)) return false;
            const NcmContentInfo i = info(c);
            add(&i, sizeof i);
        }
        const NcmContentMetaKey key = {icon.id, 0, NcmContentMetaType_Application, NcmContentInstallType_Full, {}};
        Result r = ncmContentMetaDatabaseSet(&n.db, &key, meta.data(), meta.size());
        if (R_SUCCEEDED(r)) r = ncmContentMetaDatabaseCommit(&n.db);
        if (R_FAILED(r)) return why = failed("the console didn't take it", r), false;
        r = nsInitialize();
        if (R_SUCCEEDED(r)) r = show(icon.id, key), LOG("[icon] what was kept of it forgotten: %x\n", forget(icon.id)), nsExit();
        if (R_FAILED(r)) return why = failed("the HOME menu didn't take it", r), false;
        return true;
    }();
    LOG("[icon] %016llx: %s\n", (unsigned long long)icon.id, ok ? "installed" : why.c_str());
    if (ok) return true;
    std::string gone;
    remove(s.id, gone);
    // the same thing as a file, for another installer
    char file[80];
    snprintf(file, sizeof file, "sdmc:/" FOLDER "/%016llx HOME icon.nsp", (unsigned long long)icon.id);
    FILE *f = fopen(file, "wb");
    const bool written = f && fwrite(p.nsp.data(), 1, p.nsp.size(), f) == p.nsp.size();
    if (f) fclose(f);
    if (written) why += ". It's on the card as " + std::string(file + 6) + ", for another installer";
    return false;
}

}  // namespace home
#endif
