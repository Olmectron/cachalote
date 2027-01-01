// The pictures in between and the pace together (src/gx/between.h, switch/pace.h), with a program, a painter, a chip and a screen made up here: a thing
// that goes along at a steady speed, where it's seen at each of the screen's times, and how far that is from where it should be.
// g++ -std=gnu++20 -O1 -g -w tests/smooth.cpp and all of the PC build's objects but its main (tests/run.sh's folder has them)
#include "../src/gx/between.h"
#include "../switch/pace.h"
#include <cstdarg>
#include <map>
#include <random>
void log_line(const char *, ...) {}
void code_flush(Code &, u32, u32) {}
void plat_window() {}
u8 *plat_memory() { return nullptr; }
void plat_worker_starts() {}
void plat_slow_starts() {}
void plat_reader_starts() {}
void plat_joy_starts() {}
void plat_share_starts() {}
void plat_link_starts(bool) {}
void plat_pause() {}
void plat_code_memory(Code &) {}

static Uniforms at(float x) {
    Uniforms u{};
    u.proj[3][2] = -1;
    float (*m)[4] = u.mtx;
    m[0][0] = m[1][1] = m[2][2] = 1, m[0][3] = x, m[2][3] = -1e6;
    return u;
}
static std::unique_ptr<Packet> picture(u32 to, float x) {
    auto p = std::make_unique<Packet>();
    p->keys.push_back({1, {7}});
    p->ops.push_back({Op::BIND, 0}), p->binds.push_back({0, 1, 0, 0, false, false});
    Draw d{};
    d.mask = V_POS, d.vb_size = 36, d.ib_count = 3, d.key[1] = -1;
    memset(p->vb.add(36), 0, 36), memset(p->ib.add(3), 0, 6);
    p->uniforms.push_back(at(x)), p->ops.push_back({Op::DRAW, 0}), p->draws.push_back(d);
    Copied c{};
    c.to = to, c.clear = c.clear_depth = true, c.shown = true;
    p->ops.push_back({Op::COPY, 0}), p->copies.push_back(c);
    return p;
}
struct Case {
    const char *name;
    double hz, work, paint, chip;     // milliseconds: of each field, of each picture
    u32 every;                        // fields for each picture
    u32 one_in; double more;          // one field in so many takes this much more
    u32 lost_in;                      // one picture in so many is a field later than the others (the program says so itself)
    double most_off; int most_again;  // allowed: of the program's fields, the mean between where it was and where it should have been; and so many times with the same again, in 100 seconds
    double waves = 0;                 // the work goes up and down by so much, in turns of eight seconds
    double sleeps = 0;                // a load of so many ms each 1500 fields
    bool fifty = false;               // its fields are fifty a second, by its own clock
    bool plain = false;               // without any in between, to compare
    u32 limit = 0;                    // Pace::limit
    bool uneven = false;              // all its work is in the fields that draw, and next to none in the others
    u32 most_turns = 400;             // allowed: from having them to not having them, or back (each one that fills a gap is two)
    double breathes = 0;              // the chip's goes up and down by so much, in turns of six seconds: another view
    bool asks = false;                // it looks at what it has drawn: once a picture it waits until all that was sent is painted
    double most_lost = 9999;          // allowed: fields that begin late, of those that have time for all, in 100 seconds
};
static const Case k_cases[] = {
    {"sixty", 60, 9, 4, 6, 1, 0, 0, 0, 0.05, 5}, {"thirty, without", 60, 9, 4, 6, 2, 0, 0, 0, 1, 9999, 0, 0, false, true}, {"thirty", 60, 9, 4, 6, 2, 0, 0, 0, 0.05, 10}, {"twenty", 60, 9, 4, 6, 3, 0, 0, 0, 0.05, 20},
    {"thirty, much work", 60, 13, 5, 12, 2, 0, 0, 0, 0.1, 30},
    {"sixty at 120", 120, 9, 3, 3, 1, 0, 0, 0, 0.05, 30}, {"thirty at 120", 120, 9, 3, 3, 2, 0, 0, 0, 0.05, 30}, {"sixty at 120, no room for more", 120, 9, 5, 13, 1, 0, 0, 0, 1, 9999},
    {"loses one now and then, without", 60, 9, 4, 6, 1, 0, 0, 40, 1, 9999, 0, 0, false, true}, {"loses one now and then", 60, 9, 4, 6, 1, 0, 0, 40, 0.1, 20}, {"thirty, loses one", 60, 9, 4, 6, 2, 0, 0, 40, 0.15, 60},
    {"a dear field now and then, without", 60, 9, 4, 6, 1, 45, 16, 0, 1, 9999, 0, 0, false, true}, {"a dear field now and then", 60, 9, 4, 6, 1, 45, 16, 0, 0.1, 30},
    {"now and then too slow, without", 60, 15, 4, 6, 1, 0, 0, 0, 1, 9999, 4, 0, false, true}, {"now and then too slow", 60, 15, 4, 6, 1, 0, 0, 0, 0.15, 60, 4},
    {"too slow, without", 60, 19, 4, 6, 1, 0, 0, 0, 1, 9999, 0, 0, false, true}, {"too slow", 60, 19, 4, 6, 1, 0, 0, 0, 0.12, 60}, {"slower", 60, 21, 4, 6, 1, 0, 0, 0, 0.12, 60}, {"and slower", 60, 25, 4, 6, 1, 0, 0, 0, 0.12, 60},
    {"at half its speed", 60, 33.4, 4, 6, 1, 0, 0, 0, 0.12, 60}, {"thirty, too slow", 60, 20, 4, 6, 2, 0, 0, 0, 0.12, 60}, {"too slow at 120", 120, 20, 3, 3, 1, 0, 0, 0, 0.12, 200},
    {"thirty at 120, up to sixty", 120, 9, 3, 3, 2, 0, 0, 0, 0.27, 6050, 0, 0, false, false, 1}, {"too slow at 120, up to sixty", 120, 20, 3, 3, 1, 0, 0, 0, 0.32, 7400, 0, 0, false, false, 1},
    {"fifty", 60, 9, 4, 6, 1, 0, 0, 0, 0.05, 20, 0, 0, true}, {"fifty, and painting them is dear", 60, 9, 12, 9, 1, 0, 0, 0, 0.3, 1200, 0, 0, true}, {"fifty, for one and for two by turns", 60, 9, 4, 6, 1, 0, 0, 2, 0.5, 20, 0, 0, true, false, 0, false, 9999},
    {"fifty, by turns, without", 60, 9, 11, 9, 1, 0, 0, 2, 1, 9999, 0, 0, true, true}, {"fifty, by turns, and dear", 60, 9, 11, 9, 1, 0, 0, 2, 0.5, 1200, 0, 0, true, false, 0, false, 9999},
    {"fifty, and it stops now and then", 60, 9, 11, 9, 1, 700, 180, 2, 0.55, 2500, 0, 0, true, false, 0, false, 9999, 0, false, 100}, {"twenty-five", 60, 9, 4, 6, 2, 0, 0, 0, 0.05, 20, 0, 0, true},
    {"thirty, all in one field", 60, 10, 5, 6, 2, 0, 0, 0, 0.1, 30, 0, 0, false, false, 1, true}, {"and the chip with much to do", 60, 10, 10, 12.6, 2, 0, 0, 0, 0.1, 30, 0, 0, false, false, 1, true},
    {"and now more, now less", 60, 10, 10, 13, 2, 0, 0, 0, 0.5, 2760, 0, 0, false, false, 1, true, 12, 3}, {"about as much as there's time for", 60, 10, 8, 14.5, 2, 0, 0, 0, 0.5, 2760, 0, 0, false, false, 1, true, 12, 1.5},
    {"a heavy one, without", 60, 10, 10, 13, 2, 0, 0, 0, 1, 9999, 0, 0, false, true, 1, true, 200, 3}, {"a heavy one, its work too", 60, 10, 10, 13, 2, 0, 0, 0, 0.5, 2760, 3, 0, false, false, 1, true, 12, 3},
    {"thirty, and it looks at it", 60, 9, 9.6, 9.5, 2, 0, 0, 0, 0.1, 30, 0.7, 0, false, false, 1, true, 12, 0.7, true, 60}, {"with more to do now and then", 60, 9, 9.6, 9.5, 2, 75, 4, 0, 0.1, 160, 0.7, 0, false, false, 1, true, 12, 0.7, true, 160},
    {"loads", 60, 9, 4, 6, 1, 0, 0, 0, 0.05, 400, 0, 300}, {"thirty with loads", 60, 9, 4, 6, 2, 0, 0, 0, 0.05, 400, 0, 300},
};
int main(int n_args, char **args) {
    constexpr double SECOND = 19.2e6, MS = SECOND / 1000;
    const bool tell = n_args > 1;  // NAME [FIELD]: one of them, and forty fields of it as they went
    const u32 first = n_args > 2 ? atoi(args[2]) : 3000;
    bool good = true;
    for (const Case &c : k_cases) {
        if (tell && strcmp(c.name, args[1])) continue;
        for (u32 seed = 1; seed <= (tell ? 1 : 4); seed++) {
        std::mt19937 dice(tell && n_args > 3 ? atoi(args[3]) : seed);
        std::normal_distribution<double> bell;
        std::uniform_real_distribution<double> any;
        Pace pace(SECOND);
        pace.fills = !c.plain, pace.limit = c.limit;
        Between b;
        if (c.fifty) b.field_ns = 2e7;
        const double each = SECOND / c.hz, field = SECOND / 60;
        double painter = 0, chip = 0, t = 0, lag = 0, last_began = 0, held = 0, painted_ms = 0, worked = 0;
        bool telling = false, has = false;
        u32 turns = 0;  // from having them to not having them, or back
        b.wants = [&](u32 fields) {
            const Wish w = pace.wish(painter, fields);
            if (telling) printf("      in %u: at %.2f, %.2f each, %s\n", fields, w.at, w.each, w.steady ? "steady" : "free");
            return w;
        };
        struct Waiting { double ready, sent, x; };
        std::deque<Waiting> waiting;
        std::map<u32, double> where;
        long time = 0, told = 0;
        const auto when = [&](long k) { return k * each + 5 * MS; };
        std::vector<double> seen;  // at each of the screen's times
        const auto screen_until = [&](double now) {
            for (; when(time) <= now; time++) {
                if (!waiting.empty() && std::max(waiting.front().ready, waiting.front().sent) <= when(time)) seen.push_back(waiting.front().x), waiting.pop_front();
                else seen.push_back(seen.empty() ? 0 : seen.back());
            }
        };
        const auto tell_until = [&](double now) { for (; when(told) + 0.1 * MS <= now; told++) if (any(dice) > 0.002) pace.screen(when(told) + any(dice) * 0.1 * MS); };
        u32 to = 0x1000, latest = 0, until = c.every, n = 0;
        const u32 screens = c.plain ? 3 : getenv("SCREENS") ? atoi(getenv("SCREENS")) : 4;
        u32 made_by_now = 0;
        double began_at = 0;
        double lasted = c.chip * MS, kinds[2]{0.5 * MS, c.chip * MS};
        for (u32 k = 1; k < 6600; k++) {
            tell_until(t), telling = tell && k > first && k < first + 40;
            if (c.fifty) { if (t < k * SECOND / 50) t = k * SECOND / 50; pace.by_itself = true, pace.by_clock(SECOND / 50, c.work * MS); }
            else if (const u64 at = pace.next(k, t, held); at > t) t = at;
            tell_until(t);
            const double chip_takes = c.chip + c.breathes * std::sin(k * 6.283 / 360);
            if (k == 1200) began_at = t;
            const double began = t, much = (!c.uneven ? c.work : until == 1 ? c.work * c.every - 1 : 1) + 0.3 * bell(dice) + c.waves * std::sin(k * 6.283 / 480) + (c.one_in && k % c.one_in == 0 ? c.more : 0) + (c.sleeps && k % 1500 == 0 ? c.sleeps : 0);
            held = std::max(0.0, painter - field - t);
            if (c.asks && until == 1) held = std::max(held, painter - t);
            const double done = t + held + much * MS;
            std::unique_ptr<Packet> p;
            const bool draws = !--until;
            double mine = 0.5 * MS, first_given = 0;  // the chip's work for this field, and when it began to have it
            painter = std::max(painter, (began + done) / 2);
            if (last_began) lag = std::clamp(lag * 0.97 + began - last_began - field, 0.0, 4 * field);
            b.late = lag > field / 2, last_began = began;
            if (draws) {
                n++, until = c.every + (c.lost_in && n % c.lost_in == 0);
                to ^= 0x3000, p = picture(to, k);
                b.before(*p);
                for (const Moved &m : p->moves) std::swap(where[m.from], where[m.to]);
                first_given = painter + c.paint * MS / 2;
                const auto work = [&] { mine += chip_takes * MS, painter += c.paint * MS, painted_ms += c.paint, chip = std::max(chip, painter - c.paint * MS / 2) + chip_takes * MS, worked += chip_takes; };
                where[to] = k, work(), painter = std::max(painter, done);
                if (!c.plain) b.after(std::move(p), [&](const Packet &q) { where[q.copies[0].to] = q.uniforms.back().mtx[0][3], work(); });
                if (!c.plain && k > 1200) { const bool now = b.made != made_by_now; turns += now != has, has = now; }
                made_by_now = b.made;
                latest = to;
            }
            p = std::make_unique<Packet>();
            painter = std::max(painter, done + 0.2 * MS);
            p->ops.push_back({Op::SHOW, 0}), p->shown.push_back({.addr = latest, .copy = true}), p->shown[0].number = k, p->shown[0].began = c.fifty ? 0 : began;
            if (!c.plain) b.before(*p);
            for (const Op &o : p->ops) if (o.kind == Op::SHOW) {
                const Shown &s = p->shown[o.at];
                const double from = painter;
                for (screen_until(painter); waiting.size() + 2 > screens; screen_until(painter)) painter = std::max(when(time), painter + 0.01 * MS);
                const double stood = painter - from;
                b.stood(stood / MS * 1e6);
                painter += 0.15 * MS, chip = std::max(chip, painter) + 0.5 * MS, worked += 0.5, tell_until(painter);
                const u32 before = waiting.size();
                waiting.push_back({chip, painter, where[s.addr]});
                if (telling) printf("  field %u: %08x at %.2f (%u at once), %u before; began %.2f, sent %.2f, ready %.2f\n", k, s.addr, where[s.addr], s.items, before, began / each, painter / each, chip / each);
                if (s.began || s.items) kinds[draws] = mine, lasted = (kinds[0] * (c.every - 1) + kinds[1]) / c.every, pace.done({s.number, s.began, (u64)painter, (u64)chip, (u64)std::max(painter - stood + 0.5 * MS, first_given + mine), (u64)lasted, (u64)stood, before, c.every == 1, (u64)mine, s.items});
            }
            if (!c.plain) b.after(std::move(p), [](const Packet &) {});
            b.spent(painter / MS * 1e6, worked * 1e6, painted_ms * 1e6);
            t = done;
        }
        // The best straight line is the speed of each second: how far each is from it, and how often it's the same again
        double off = 0;
        long again = 0, many = 0;
        const u32 window = c.hz / 2;
        for (size_t k = 1200; k + window < seen.size(); k += window) {
            double sx = 0, sy = 0, xx = 0, xy = 0;
            for (u32 i = 0; i < window; i++) sx += i, sy += seen[k + i], xx += (double)i * i, xy += i * seen[k + i];
            const double a = (window * xy - sx * sy) / (window * xx - sx * sx), o = (sy - a * sx) / window;
            for (u32 i = 0; i < window; i++) off += std::abs(seen[k + i] - o - a * i), again += seen[k + i] == seen[k + i - 1], many++;
        }
        off /= many;
        const double lost = (t - began_at) / (c.fifty ? SECOND / 50 : field) - 5400;  // (of the last ninety seconds)
        const bool is = off <= c.most_off && again <= c.most_again && turns <= c.most_turns && lost <= c.most_lost;
        good &= is;
        if (is && seed > 1) continue;
        const Pace::Told says = pace.told();
        printf("%-36s %.3f off; %4ld the same again of %ld; %u made, %u not, %u filled, room for %u, %u turns; %.1f fields a second; %.1f ms to the screen%s\n", seed > 1 ? "  again" : c.name, off, again, many, b.made, b.refused, b.filled, b.room, turns, 6600 / (t / SECOND), says.held / MS, is ? "" : "   WRONG");
        }
    }
    return !good;
}
