// The pace of a program's fields (switch/pace.h) with the Switch 2's screens, which tell of a time only when a picture leaves: one that keeps its own times,
// at sixty or a hundred and twenty; one that waits for each picture; and any of them with one picture too many said to be waiting.
// g++ -std=gnu++20 -O1 -I. tests/pace_2.cpp -o pace_2 && ./pace_2
#ifndef PACE
#define PACE "../switch/pace.h"
#endif
#include PACE

#include <cstdio>
#include <deque>
#include <random>

int main() {
    constexpr double SECOND = 31.25e6, MS = SECOND / 1000;
    struct Screen { const char *name; double hz; bool waits; int extra; double most_ms; };  // (most_ms: from the controllers to the screen, besides the work)
    static const Screen k_screens[] = {{"sixty", 60, false, 0, 6}, {"a hundred and twenty", 120, false, 0, 6}, {"it waits", 60, true, 0, 6}, {"it waits, up to 120", 120, true, 0, 14},
        {"sixty, one too many", 60, false, 1, 70}, {"120, one too many", 120, false, 1, 70}, {"it waits, one too many", 60, true, 1, 70}, {"to 120, one too many", 120, true, 1, 70}};
    bool good = true;
    for (const Screen &k : k_screens) for (const double work : {1.0, 6.0, 12.0}) {
        std::mt19937 dice(1);
        std::normal_distribution<double> bell;
        std::uniform_real_distribution<double> any;
        Pace pace(SECOND);
        pace.may_follow = true;
        double t = 0, taken = -1e9, first = 0;
        std::deque<double> ready, told;  // pictures the screen hasn't taken, and its times that nobody has heard of yet
        const auto takes = [&](double r) {  // each stays a sixtieth, but on one that waits, which has its own shortest time
            if (k.waits) return std::max(r, taken + SECOND / k.hz);
            const double each = SECOND / k.hz;
            return std::ceil(std::max(r + 0.5 * MS, taken + SECOND / 60 - 0.3 * MS) / each) * each;
        };
        const auto until = [&](double now) {
            for (; !ready.empty() && takes(ready.front()) <= now; ready.pop_front()) taken = takes(ready.front()), told.push_back(taken + (0.02 + 0.08 * any(dice)) * MS);
            for (; !told.empty() && told.front() <= now; told.pop_front()) pace.screen((u64)told.front());
        };
        constexpr u32 FROM = 600, TO = 6000;
        for (u32 number = 1; number < TO; number++) {
            until(t);
            if (const u64 at = pace.next(number, (u64)t); at > t) t = at;
            until(t);
            const double began = t, done = t + (work + 0.2 * std::abs(bell(dice))) * MS;
            double sent = done;
            for (until(sent); ready.size() > 1; until(sent)) sent += 0.05 * MS;
            Sent p{};
            p.number = number, p.began = (u64)began, p.sent = (u64)sent, p.ready = p.alone = (u64)(sent + MS), p.chip = (u64)MS, p.blocked = (u64)(sent - done), p.before = ready.size() + k.extra;
            ready.push_back(sent + MS), pace.done(p), t = sent;
            if (number == FROM) first = t, pace.told();
        }
        const double rate = (TO - 1 - FROM) / ((t - first) / SECOND), held = pace.told().held / MS;
        const bool is = rate > 59.5 && rate < 60.5 && (k.extra || held < work + k.most_ms);
        good &= is;
        printf("%-24s %2.0f ms of work: %5.1f a second, %4.1f ms to the screen%s%s\n", k.name, work, rate, held, pace.given_up ? ", by its own clock" : "", is ? "" : "   WRONG");
    }
    return !good;
}
