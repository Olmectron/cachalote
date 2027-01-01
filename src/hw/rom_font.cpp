// The console's own chip has the letters programs write with when they have none of theirs (mostly to say what went wrong). They aren't here: these are
// made with this program's, and put as the chip has them: a header, each letter's width, and one sheet of cells, 2 bits a point, all packed ("Yay0").
#include <algorithm>

#include "system.h"

namespace {
constexpr u32 k_first = 32, k_count = 224, k_cell = 24, k_across = 21, k_side = 512, k_head = 0x120, k_most = 0x3000;

// Where nothing repeats, a byte as it is; where it does, how far back and how much
std::vector<u8> pack(const std::vector<u8> &from) {
    std::vector<u8> links, bytes;
    std::vector<u32> marks;
    std::vector<s32> last(1 << 16, -1), before(from.size(), -1);
    u32 mark = 0, bits = 0;
    const auto note = [&](u32 bit) { mark = mark << 1 | bit; if (++bits == 32) marks.push_back(mark), bits = 0; };
    const auto pass = [&](size_t at) { if (at + 1 < from.size()) { s32 &l = last[from[at] << 8 | from[at + 1]]; before[at] = l, l = (s32)at; } };
    for (size_t at = 0; at < from.size();) {
        const size_t room = std::min<size_t>(0x111, from.size() - at);
        size_t most = 0, back = 0;
        if (room > 2) for (s32 p = last[from[at] << 8 | from[at + 1]], tries = 256; p >= 0 && at - p <= 0x1000 && tries--; p = before[p]) {
            size_t n = 0;
            while (n < room && from[p + n] == from[at + n]) n++;
            if (n > most) most = n, back = at - p;
        }
        if (most < 3) { note(1), bytes.push_back(from[at]), pass(at++); continue; }
        note(0);
        const u32 link = (u32)(back - 1) | (most < 0x12 ? (u32)(most - 2) << 12 : 0);
        links.push_back(link >> 8), links.push_back(link);
        if (most >= 0x12) bytes.push_back(most - 0x12);
        while (most--) pass(at++);
    }
    if (bits) marks.push_back(mark << (32 - bits));
    std::vector<u8> to(16 + 4 * marks.size());
    memcpy(to.data(), "Yay0", 4), put32(&to[4], from.size()), put32(&to[8], to.size()), put32(&to[12], to.size() + links.size());
    for (size_t k = 0; k < marks.size(); k++) put32(&to[16 + 4 * k], marks[k]);
    to.insert(to.end(), links.begin(), links.end()), to.insert(to.end(), bytes.begin(), bytes.end());
    return to;
}
// The chip has the letters of the languages of western Europe, in the order that came to be the usual one. This program's are in that of the oldest PCs, and
// some capitals with an accent aren't among them: those are made of the capital, less tall, and the accent. `Mark`: what goes over a letter, or how it's made
enum Mark : u8 { AS_IS, ACUTE, GRAVE, HAT, TILDE, DOTS, HOOK, BAR, SLASH, ROUND, SMALL, TWO, LOW, DOTTED, EURO };
struct Made { u8 from; Mark mark = AS_IS; };
constexpr Made k_made[128] = {
    {'C', EURO}, {' '}, {','}, {0x9F}, {',', TWO}, {'.', DOTTED}, {'+'}, {0xD8}, {'^'}, {'%'}, {'S', HOOK}, {'<'}, {'O', TWO}, {' '}, {'Z', HOOK}, {' '},          // 80
    {' '}, {'`'}, {'\''}, {'"'}, {'"'}, {0xF9}, {'-'}, {0xC4}, {'~'}, {'T', SMALL}, {'s', HOOK}, {'>'}, {'o', TWO}, {' '}, {'z', HOOK}, {'Y', DOTS},
    {' '}, {0xAD}, {0x9B}, {0x9C}, {0x0F}, {0x9D}, {'|'}, {0x15}, {' ', DOTS}, {'C', ROUND}, {0xA6}, {0xAE}, {0xAA}, {'-'}, {'R', ROUND}, {' ', BAR},             // A0
    {0xF8}, {0xF1}, {'2', SMALL}, {'3', SMALL}, {' ', ACUTE}, {0xE6}, {0x14}, {0xFA}, {',', LOW}, {'1', SMALL}, {0xA7}, {0xAF}, {0xAC}, {0xAB}, {0xAC}, {0xA8},
    {'A', GRAVE}, {'A', ACUTE}, {'A', HAT}, {'A', TILDE}, {'A', DOTS}, {0x8F}, {0x92}, {0x80}, {'E', GRAVE}, {'E', ACUTE}, {'E', HAT}, {'E', DOTS}, {'I', GRAVE}, {'I', ACUTE}, {'I', HAT}, {'I', DOTS},
    {'D', BAR}, {'N', TILDE}, {'O', GRAVE}, {'O', ACUTE}, {'O', HAT}, {'O', TILDE}, {'O', DOTS}, {'x'}, {'O', SLASH}, {'U', GRAVE}, {'U', ACUTE}, {'U', HAT}, {'U', DOTS}, {'Y', ACUTE}, {'b'}, {0xE1},
    {'a', GRAVE}, {'a', ACUTE}, {'a', HAT}, {'a', TILDE}, {'a', DOTS}, {0x86}, {0x91}, {0x87}, {'e', GRAVE}, {'e', ACUTE}, {'e', HAT}, {'e', DOTS}, {'i', GRAVE}, {'i', ACUTE}, {'i', HAT}, {'i', DOTS},  // E0
    {0xEB}, {'n', TILDE}, {'o', GRAVE}, {'o', ACUTE}, {'o', HAT}, {'o', TILDE}, {'o', DOTS}, {0xF6}, {'o', SLASH}, {'u', GRAVE}, {'u', ACUTE}, {'u', HAT}, {'u', DOTS}, {'y', ACUTE}, {'b'}, {'y', DOTS}};
void letter(const u16 *letters, u32 code, u16 *to) {
    const Made m = code < 128 ? Made{(u8)code} : k_made[code - 128];
    const u16 *const g = letters + 16 * m.from;
    std::copy(g, g + 16, to);
    if (code == 127) return void(std::fill(to, to + 16, 0));
    if (m.mark == AS_IS) return;
    u32 all = 0;
    for (u32 y = 0; y < 16; y++) all |= g[y];
    const u32 left = all ? __builtin_clz(all << 16) : 0, right = all ? 16 - __builtin_ctz(all) : 8, middle = (left + right) / 2;
    // (each of theirs is one of 8 by 8 with its points doubled)
    const auto small = [&](u32 c, u32 x, u32 y) { for (u32 j = 0; j < 8; j++) for (u32 i = 0; i < 8; i++) if (letters[16 * c + 2 * j] >> (15 - 2 * i) & 1 && y + j < 16 && x + i < 16) to[y + j] |= 0x8000 >> (x + i); };
    switch (m.mark) {
    case BAR:
        if (m.from == ' ') to[0] = to[1] = 0xFF00;
        else to[6] |= 0xF000 >> left, to[7] |= 0xF000 >> left;
        break;
    case SLASH: for (u32 y = 0, top = m.from == 'o' ? 4 : 0; y < 14; y++) if (y >= top) to[y] |= 0xC000 >> (left + (13 - y) * (right - left - 2) / (13 - top)); break;
    case ROUND: case SMALL:
        std::fill(to, to + 16, 0);
        if (m.mark == ROUND) for (s32 y = 0; y < 16; y++) for (s32 x = 0; x < 16; x++) if (const s32 d = (2 * x - 15) * (2 * x - 15) + (2 * y - 15) * (2 * y - 15); d <= 226 && d > 160) to[y] |= 0x8000 >> x;
        small(m.from, m.mark == ROUND ? 5 : 0, m.mark == ROUND ? 5 : 0);
        if (m.from == 'T') small('M', 8, 0);
        break;
    case TWO:  // two of them in one place, half as wide: an O and an E
        if (m.from == ',') { for (u32 y = 0; y < 16; y++) to[y] |= to[y] >> 6; break; }
        for (u32 y = 0; y < 16; y++) {
            const u16 e = letters[16 * (m.from == 'O' ? 'E' : 'e') + y];
            u16 row = 0;
            for (u32 x = 0; x < 8; x++) row |= (g[y] >> (15 - 2 * x) & 1) << (15 - x) | (e >> (15 - 2 * x) & 1) << (8 - x);
            to[y] = row;
        }
        break;
    case LOW: break;
    case DOTTED: for (u32 y = 0; y < 16; y++) to[y] = g[y] << left, to[y] |= to[y] >> 5 | to[y] >> 10; break;
    case EURO: to[4] |= 0xFC00, to[5] |= 0xFC00, to[8] |= 0xFC00, to[9] |= 0xFC00; break;
    default: {
        static const u8 marks[][3] = {{0x0E, 0x1C, 0x38}, {0x70, 0x38, 0x1C}, {0x18, 0x3C, 0x66}, {0x76, 0xDC, 0}, {0x66, 0x66, 0}, {0x66, 0x3C, 0x18}};
        if (m.from >= 'A' && m.from <= 'Z') {
            static const u8 rows[] = {0, 1, 2, 4, 6, 7, 8, 10, 11, 12, 13};  // (both of each bar's)
            for (u32 y = 0; y < 16; y++) to[y] = y < 4 || y > 14 ? 0 : g[rows[y - 4]];
        }
        else std::fill(to, to + 4, 0);  // (an i's dot)
        const s32 at = (s32)middle - 4;
        for (u32 y = 0; y < 3; y++) to[y] |= at > 0 ? marks[m.mark - 1][y] << 8 >> at : marks[m.mark - 1][y] << 8 << -at;
    }
    }
}
}  // namespace

// The chip's letters are narrow for their cells of 24, a small one some 12 wide: programs that write their stories' words with them count on a line of forty
// having room on the screen. So these are as wide as they're in cells of 16, and a bit taller than there.
// Most programs take a letter from its cell's left side on, as wide as it says it is. Some add half that width first, and then what their own cells of 16
// have to spare, half on each side: 8 points in all, whatever the letter. For those each one is 9 from the left, and no more than 14 wide
std::vector<u8> rom_font(const u16 *letters, bool further) {
    std::vector<u8> f(k_head + k_side * k_side / 4);
    const auto w = [&](u32 at, u16 v) { put16(&f[at], v); };
    w(2, k_first), w(4, k_first + k_count - 1), w(6, '?'), w(8, 20), w(10, 4), w(12, k_cell), w(14, k_cell), w(16, k_cell), w(18, k_cell);
    put32(&f[20], k_side * k_side / 2), w(26, k_across), w(28, k_across), w(30, k_side), w(32, k_side), w(34, 0x30);
    put32(&f[36], k_head), put32(&f[40], k_side * k_side / 2);
    for (u32 k = 0; k < 4; k++) f[44 + k] = k * 0x55;  // (how bright each of the four levels is: both halves of it, for a point on the left or the right)
    for (u32 k = 0; k < k_count; k++) {
        u16 g[16];
        letter(letters, k_first + k, g);
        u32 all = 0;
        for (u32 j = 0; j < 16; j++) all |= g[j];
        const s32 left = all ? __builtin_clz(all << 16) : 0, right = all ? 16 - __builtin_ctz(all) : 6;
        // Each point is looked at in 16 places. There it's lit if half of what's near is: its corners come out round and its steps
        // slanted, while straight sides stay where they are (theirs are letters of 8 by 8, and a program may write large with them). What's made with
        // single points, as an accent, would be lost so: for that it's what's nearer
        constexpr s32 fine = 6, most = 16 * fine, rim = 7;
        static u16 sums[2][most + 2 * rim + 1][most + 2 * rim + 1];  // (of all above and to the left; there's nothing for `rim` places around)
        u16 single[16];
        for (u32 j = 0; j < 16; j++) {
            const u16 both = g[j] & g[j ^ 1];
            single[j] = g[j] & ~((both & both << 1 & 0xAAAA) * 3 >> 1);
        }
        for (s32 w = 0; w < 2; w++) for (s32 y = 0; y < most + 2 * rim; y++) for (s32 x = 0, row = 0; x < most + 2 * rim; x++) {
            const s32 i = x - rim, j = y - rim;
            row += i >= 0 && j >= 0 && i < most && j < most && (w ? single : g)[j / fine] >> (15 - i / fine) & 1, sums[w][y + 1][x + 1] = sums[w][y][x + 1] + row;
        }
        const s32 from = further ? 9 : 0, wide = std::min(right - left, further ? 14 : 16);
        f[0x30 + k] = wide + 2;
        const auto half = [&](s32 w, s32 near, s32 x, s32 y) {
            const auto &sum = sums[w];
            const s32 side = 2 * near + 1;
            x += rim - near, y += rim - near;
            return sum[y + side][x + side] - sum[y][x + side] - sum[y + side][x] + sum[y][x] > side * side / 2;
        };
        const auto lit = [&](s32 x, s32 y) { return y >= 0 && y < most && x >= left * fine && x < right * fine && (half(0, rim, x, y) || half(1, 2, x, y)); };
        for (u32 y = 0; y < k_cell; y++) for (s32 x = from; x < from + wide; x++) {
            u32 in = 0;
            for (s32 s = 0; s < 16; s++) in += lit(left * fine + (8 * (x - from) + 2 * (s & 3) + 1) * (right - left) * fine / (8 * wide), (8 * ((s32)y - 3) + 2 * (s >> 2) + 1) * fine / 10);
            const u32 px = k % k_across * k_cell + x, py = k / k_across * k_cell + y;
            // tiles of 8 by 8
            const u32 at = (py / 8 * (k_side / 8) + px / 8) * 64 + py % 8 * 8 + px % 8;
            f[k_head + at / 4] |= (in * 3 + 8) / 16 << (6 - 2 * (at & 3));
        }
    }
    std::vector<u8> p = pack(f);
    LOG("[font] letters of our own%s: %zu bytes of %u\n", further ? ", for a program that adds half their width" : "", p.size(), k_most);
    if (p.size() > k_most) p.clear();
    return p;
}
