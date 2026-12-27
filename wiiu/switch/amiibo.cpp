// It's Toronja Loader's reader. The system hands a figure over already decrypted, so no keys of anybody's are needed: nfp:dbg says all there is of it at once, its owner's
// Mii and what games keep on it too; if that's refused, nfp:user says what a game would see, and what a game keeps, only to whom has its number.
#include "amiibo.h"

#include <algorithm>
#include <utility>

#include "nx.h"

static_assert(sizeof(NfpData) == amiibo::ALL && offsetof(NfpData, last_write_date) == 0x40 && offsetof(NfpData, write_counter) == 0x44 && offsetof(NfpData, mii_v3) == 0x80 && offsetof(NfpData, first_write_date) == 0xE8);
static_assert(offsetof(NfpData, amiibo_name) == 0xEC && offsetof(NfpData, font_region) == 0x102 && offsetof(NfpData, application_id) == 0x180 && offsetof(NfpData, access_id) == 0x188 && offsetof(NfpData, flags) == 0x18E);
static_assert(offsetof(NfpData, application_area_version) == 0x190 && offsetof(NfpData, application_area) == 0x1C0 && sizeof(NfpData::application_area) == amiibo::AREA);

namespace {
using namespace amiibo;
void refused(const char *what, Result rc) { LOG("[amiibo] %s: %04u-%04u\n", what, 2000 + R_MODULE(rc), R_DESCRIPTION(rc)); }
Answer how(Result rc) {
    if (R_MODULE(rc) == 115) switch (R_DESCRIPTION(rc)) {
        case 128: return NO_AREA;
        case 152: return ANOTHERS;
        case 168: return ALREADY;
        case 64: case 73: case 97: return GONE;  // no such controller, not mounted, taken away
    }
    return FAILED;
}
struct Console : Own {
    static constexpr s32 MOST = 4;
    bool on = false, all = false, bad[MOST]{}, told = false;  // bad: what's there isn't an amiibo, and it's left alone until it's taken away
    s32 count = 0;
    NfcDeviceHandle who[MOST];
    int mounted = -1;
    bool opened = false;
    u32 opened_as = 0;

    bool open() {
        if (on) return true;
        const Result first = nfpInitialize(NfpServiceType_Debug);
        if (!(all = R_SUCCEEDED(first))) if (const Result rc = nfpInitialize(NfpServiceType_User); R_FAILED(rc)) {
            if (!told) refused("no nfp:dbg", first), refused("nor nfp:user", rc);
            return told = true, false;
        }
        if (R_FAILED(nfpListDevices(&count, who, MOST)) || count <= 0) {
            if (bool nfc = false; !told) {
                if (R_SUCCEEDED(nfcInitialize(NfcServiceType_User))) nfcIsNfcEnabled(&nfc), nfcExit();
                LOG("[amiibo] no reader: %s\n", nfc ? "no controller here has one (the right Joy-Con and the Pro Controller do)" : "the console has NFC off (flight mode)");
            }
            return told = true, count = 0, nfpExit(), false;
        }
        count = std::min(count, MOST), on = true, told = false, mounted = -1, opened = false;
        for (s32 k = 0; k < count; k++) { bad[k] = false; if (const Result rc = nfpStartDetection(&who[k]); R_FAILED(rc)) refused("it doesn't look", rc); }
        return LOG("[amiibo] the reader is on: %d, by nfp:%s\n", count, all ? "dbg" : "user"), true;
    }
    void again(s32 k) { bad[k] = false, nfpStopDetection(&who[k]), nfpStartDetection(&who[k]); }
    void off() override {
        if (!on) return;
        if (mounted >= 0) nfpUnmount(&who[mounted]);
        for (s32 k = 0; k < count; k++) nfpStopDetection(&who[k]);
        nfpExit(), on = false, mounted = -1, opened = false, count = 0, LOG("[amiibo] the reader is off\n");
    }
    bool see(const NfcDeviceHandle &h, Figure &f) {
        NfpTagInfo t{};
        NfpModelInfo m{};
        if (const Result rc = nfpGetTagInfo(&h, &t); R_FAILED(rc)) return refused("its tag", rc), false;
        if (const Result rc = nfpGetModelInfo(&h, &m); R_FAILED(rc)) return refused("its model", rc), false;
        f.uid_size = std::min<u8>(t.uid.uid_length, sizeof f.uid), memcpy(f.uid, t.uid.uid, f.uid_size), memcpy(f.character, m.character_id, 3), f.series = m.series_id, f.number = m.numbering_id, f.type = m.nfp_type;
        if (all) {
            NfpData a{};
            const Result rc = nfpGetAll(&h, &a);
            if (R_SUCCEEDED(rc)) return take((const u8 *)&a, f), true;
            refused("all of it", rc);
        }
        const auto day = [](const NfpDate &d) { return Day{d.year, d.month, d.day}; };
        if (NfpCommonInfo c{}; R_SUCCEEDED(nfpGetCommonInfo(&h, &c))) f.version = c.version, f.written = day(c.last_write_date), f.writes = c.write_counter;
        if (NfpRegisterInfo r{}; R_SUCCEEDED(nfpGetRegisterInfo(&h, &r))) {  // (its Mii is a Switch's here: it's left empty)
            f.owned = true, f.letters = r.font_region, f.since = day(r.first_write_date);
            u32 k = 0;
            for (const u8 *p = (const u8 *)r.amiibo_name; *p && k < 10; k++) {
                u32 c = *p++;
                for (u32 n = c >= 0xF0 ? (c &= 7, 3) : c >= 0xE0 ? (c &= 15, 2) : c >= 0xC0 ? (c &= 31, 1) : 0; n && *p; n--) c = c << 6 | (*p++ & 63);
                f.name[k] = c > 0xFFFF ? '?' : c;
            }
        }
        return true;
    }
    Saw look(Figure &f) override {
        if (!open()) return CLOSED;
        NfpDeviceState s = NfpDeviceState_Unavailable;
        if (mounted >= 0) {
            const Result rc = nfpGetDeviceState(&who[mounted], &s);
            if (R_SUCCEEDED(rc) && (s == NfpDeviceState_TagMounted || s == NfpDeviceState_TagFound)) return SAME;
            nfpUnmount(&who[mounted]);
            const int k = std::exchange(mounted, -1);
            opened = false;
            if (R_FAILED(rc)) return off(), CLOSED;  // (the controller went away: all's begun again)
            return again(k), EMPTY;
        }
        s32 lost = 0;
        for (s32 k = 0; k < count; k++) {
            if (R_FAILED(nfpGetDeviceState(&who[k], &s))) { lost++; continue; }
            if (s == NfpDeviceState_TagRemoved || s == NfpDeviceState_Initialized) again(k);
            if (s != NfpDeviceState_TagFound || bad[k]) continue;
            if (const Result rc = nfpMount(&who[k], NfpDeviceType_Amiibo, NfpMountTarget_All); R_FAILED(rc)) { refused("what's there isn't an amiibo, or it's a broken one", rc), bad[k] = true; continue; }
            if (f = {}; !see(who[k], f)) { nfpUnmount(&who[k]), bad[k] = true; continue; }
            return mounted = k, opened = false, NEW;
        }
        if (lost == count) return off(), CLOSED;
        return EMPTY;
    }
    Result to_open(u32 whose) {
        if (opened && opened_as == whose) return 0;
        const Result rc = nfpOpenApplicationArea(&who[mounted], whose);
        return opened = R_SUCCEEDED(rc), opened_as = whose, rc;
    }
    Answer area(u32 whose, u8 *to) override {
        if (!on || mounted < 0) return GONE;
        if (const Result rc = to_open(whose); R_FAILED(rc)) return refused("a game's data", rc), how(rc);
        u32 n = 0;
        memset(to, 0, AREA);
        const Result rc = nfpGetApplicationArea(&who[mounted], to, AREA, &n);
        return R_SUCCEEDED(rc) ? OK : (refused("to read a game's data", rc), how(rc));
    }
    Answer write(bool create, u32 whose, const u8 *data, u32 n) override {
        if (!on || mounted < 0) return GONE;
        Result rc = create ? nfpCreateApplicationArea(&who[mounted], whose, data, n) : to_open(whose);
        if (!create && R_SUCCEEDED(rc) && R_FAILED(rc = nfpSetApplicationArea(&who[mounted], data, n))) opened = false;
        if (R_FAILED(rc)) return refused(create ? "to make a game's data" : "to change a game's data", rc), how(rc);
        if (create) opened = false;
        rc = nfpFlush(&who[mounted]);  // (making it writes the figure by itself: this makes sure)
        return R_SUCCEEDED(rc) ? OK : (refused("to write it to the figure", rc), how(rc));
    }
    // Of the four things that screen does, the only one that's asked for: the others erase what there is on a figure
    bool owner() override {
        const AppletType is = appletGetAppletType();
        if (is != AppletType_Application && is != AppletType_SystemApplication) return LOG("[amiibo] the console's own screen for owners needs the program opened over a game, not from the album\n"), false;
        off();
        NfpLaAmiiboSettingsStartParam p{};
        NfpTagInfo t{};
        NfcDeviceHandle h{};
        NfpRegisterInfo r{};
        bool has = false;
        const Result rc = nfpLaStartNicknameAndOwnerSettings(&p, nullptr, nullptr, &t, &h, &has, &r);
        if (R_FAILED(rc)) return refused("the console's own screen for owners", rc), false;
        return LOG("[amiibo] the console's own screen for owners: %s\n", has ? "it has its owner now" : "left as it was"), true;
    }
};
}  // namespace
std::unique_ptr<amiibo::Own> new_console_reader() { return std::make_unique<Console>(); }
