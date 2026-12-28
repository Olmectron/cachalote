// The pace of a program's fields (switch/pace.h), with a screen, a painter and a chip made up here: how long goes from the controllers being read to the
// picture's place on the screen, and how many times the screen has to show one again.  g++ -std=gnu++20 -O1 -I. tests/pace.cpp -o pace && ./pace
#ifndef PACE
#define PACE "../switch/pace.h"
#endif
#include PACE

#include <cmath>
#include <cstdio>
#include <deque>
#include <random>
#include <vector>

struct Case {
    const char *name;
    double hz, work, wavers, paint, chip;  // milliseconds, but for the first
    int every; double more;                // each so many fields there's this much more work
    double sooner;                         // the screen takes a picture that's there this long before the time it says
    double most_ms; int most_again;        // what's allowed. 0: fields begin as soon as they can, to compare
    double slow = 0;                       // and this much more, and less, in turns of four seconds
    double tail = 0;                       // one in 25 takes longer, by this much in the middle: many by little, few by much
    int rests = 0;                         // so many fields of each three times as many with half the work: a pause, a menu
};
static const Case k_cases[] = {
    {"light, as soon as it can", 60, 4, 0.5, 2, 2, 0, 0, 0, 0, 0}, {"light", 60, 4, 0.5, 2, 2, 0, 0, 0, 10, 0}, {"light, a hasty screen", 60, 4, 0.5, 2, 2, 0, 0, 2, 11, 10},
    {"middling", 60, 9, 1.5, 5, 6, 0, 0, 0, 21, 10}, {"heavy, as soon as it can", 60, 14, 1.5, 9, 12, 0, 0, 0, 0, 0}, {"heavy", 60, 14, 1.5, 9, 12, 0, 0, 0, 31, 10},
    {"one in 120 is dear", 60, 6, 0.5, 3, 3, 120, 14, 0, 26, 10}, {"loads", 60, 6, 0.5, 3, 3, 600, 200, 0, 13, 230}, {"59.94", 59.94, 6, 0.5, 3, 3, 0, 0, 0, 13, 0},
    {"120", 120, 6, 0.5, 3, 3, 0, 0, 0, 13, 0}, {"every other is dear", 60, 6, 0, 3, 3, 2, 6, 0, 18, 0},
    {"full, as soon as it can", 60, 15.6, 0.5, 9, 12, 0, 0, 0, 0, 0, 1.5}, {"full", 60, 15.6, 0.5, 9, 12, 0, 0, 0, 60, 10, 1.5}, {"full, in long turns", 60, 15.8, 1, 9, 12, 40, 6, 0, 60, 12, 1},
    {"too much, as soon as it can", 60, 19, 0.5, 9, 10, 0, 0, 0, 0, 0}, {"too much", 60, 19, 0.5, 9, 10, 0, 0, 0, 60, 1700},
    {"too much for the chip, as soon as it can", 60, 4, 0.5, 3, 31, 0, 0, 0, 0, 0}, {"too much for the chip", 60, 4, 0.5, 3, 31, 0, 0, 0, 60, 9900}, {"nearly", 60, 4, 0.5, 3, 15.6, 0, 0, 0, 30, 20},
    {"a fight", 60, 11.5, 0.5, 5.5, 7.5, 0, 0, 0, 30, 8, 0.5, 1.5}, {"a fight with pauses", 60, 11.5, 0.5, 5.5, 7.5, 0, 0, 0, 30, 8, 0.5, 1.5, 700},
    {"a fight with loads", 60, 11.5, 0.5, 5.5, 7.5, 1500, 16, 0, 36, 16, 0.5, 1.5}, {"menus", 60, 4, 0.3, 2, 3, 700, 14, 0, 13, 20},
    {"a light one with a tail", 60, 5, 0.4, 2.5, 4, 0, 0, 0, 18, 8, 0.5, 1.5},
};
int main() {
    constexpr double SECOND = 19.2e6, MS = SECOND / 1000;
    bool good = true;
    for (const Case &c : k_cases) {
        std::mt19937 dice(1);
        std::normal_distribution<double> bell;
        std::uniform_real_distribution<double> any;
        std::exponential_distribution<double> long_one(1);
        Pace pace(SECOND);
        const double each = SECOND / c.hz;
        struct Waiting { u32 number; double began, ready, sent; };
        std::deque<Waiting> waiting;  // for the screen, which has one more
        double t = 0, painter = 0, chip = 0, held = 0, worst = 0;
        long time = 0, told = 0, last = -1;
        int seen = 0, again = 0;
        const auto when = [&](long k) { return k * each + 5 * MS; };
        const auto screen_until = [&](double now) {
            for (; when(time) <= now; time++) if (!waiting.empty()) if (const Waiting w = waiting.front(); std::max(w.ready, w.sent) <= when(time) - c.sooner * MS) {
                if (w.number > 600) held += when(time) - w.began, worst = std::max(worst, when(time) - w.began), seen++, again += last >= 0 ? time - last - (c.hz > 100 ? 2 : 1) : 0, last = time;
                waiting.pop_front();
            }
        };
        const auto tell_until = [&](double now) { for (; when(told) + 0.1 * MS <= now; told++) if (any(dice) > 0.002) pace.screen(when(told) + any(dice) * 0.1 * MS); };
        for (u32 number = 1; number < 12000; number++) {
            const double much = c.rests && number / c.rests % 3 == 2 ? 0.5 : 1;
            tell_until(t);
            if (const u64 at = c.most_ms ? pace.next(number, t) : 0; at > t) t = at;
            tell_until(t);
            const double began = t, stood = std::max(t, painter - each), done = stood + MS * (std::max(0.5, much * c.work + c.wavers * bell(dice) + c.slow * std::sin(number * 6.283 / 240) + (c.tail && any(dice) < 0.04 ? c.tail * long_one(dice) : 0)) + (c.every && number % c.every == 0 ? c.more : 0));
            // the painter begins halfway, needs one of three places to paint on, and can't end before the program
            const double from = std::max((began + done) / 2, painter);
            double got = from;
            for (screen_until(got); waiting.size() > 1; screen_until(got)) got = std::max(when(time), got + 0.01 * MS);
            painter = std::max(got + much * c.paint * MS, done + 0.3 * MS), chip = std::max(painter - c.paint * MS / 2, chip) + c.chip * MS;
            screen_until(painter), tell_until(painter);
            const u32 before = waiting.size();
            waiting.push_back({number, began, chip, painter});
            pace.done({number, (u64)began, (u64)painter, (u64)std::max(chip, painter), (u64)std::max(painter + c.chip * MS / 2, painter - c.paint * MS / 2 + c.chip * MS), (u64)(c.chip * MS), (u64)(got - from + (stood - began)), before});
            t = done;
        }
        const Pace::Told says = pace.told();
        const bool is = !c.most_ms || (held / seen < c.most_ms * MS && again <= c.most_again && std::abs(says.held - held / seen) < 3 * MS);
        good &= is;
        printf("%-26s %5.1f ms to the screen, %5.1f the worst; %3d shown again; it says %5.1f%s\n", c.name, held / seen / MS, worst / MS, again, says.held / MS, is ? "" : "   WRONG");
    }
    return !good;
}
