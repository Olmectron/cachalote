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

// A film's, thirty pictures a second of which each needs another time: measured, in hundredths of a field
static const unsigned char k_film[] = {172,86,92,17,167,20,149,18,170,82,163,61,78,12,165,18,152,19,170,87,166,70,78,14,165,18,150,18,175,85,165,86,87,15,165,20,150,19,173,87,164,62,78,12,164,18,153,20,172,83,164,66,79,14,165,19,149,19,172,87,169,86,91,13,165,20,149,19,170,85,164,62,77,11,164,20,149,20,169,87,160,74,78,13,166,21,146,18,171,85,163,88,88,11,165,21,152,19,170,83,162,69,79,12,164,18,151,19,171,83,159,54,78,11,162,20,145,19,176,89,176,86,95,15,167,21,148,19,170,83,164,66,77,12,163,18,149,20,169,85,164,58,80,12,160,18,147,19,172,86,163,88,90,15,163,20,146,18,168,86,158,61,77,12,161,18,148,18,169,83,161,66,81,11,162,18,147,19,173,86,169,84,94,17,163,19,145,18,169,83,159,60,78,11,162,19,150,20,166,87,160,63,79,11,162,18,145,19,173,84,163,87,91,13,163,20,145,18,166,85,161,58,76,11,161,18,146,20,165,84,159,85,90,14,158,21,154,20,170,87,169,75,77,12,163,20,153,19,164,82,161,86,82,11,156,35,154,23,167,86,155,84,103,12,164,43,151,18,164,82,158,73,76,12,164,37,162,31,166,86,155,82,89,14,160,33,157,23,165,83,160,87,110,11,160,28,162,25,166,84,165,84,106,13,161,29,155,85,159,82,155,40,78,10,149,84,148,20,79,11,153,82,154,66,78,10,153,86,159,82,90,17,158,84,157,87,104,13,165,88,157,80,80,13,160,82,157,80,77,11,155,85,167,19,79,12,164,83,136,20};
struct Case {
    const char *name;
    double hz, work, wavers, paint, chip;  // milliseconds, but for the first
    int every; double more;                // each so many fields there's this much more work
    double sooner;                         // the screen takes a picture that's there this long before the time it says
    double most_ms; int most_again;        // what's allowed. 0: fields begin as soon as they can, to compare
    double slow = 0;                       // and this much more, and less, in turns of four seconds
    double tail = 0;                       // one in 25 takes longer, by this much in the middle: many by little, few by much
    int rests = 0;                         // so many fields of each three times as many with half the work: a pause, a menu
    double cheap = 0, cheap_chip = 0;      // a program that draws thirty a second: the work and the chip's time of every other field, which only shows it again
    bool film = false;                     // the work is a film's
};
static const Case k_cases[] = {
    {"light, as soon as it can", 60, 4, 0.5, 2, 2, 0, 0, 0, 0, 0}, {"light", 60, 4, 0.5, 2, 2, 0, 0, 0, 10, 0}, {"light, a hasty screen", 60, 4, 0.5, 2, 2, 0, 0, 2, 11, 10},
    {"middling", 60, 9, 1.5, 5, 6, 0, 0, 0, 21, 10}, {"heavy, as soon as it can", 60, 14, 1.5, 9, 12, 0, 0, 0, 0, 0}, {"heavy", 60, 14, 1.5, 9, 12, 0, 0, 0, 31, 10},
    {"one in 120 is dear", 60, 6, 0.5, 3, 3, 120, 14, 0, 26, 10}, {"loads", 60, 6, 0.5, 3, 3, 600, 200, 0, 13, 230}, {"59.94", 59.94, 6, 0.5, 3, 3, 0, 0, 0, 13, 0},
    {"120", 120, 6, 0.5, 3, 3, 0, 0, 0, 13, 0}, {"every other is dear", 60, 6, 0, 3, 3, 2, 6, 0, 18, 0},
    {"full, as soon as it can", 60, 15.6, 0.5, 9, 12, 0, 0, 0, 0, 0, 1.5}, {"full", 60, 15.6, 0.5, 9, 12, 0, 0, 0, 60, 10, 1.5}, {"full, in long turns", 60, 15.8, 1, 9, 12, 40, 6, 0, 60, 12, 1},
    {"too much, as soon as it can", 60, 19, 0.5, 9, 10, 0, 0, 0, 0, 0}, {"too much", 60, 19, 0.5, 9, 10, 0, 0, 0, 60, 1700},
    {"too much for the chip, as soon as it can", 60, 4, 0.5, 3, 31, 0, 0, 0, 0, 0}, {"too much for the chip", 60, 4, 0.5, 3, 31, 0, 0, 0, 60, 9900}, {"nearly", 60, 4, 0.5, 3, 15.6, 0, 0, 0, 30, 20},
    {"a bit too much for it", 60, 9, 0.5, 4, 16.9, 0, 0, 0, 60, 260}, {"more", 60, 9, 0.5, 4, 17.3, 0, 0, 0, 60, 560}, {"and more", 60, 9, 0.5, 4, 18, 0, 0, 0, 60, 1000},
    {"a tenth too much", 60, 9, 0.5, 4, 18.7, 0, 0, 0, 60, 1500}, {"a fifth", 60, 9, 0.5, 4, 20, 0, 0, 0, 60, 2400}, {"a third", 60, 9, 0.5, 4, 22.2, 0, 0, 0, 60, 3900},
    {"a fight", 60, 11.5, 0.5, 5.5, 7.5, 0, 0, 0, 30, 8, 0.5, 1.5}, {"a fight with pauses", 60, 11.5, 0.5, 5.5, 7.5, 0, 0, 0, 30, 8, 0.5, 1.5, 700},
    {"a fight with loads", 60, 11.5, 0.5, 5.5, 7.5, 1500, 16, 0, 36, 16, 0.5, 1.5}, {"menus", 60, 4, 0.3, 2, 3, 700, 14, 0, 13, 20},
    {"thirty a second", 60, 12, 0.4, 5, 10, 0, 0, 0, 40, 10, 0, 0, 0, 3, 1}, {"thirty, most of the chip", 60, 12, 0.4, 5, 26, 0, 0, 0, 60, 60, 0, 0, 0, 3, 1},
    {"thirty, nearly all of it", 60, 12, 0.4, 5, 30, 0, 0, 0, 60, 120, 0, 0, 0, 3, 1}, {"thirty, all but a bit", 60, 19, 0.6, 5, 32, 0, 0, 0, 60, 120, 0, 0, 0, 1, 0.8},
    {"thirty, too much for the chip", 60, 12, 0.4, 5, 34, 0, 0, 0, 80, 900, 0, 0, 0, 3, 1},
    {"thirty, much work", 60, 28, 0.6, 8, 8, 0, 0, 0, 60, 60, 0, 0, 0, 2.6, 1}, {"thirty, too much work", 60, 33, 0.6, 8, 8, 0, 0, 0, 70, 1000, 0, 0, 0, 2.6, 1},
    {"thirty, more", 60, 36, 0.6, 8, 8, 0, 0, 0, 70, 1900, 0, 0, 0, 2.6, 1}, {"thirty, work and chip", 60, 24, 0.6, 9, 26, 0, 0, 0, 80, 100, 0, 0, 0, 3, 1},
    {"a light one with a tail", 60, 5, 0.4, 2.5, 4, 0, 0, 0, 18, 8, 0.5, 1.5},
    {"a film, as soon as it can", 60, 0, 0, 1, 1.5, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, true}, {"a film", 60, 0, 0, 1, 1.5, 0, 0, 0, 80, 60, 0, 0, 0, 0, 0, true},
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
            const bool cheap = c.cheap && number % 2;
            const double each_work = c.film ? k_film[number % sizeof(k_film)] / 6.0 : cheap ? c.cheap : c.work, each_chip = cheap ? c.cheap_chip : c.chip, each_paint = cheap ? 0.4 : c.paint;
            const double much = c.rests && number / c.rests % 3 == 2 ? 0.5 : 1;
            tell_until(t);
            if (const u64 at = c.most_ms ? pace.next(number, t) : 0; at > t) t = at;
            tell_until(t);
            const double began = t, stood = std::max(t, painter - each), done = stood + MS * (std::max(0.5, much * each_work + c.wavers * bell(dice) + c.slow * std::sin(number * 6.283 / 240) + (c.tail && any(dice) < 0.04 ? c.tail * long_one(dice) : 0)) + (c.every && number % c.every == 0 ? c.more : 0));
            // the painter begins halfway and can't end before the program; then it needs one of three places to show the picture in. The chip goes on with
            // the scene meanwhile, and its last part is the showing
            const double from = std::max((began + done) / 2, painter), scene = std::max(from + much * each_paint * MS, done + 0.3 * MS), show = std::min(0.9, each_chip / 2) * MS;
            double got = scene;
            for (screen_until(got); waiting.size() > 1; screen_until(got)) got = std::max(when(time), got + 0.01 * MS);
            painter = got + 0.1 * MS, chip = std::max(painter, std::max(scene - each_paint * MS / 2, chip) + each_chip * MS - show) + show;
            screen_until(painter), tell_until(painter);
            const u32 before = waiting.size();
            waiting.push_back({number, began, chip, painter});
            Sent sent{number, (u64)began, (u64)painter, (u64)std::max(chip, painter), (u64)std::max(painter + show, scene - each_paint * MS / 2 + each_chip * MS), (u64)(each_chip * MS), (u64)(got - scene + (stood - began)), before};
            if (c.cheap) {  // (as the painter tells it: what those of its kind took, for this one, and the mean of all)
                const double mean = (c.chip + c.cheap_chip) / 2 * MS;
                sent.chip = (u64)mean, sent.even = false;
#ifdef BY_MEANS
                sent.ready = (u64)std::max(painter + mean / 2, chip + (mean - each_chip * MS)), sent.alone = (u64)std::max(painter + mean / 2, painter - each_paint * MS / 2 + mean);
#else
                sent.own = (u64)(each_chip * MS);
#endif
            }
            pace.done(sent);
            t = done;
        }
        const Pace::Told says = pace.told();
        const bool is = !c.most_ms || (held / seen < c.most_ms * MS && again <= c.most_again && std::abs(says.held - held / seen) < 3 * MS);
        good &= is;
        printf("%-26s %5.1f ms to the screen, %5.1f the worst; %3d shown again; it says %5.1f%s\n", c.name, held / seen / MS, worst / MS, again, says.held / MS, is ? "" : "   WRONG");
    }
    return !good;
}
