// nn_nfp: amiibos, as a program sees them. It looks for one (its state says when there is, and so do two events of its own), mounts it, and asks about it; what a
// game keeps on a figure is read whole when it's mounted, changed here, and goes to the figure with Flush.
#include "amiibo.h"
#include "cafe.h"

amiibo::Reader *g_amiibos;
u32 user_setting(const std::string &name, u32 otherwise);

namespace {
enum State : u32 { SHUT, READY, LOOKING, FOUND, TAKEN, MOUNTED, UNSURE, MOUNTED_ROM };
constexpr u32 failed(u32 why) { return 0xA1B00000 | why; }    // the program goes on; and the program's mistake:
constexpr u32 mistaken(u32 why) { return 0xC1B00000 | why; }
constexpr u32 TOO_LONG = 0x3700, BAD = 0x3780, WRONG_STATE = 0x6400, NO_AREA = 0x10400, NO_OWNER = 0x10900, THERE_IS_ONE = 0x10E00, ANOTHERS = 0x11300, ANOTHER_FIGURE = 0x11D00, BROKEN = 0x3E880;

struct Day { b16 year; u8 month, day; };
struct Id { u8 size, uid[10]; };
struct Tag { Id id; u8 a[0x15], technology, type, b[0x32]; };                                                          // technology: 0 is A
struct Common { Day written; b16 writes; u8 character[3], series; b16 number; u8 type, version; b16 area; u8 a[0x30]; };
struct Owner { u8 mii[0x60]; b16 name[11]; u8 letters, country; Day since; u8 a[0x2C]; };
struct Model { u8 character[3], series; b16 number; u8 type, a[0x2F]; };
struct Admin { b64 title; b32 whose; b16 writes; u8 flags, form, made_on, a[0x2F]; };
struct Create { b32 whose, data, size; u8 a[0x30]; };
struct Wanted { b32 mode; Tag tag; u8 owned, a[3]; Owner owner; Common common; u8 b[0x20]; };                          // of the console's own screen for amiibos
static_assert(sizeof(Id) == 0xB && sizeof(Tag) == 0x54 && offsetof(Tag, technology) == 0x20 && sizeof(Common) == 0x40 && offsetof(Common, area) == 0xE && sizeof(Owner) == 0xA8 && offsetof(Owner, since) == 0x78);
static_assert(sizeof(Model) == 0x36 && sizeof(Admin) == 0x40 && offsetof(Admin, flags) == 0xE && sizeof(Create) == 0x3C && offsetof(Wanted, owner) == 0x5C && offsetof(Wanted, common) == 0x104 && sizeof(Wanted) == 0x164);

u32 g_state, g_found, g_gone;       // its events' places
u32 g_number;                       // the figure's
amiibo::Figure g_figure;
u8 g_area[amiibo::AREA];            // what a game keeps on it, as this one now has it
bool g_open, g_changed, g_only_read;

bool mounted() { return g_state == MOUNTED; }
void leaves(State s) { g_state = s, g_open = g_changed = false; }
u32 Initialize() { if (g_state != SHUT) return failed(WRONG_STATE); return g_found = g_gone = 0, leaves(READY), 0; }
u32 GetNfpState() { return g_state; }
u32 one_event(u32 e, u32 &to) { if (!e) return mistaken(BAD); if (g_state != READY) return failed(WRONG_STATE); return new_event(to = e), 0; }
u32 SetActivateEvent(u32 e) { return one_event(e, g_found); }
u32 SetDeactivateEvent(u32 e) { return one_event(e, g_gone); }
u32 StartDetection() {
    if (g_state != READY && g_state != TAKEN) return failed(WRONG_STATE);
    if (g_amiibos) g_amiibos->look(true);
    return leaves(LOOKING), 0;
}
u32 StopDetection() {
    if (g_state == SHUT || g_state == READY) return failed(WRONG_STATE);
    if (g_amiibos) g_amiibos->look(false);
    if (g_state != LOOKING && g_state != TAKEN && g_gone) signal_event(g_gone);
    return leaves(READY), 0;
}
u32 Finalize() { if (g_state == SHUT) return failed(WRONG_STATE); if (g_state != READY) StopDetection(); return g_found = g_gone = 0, leaves(SHUT), 0; }
u32 AntennaCheck() { return g_state == SHUT ? failed(WRONG_STATE) : 0; }
u32 GetConnectionStatus(b32 *to) { if (to) *to = 0; return 0; }

u32 mount(State s, bool only_read) {
    if (g_state != FOUND) return failed(WRONG_STATE);
    leaves(s), g_only_read = only_read;
    return memcpy(g_area, g_figure.area, sizeof g_area), 0;
}
u32 Mount() { return mount(MOUNTED, false); }
u32 MountReadOnly() { return mount(MOUNTED, true); }
u32 MountRom() { return mount(MOUNTED_ROM, true); }
u32 Unmount() { if (!mounted() && g_state != MOUNTED_ROM) return failed(WRONG_STATE); return leaves(FOUND), 0; }

u32 GetTagInfo(Tag *to) {
    if (!to) return mistaken(BAD);
    if (g_state != FOUND && !mounted() && g_state != MOUNTED_ROM) return failed(WRONG_STATE);
    return memset(to, 0, sizeof *to), to->id.size = g_figure.uid_size, memcpy(to->id.uid, g_figure.uid, sizeof to->id.uid), to->type = 2, 0;
}
void model(Model &m) { m.character[0] = g_figure.character[0], m.character[1] = g_figure.character[1], m.character[2] = g_figure.character[2], m.series = g_figure.series, m.number = g_figure.number, m.type = g_figure.type; }
u32 GetNfpRomInfo(Model *to) {
    if (!to) return mistaken(BAD);
    if (!mounted() && g_state != MOUNTED_ROM) return failed(WRONG_STATE);
    return memset(to, 0, sizeof *to), model(*to), 0;
}
u32 GetNfpReadOnlyInfo(Model *to) {
    if (!to) return mistaken(BAD);
    if (!mounted() && g_state != FOUND) return failed(WRONG_STATE);
    return memset(to, 0, sizeof *to), model(*to), 0;
}
Day day_of(const amiibo::Day &d) { Day t; return t.year = d.year ? d.year : (u16)2000, t.month = d.month, t.day = d.day, t; }
u32 GetNfpCommonInfo(Common *to) {
    if (!to) return mistaken(BAD);
    if (!mounted()) return failed(WRONG_STATE);
    Model m;
    memset(to, 0, sizeof *to), model(m), to->written = day_of(g_figure.written), to->writes = g_figure.writes, memcpy(to->character, m.character, 3), to->series = m.series, to->number = m.number, to->type = m.type;
    return to->version = g_figure.version, to->area = (u16)amiibo::AREA, 0;
}
u32 GetNfpRegisterInfo(Owner *to) {
    if (!to) return mistaken(BAD);
    if (!mounted()) return failed(WRONG_STATE);
    if (!g_figure.owned) return failed(NO_OWNER);
    memset(to, 0, sizeof *to), memcpy(to->mii, g_figure.mii, sizeof to->mii);
    for (u32 k = 0; k < 11; k++) to->name[k] = g_figure.name[k];
    return to->letters = g_figure.letters, to->country = (u8)user_setting("cafe.cntry_reg", 0), to->since = day_of(g_figure.since), 0;
}
u32 GetNfpAdminInfo(Admin *to) {
    if (!to) return mistaken(BAD);
    if (!mounted()) return failed(WRONG_STATE);
    memset(to, 0, sizeof *to), to->flags = g_figure.owned | g_figure.has_area << 1, to->form = 2, to->made_on = 0xFF;
    if (g_figure.has_area) to->title = g_figure.title, to->whose = g_figure.whose, to->made_on = g_figure.made_on == 1 ? 1 : 0;
    return 0;
}

// ---- what a game keeps on it
// What the reader takes long for is done by its own thread. Whoever asks waits here, and its call is made again and again until it's over: `asking` it's that
using Job = amiibo::Reader::Job;
Thread *g_asks;
constexpr u32 ASKING = 0xA1A30000;
bool asking() { return g_asks == g_now; }
bool ask(Job &j, amiibo::Answer &a) {  // false: it waits
    if (g_asks && !asking()) return wait(ASKING), false;
    if (!asking()) g_asks = g_now, g_amiibos->start(j);
    if (!g_amiibos->finished(j, a)) return wait(ASKING + 1, now() + ms(10)), false;
    return g_asks = nullptr, wake(ASKING, 1), true;
}
u32 how(amiibo::Answer a) {
    static constexpr u32 said[] = {0, NO_AREA, ANOTHERS, THERE_IS_ONE, WRONG_STATE, BROKEN};
    return a ? failed(said[a]) : 0;
}
u32 on_figure(Job j) {  // to see it, to write it, to make it
    amiibo::Answer a;
    if (!ask(j, a)) return 0;
    if (a || !mounted() || j.number != g_number) return how(a ? a : amiibo::GONE);
    if (j.what != Job::SEE) g_figure.made_on = 1, g_figure.title = strtoull(g_cafe.title_id.c_str(), nullptr, 16), g_figure.writes += g_figure.writes != 0xFFFF, g_changed = false;
    g_figure.known = g_figure.has_area = true, g_figure.whose = j.whose, memcpy(g_figure.area, j.area, amiibo::AREA);
    if (j.what != Job::WRITE) memcpy(g_area, j.area, amiibo::AREA);
    if (j.what == Job::SEE) g_open = true;
    return 0;
}

u32 IsExistApplicationArea() { return mounted() && g_figure.has_area; }
u32 OpenApplicationArea(u32 whose) {
    if (asking()) return on_figure({});
    if (!mounted()) return failed(WRONG_STATE);
    if (!g_figure.known) return on_figure({Job::SEE, g_number, whose});  // (a reader that only says it to whom has the number)
    if (!g_figure.has_area) return failed(NO_AREA);
    if (g_figure.whose != whose) return failed(ANOTHERS);
    return g_open = true, 0;
}
u32 ReadApplicationArea(u8 *to, u32 n) {
    if (!to) return mistaken(BAD);
    if (!mounted() || !g_open) return failed(WRONG_STATE);
    return memset(to, 0, n), memcpy(to, g_area, std::min(n, amiibo::AREA)), 0;
}
u32 WriteApplicationArea(const u8 *from, u32 n, const Id *id) {
    if (!from || !n || !id) return mistaken(BAD);
    if (n > amiibo::AREA) return mistaken(TOO_LONG);
    if (!mounted() || !g_open || g_only_read) return failed(WRONG_STATE);
    if (id->size != g_figure.uid_size || memcmp(id->uid, g_figure.uid, std::min<u32>(id->size, sizeof id->uid))) return failed(ANOTHER_FIGURE);
    return memcpy(g_area, from, n), g_changed = true, 0;
}
u32 Flush() {
    if (asking()) return on_figure({});
    if (!mounted() || g_only_read) return failed(WRONG_STATE);
    if (!g_changed) return 0;
    Job j{Job::WRITE, g_number, g_figure.whose};
    return memcpy(j.area, g_area, sizeof j.area), on_figure(j);
}
u32 CreateApplicationArea(const Create *c) {
    if (asking()) return on_figure({});
    if (!c || !c->data || !c->size) return mistaken(BAD);
    if (c->size > amiibo::AREA) return mistaken(TOO_LONG);
    if (!mounted() || g_only_read) return failed(WRONG_STATE);
    if (g_figure.known && g_figure.has_area) return failed(THERE_IS_ONE);
    Job j{Job::CREATE, g_number, c->whose};
    return memcpy(j.area, at<u8>(c->data), c->size), on_figure(j);
}
u32 not_here() { return g_state == SHUT ? failed(WRONG_STATE) : failed(BROKEN); }  // what only the console's own screens did: to take away a figure's owner, or a game's data

template <class T> u32 clean(T *to) { if (!to) return mistaken(BAD); return memset(to, 0, sizeof *to), 0; }
u32 InitializeCreateInfo(Create *to) { return clean(to); }
u32 InitializeRegisterInfoSet(u8 *to) { if (!to) return mistaken(BAD); return memset(to, 0, 0xA4), 0; }
u32 InitializeAmiiboSettingsArgsIn(Wanted *to) { return clean(to); }
// The console's own screen for amiibos was another program, and the game was started again after it. Here a figure without an owner is given one by this console's, and
// the game, that hears that the other can't be opened, goes on
u32 SwitchToAmiiboSettings(const Wanted *w) {
    if (!w) return mistaken(BAD);
    const u32 mode = w->mode;
    if (mode > 2 && mode != 100) return mistaken(BAD);
    amiibo::Answer a = amiibo::FAILED;
    if (!asking() && g_state != SHUT && g_state != READY) StopDetection();
    if (Job j{Job::OWNER}; g_amiibos && !mode && !w->owned && !ask(j, a)) return 0;
    LOG("[amiibo] the console's own screen for them was asked for, %u: %s\n", mode, a ? "it isn't here" : "it was shown");
    return failed(BROKEN);
}
u32 GetAmiiboSettingsResult(u8 *to, const void *) { if (!to) return mistaken(BAD); return memset(to, 0, 0x160), failed(0x12C00); }
u32 GetErrorCode(const bs32 *r) { const s32 v = *r; return 1680000 + (v < 0 && (v >> 20 & 0x1FF) == 0x1B ? (v & 0xFFFFF) >> 7 : 0); }

#define NFP(f, with) NAMED(#f "__Q2_2nn3nfpF" with, f)
const Export k_nfp[] = {
    NFP(Initialize, "v"), NFP(Finalize, "v"), NFP(GetNfpState, "v"), NFP(AntennaCheck, "v"), NFP(GetConnectionStatus, "PQ3_2nn3nfp16ConnectionStatus"), NFP(SetActivateEvent, "P7OSEvent"), NFP(SetDeactivateEvent, "P7OSEvent"),
    NFP(StartDetection, "v"), NFP(StopDetection, "v"), NFP(Mount, "v"), NFP(MountReadOnly, "v"), NFP(MountRom, "v"), NFP(Unmount, "v"), NFP(Flush, "v"), NFP(GetTagInfo, "PQ3_2nn3nfp7TagInfo"),
    NFP(GetNfpRomInfo, "PQ3_2nn3nfp7RomInfo"), NFP(GetNfpReadOnlyInfo, "PQ3_2nn3nfp12ReadOnlyInfo"), NFP(GetNfpCommonInfo, "PQ3_2nn3nfp10CommonInfo"), NFP(GetNfpRegisterInfo, "PQ3_2nn3nfp12RegisterInfo"),
    NFP(GetNfpAdminInfo, "PQ3_2nn3nfp9AdminInfo"), NFP(IsExistApplicationArea, "v"), NFP(OpenApplicationArea, "Ui"), NFP(ReadApplicationArea, "PvUi"), NFP(WriteApplicationArea, "PCvUiRCQ3_2nn3nfp5TagId"),
    NFP(CreateApplicationArea, "RCQ3_2nn3nfp25ApplicationAreaCreateInfo"), NFP(InitializeCreateInfo, "PQ3_2nn3nfp25ApplicationAreaCreateInfo"), NFP(InitializeRegisterInfoSet, "PQ3_2nn3nfp15RegisterInfoSet"),
    NAMED("DeleteApplicationArea__Q2_2nn3nfpFv", not_here), NAMED("DeleteNfpRegisterInfo__Q2_2nn3nfpFv", not_here), NAMED("SetNfpRegisterInfo__Q2_2nn3nfpFRCQ3_2nn3nfp15RegisterInfoSet", not_here),
    NAMED("Format__Q2_2nn3nfpFPCUci", not_here), NAMED("Restore__Q2_2nn3nfpFv", not_here), NFP(GetErrorCode, "RCQ2_2nn6Result"), NFP(InitializeAmiiboSettingsArgsIn, "PQ3_2nn3nfp20AmiiboSettingsArgsIn"),
    NFP(SwitchToAmiiboSettings, "RCQ3_2nn3nfp20AmiiboSettingsArgsIn"), NFP(SwitchToAmiiboSettings, "RCQ3_2nn3nfp20AmiiboSettingsArgsInPCcUi"),
    NFP(GetAmiiboSettingsResult, "PQ3_2nn3nfp20AmiiboSettingsResultRC15SysArgDataBlock"),
};
const Joins joins("nn_nfp", k_nfp);
}  // namespace

bool nfp_looking() { return g_state == LOOKING; }
void nfp_field() {
    if (!g_amiibos || g_state < LOOKING) return;
    const u32 n = g_amiibos->there();
    if (g_state == LOOKING && n && g_amiibos->read(n, g_figure)) {
        g_number = n, g_state = FOUND;
        if (g_found) signal_event(g_found);
    } else if (g_state != LOOKING && g_state != TAKEN && n != g_number) {
        leaves(TAKEN);
        if (g_gone) signal_event(g_gone);
    }
}
