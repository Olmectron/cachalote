// The keyboard on the screen (swkbd) and the errors' window (erreula), by the names programs look for them with.
#include "dialogs.h"
#include "cafe.h"

std::function<bool(const TextWanted &, std::u16string &)> g_ask_text;
std::function<unsigned(const Said &)> g_say;

namespace {
u32 zero() { return 0; }
u32 one() { return 1; }
std::u16string wide(u32 a, u32 most = 1024) {
    std::u16string s;
    if (a >= 0x1000) for (const b16 *p = at<b16>(a); *p && s.size() < most; p++) s += (char16_t)(u16)*p;
    return s;
}
void put(u32 a, const std::u16string &s, u32 room) {  // with its end
    if (!a || !room) return;
    b16 *p = at<b16>(a);
    u32 k = 0;
    for (; k < s.size() && k + 1 < room; k++) p[k] = s[k];
    p[k] = 0;
}

struct Receiver { b32 who, text, room; bs32 fixed, cursor, chosen; };
struct KeyboardArg { u8 config[0xA8]; Receiver to; };
struct FormArg { KeyboardArg k; b32 kind, unknown, was, hint, most, password, more; u8 flags[4]; };
struct { bool keyboard = false, form = false, yes = false, no = false; Receiver to{}; u32 text = 0; } w;
constexpr u32 ROOM = 512;
void ask(const std::u16string &was, const std::u16string &hint, u32 most) {
    std::u16string t = was;
    w.yes = g_ask_text && g_ask_text({hint, was, most}, t), w.no = !w.yes;
    if (!w.yes) return;
    if (t.size() > most) t.resize(most);
    LOG("[keyboard] %zu letters\n", t.size());
    put(w.to.text, t, w.to.room), put(w.text, t, ROOM);
}
u32 SwkbdCreate(u32, u32, u32, u32) { if (!w.text) w.text = system_alloc(2 * ROOM); return 1; }
u32 SwkbdAppearKeyboard(KeyboardArg *a) {
    w.to = a->to, w.keyboard = true, w.form = false;
    ask(wide(w.to.text, w.to.room), {}, w.to.room ? (u32)w.to.room - 1 : 0);
    return 1;
}
u32 SwkbdAppearInputForm(FormArg *a) {
    w.to = a->k.to, w.keyboard = w.form = true;
    const u32 most = a->most;
    ask(wide(a->was, ROOM), wide(a->hint, ROOM), most && most < ROOM ? most : 64);
    return 1;
}
u32 SwkbdDisappear() { return w.keyboard = w.form = w.yes = w.no = false, 1; }
u32 SwkbdGetStateKeyboard() { return w.keyboard ? 2 : 0; }
u32 SwkbdGetStateInputForm() { return w.form ? 2 : 0; }
u32 decided(bool &what, u8 *more) { if (more) *more = 0; return what; }
u32 SwkbdIsDecideOkButton(u8 *more) { return decided(w.yes, more); }
u32 SwkbdIsDecideCancelButton(u8 *more) { return decided(w.no, more); }
u32 SwkbdGetInputFormString() { return w.text; }
void SwkbdSetInputFormString(u32 a) { put(w.text, wide(a), ROOM); }
void SwkbdSetReceiver(Receiver *r) { w.to = *r; }
void SwkbdGetDrawStringInfo(u8 *to) { memset(to, 0, 0x1C); }
void SwkbdGetKeyboardCondition(u8 *to) { memset(to, 0, 8); }
const Export k_swkbd[] = {
    NAMED("SwkbdCreate__3RplFPUcQ3_2nn5swkbd10RegionTypeUiP8FSClient", SwkbdCreate), NAMED("SwkbdDestroy__3RplFv", zero),
    NAMED("SwkbdAppearKeyboard__3RplFRCQ3_2nn5swkbd11KeyboardArg", SwkbdAppearKeyboard), NAMED("SwkbdAppearInputForm__3RplFRCQ3_2nn5swkbd9AppearArg", SwkbdAppearInputForm),
    NAMED("SwkbdDisappearKeyboard__3RplFv", SwkbdDisappear), NAMED("SwkbdDisappearInputForm__3RplFv", SwkbdDisappear),
    NAMED("SwkbdGetStateKeyboard__3RplFv", SwkbdGetStateKeyboard), NAMED("SwkbdGetStateInputForm__3RplFv", SwkbdGetStateInputForm),
    NAMED("SwkbdIsDecideOkButton__3RplFPb", SwkbdIsDecideOkButton), NAMED("SwkbdIsDecideCancelButton__3RplFPb", SwkbdIsDecideCancelButton),
    NAMED("SwkbdGetInputFormString__3RplFv", SwkbdGetInputFormString), NAMED("SwkbdSetInputFormString__3RplFPCw", SwkbdSetInputFormString),
    NAMED("SwkbdSetReceiver__3RplFRCQ3_2nn5swkbd11ReceiverArg", SwkbdSetReceiver), NAMED("SwkbdGetDrawStringInfo__3RplFPQ3_2nn5swkbd14DrawStringInfo", SwkbdGetDrawStringInfo),
    NAMED("SwkbdGetKeyboardCondition__3RplFPQ3_2nn5swkbd17KeyboardCondition", SwkbdGetKeyboardCondition),
    NAMED("SwkbdCalc__3RplFRCQ3_2nn5swkbd14ControllerInfo", zero), NAMED("SwkbdDrawTV__3RplFv", zero), NAMED("SwkbdDrawDRC__3RplFv", zero),
    NAMED("SwkbdIsNeedCalcSubThreadPredict__3RplFv", zero), NAMED("SwkbdIsNeedCalcSubThreadFont__3RplFv", zero), NAMED("SwkbdCalcSubThreadPredict__3RplFv", zero),
    NAMED("SwkbdCalcSubThreadFont__3RplFv", zero), NAMED("SwkbdIsCoveredWithSubWindow__3RplFv", zero), NAMED("SwkbdInactivateSelectCursor__3RplFv", zero),
    NAMED("SwkbdIsKeyboardTarget__3RplFPQ3_2nn5swkbd14IEventReceiver", one), NAMED("SwkbdIsSelectCursorActive__3RplFv", zero),
    NAMED("SwkbdSetControllerRemo__3RplFQ3_2nn5swkbd14ControllerType", zero), NAMED("SwkbdSetCursorPos__3RplFi", zero), NAMED("SwkbdSetSelectFrom__3RplFi", zero),
    NAMED("SwkbdMuteAllSound__3RplFb", zero), NAMED("SwkbdConfirmUnfixAll__3RplFv", zero), NAMED("SwkbdInitLearnDic__3RplFPv", one), NAMED("SwkbdSetEnableOkButton__3RplFb", zero),
    NAMED("SwkbdSetUserSoundObj__3RplFPQ3_2nn5swkbd9ISoundObj", zero), NAMED("SwkbdSetUserControllerEventObj__3RplFPQ3_2nn5swkbd19IControllerEventObj", zero),
};

struct ErrorArg { b32 kind, screen, pad, hold; bs32 code; b32 rate, text, buttons[2], title; };
struct { bool there = false; u32 count = 0, which = 0; } e;
void ErrEulaAppearError(ErrorArg *a) {
    Said s{wide(a->text), {wide(a->buttons[0]), wide(a->buttons[1])}, a->kind == 3 ? 2u : 1u, a->kind == 0 ? (s32)a->code : 0};
    LOG("[error] the program tells one: %d, \"%s\"\n", (s32)a->code, std::string(s.text.begin(), s.text.end()).c_str());
    e = {true, s.count, g_say ? g_say(s) : 0};
}
void ErrEulaDisappearError() { e = {}; }
u32 ErrEulaGetStateErrorViewer() { return e.there ? 2 : 0; }
u32 ErrEulaIsDecideSelectButtonError() { return e.there; }
u32 ErrEulaIsDecideSelectLeftButtonError() { return e.there && e.count == 2 && !e.which; }
u32 ErrEulaIsDecideSelectRightButtonError() { return e.there && e.count == 2 && e.which; }
u32 ErrEulaGetSelectButtonNumError() { return e.there ? e.which : ~0u; }
const Export k_erreula[] = {
    NAMED("ErrEulaSetVersion__3RplFi", zero), NAMED("ErrEulaCreate__3RplFPUcQ3_2nn7erreula10RegionTypeQ3_2nn7erreula8LangTypeP8FSClient", zero), NAMED("ErrEulaDestroy__3RplFv", zero),
    NAMED("ErrEulaAppearError__3RplFRCQ3_2nn7erreula9AppearArg", ErrEulaAppearError), NAMED("ErrEulaDisappearError__3RplFv", ErrEulaDisappearError),
    NAMED("ErrEulaGetStateErrorViewer__3RplFv", ErrEulaGetStateErrorViewer), NAMED("ErrEulaIsDecideSelectButtonError__3RplFv", ErrEulaIsDecideSelectButtonError),
    NAMED("ErrEulaIsDecideSelectLeftButtonError__3RplFv", ErrEulaIsDecideSelectLeftButtonError), NAMED("ErrEulaIsDecideSelectRightButtonError__3RplFv", ErrEulaIsDecideSelectRightButtonError),
    NAMED("ErrEulaGetSelectButtonNumError__3RplFv", ErrEulaGetSelectButtonNumError), NAMED("ErrEulaCalc__3RplFRCQ3_2nn7erreula14ControllerInfo", zero),
    NAMED("ErrEulaDrawTV__3RplFv", zero), NAMED("ErrEulaDrawDRC__3RplFv", zero), NAMED("ErrEulaChangeLang__3RplFQ3_2nn7erreula8LangType", zero),
    NAMED("ErrEulaIsSelectCursorActive__3RplFv", zero), NAMED("ErrEulaSetControllerRemo__3RplFQ3_2nn7erreula14ControllerType", zero), NAMED("ErrEulaGetResultType__3RplFv", zero),
    NAMED("ErrEulaGetResultCode__3RplFv", zero), NAMED("ErrEulaIsAppearHomeNixSign__3RplFv", zero), NAMED("ErrEulaAppearHomeNixSign__3RplFRCQ3_2nn7erreula14HomeNixSignArg", zero),
    NAMED("ErrEulaDisappearHomeNixSign__3RplFv", zero),
};
const Joins a("swkbd", k_swkbd), b("erreula", k_erreula);
}  // namespace
