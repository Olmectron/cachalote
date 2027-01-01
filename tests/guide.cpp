// The drawing of a player's controls (src/front/guide.h), for each controller a program can have and each way of holding one, to be looked at:
// guide FONT FOLDER [KIND [HOLDER [HELD]]] writes FOLDER/KIND-HOLDER.ppm; FONT: 256 letters of 16x16 bits. And its keys, which are checked.
#include "../src/front/guide.h"

using namespace controls;
void log_line(const char *, ...) {}
int main(int n, char **a) {
    static std::vector<u16> font(256 * 16);
    if (n < 3) return puts("guide FONT FOLDER [KIND [HOLDER [HELD]]]"), 2;
    if (FILE *f = fopen(a[1], "rb")) { if (fread(font.data(), 2, font.size(), f) != font.size()) return puts("that font is short"), 2; fclose(f); }
    ui::g_font = font.data(), theme::load("");
    int wrong = 0;
    const auto is = [&](bool ok, const char *what) { if (!ok) wrong++, printf("WRONG: %s\n", what); };
    for (int k = 0; k < KINDS; k++) for (int h = 0; h < 8; h++) {
        if ((n > 3 && atoi(a[3]) != k) || (n > 4 && atoi(a[4]) >= 0 && atoi(a[4]) != h)) continue;
        Options o;
        const bool cartridge = k == N64, cafe = k >= GAMEPAD && !cartridge, wii = !cafe && !cartridge && k != ADVANCE && k != AWAY && k != GAMECUBE;
        if (!cartridge) (cafe ? o.controls.cafe : o.controls.kind)[0] = k;
        Holder by;
        by.has = (Holder::Has)h, by.player = 0, by.moves = true, by.touches = h == Holder::OWN;
        Guide g(o, wii, cafe, by, "The game's name", cartridge);
        is(g.kind() == k || (k == ADVANCE && !k_gba), "the controller");
        const u32 *const px = g.picture(n > 5 ? strtoul(a[5], nullptr, 16) : 0);
        const std::string to = std::string(a[2]) + "/" + std::to_string(k) + "-" + std::to_string(h) + ".ppm";
        if (FILE *f = fopen(to.c_str(), "wb")) {
            fprintf(f, "P6 1280 720 255\n");
            std::vector<u8> rgb;
            for (u32 j = 0; j < 1280 * 720; j++) for (u32 c = 0; c < 24; c += 8) rgb.push_back(px[j] >> c);
            fwrite(rgb.data(), 1, rgb.size(), f), fclose(f);
        }
    }
    // the keys: it's opened with + and - held
    Options o;
    Holder by;
    by.player = 0;
    const auto asked = [&](std::vector<u32> held) {
        Guide g(o, true, false, by, "");
        Input in;
        in.held = PLUS | MINUS;
        for (size_t k = 0; k < held.size(); k++) { in.next(held[k], {}); if (const Guide::Asked r = g.keys(in); r != Guide::STAY) return (int)r + 10 * (int)k; }
        return 0;
    };
    is(asked({PLUS | MINUS, PLUS, 0, 0}) == 0, "letting go of both does nothing");
    is(asked({MINUS, 0, 0, PLUS, PLUS, 0}) == Guide::SETTINGS + 50, "+ by itself goes on");
    is(asked({MINUS, 0, MINUS, MINUS, 0}) == Guide::SETTINGS + 40, "and so does -");
    is(asked({0, PLUS, PLUS | MINUS, 0}) == Guide::BACK + 20 && asked({0, MINUS, PLUS | MINUS, 0}) == Guide::BACK + 20, "both close it");
    is(asked({0, B}) == Guide::BACK + 10, "B closes it");
    is(asked({0, A, 0, X, 0, ZR, 0}) == 0, "others do nothing");
    return printf("%d wrong\n", wrong), wrong;
}
