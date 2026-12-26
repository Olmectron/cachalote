// The size of the scene with a graphics chip made up here: g++ -std=c++20 -O1 -I src tests/sizer.cpp && ./a.out
#include <cstdio>

#include "../src/gx/sizer.h"

static int g_right, g_all;
static void check(bool ok, const char *what) { g_all++, g_right += ok; if (!ok) printf("wrong: %s\n", what); }

struct Chip {
    Sizer s;
    double t = 0, noise = 0;   // ms
    u32 k = 0, queue[3] = {};  // three pictures are on their way
    u32 late = 0, n = 0;
    Chip(u32 most, u32 least) { s.start(most), s.least = least; for (u32 &q : queue) q = most; s.cleared(), s.cleared(); }
    // ms of work that doesn't go with the size, ms at the largest that do; the program gives a picture each `every` ms at the soonest
    void run(double seconds, double fixed, double pixels, double every = 1000 / 60.0) {
        late = n = 0;
        for (const double end = t + 1000 * seconds; t < end;) {
            s.cleared();
            const u32 size = queue[k % 3];
            queue[k++ % 3] = s.now;
            const double r = (double)size / s.most, w = (fixed + pixels * r * r) * (1 + noise * ((k * 7919 % 101) / 50.0 - 1));
            const double step = std::max(w, every);
            t += step, n++, late += step > every * 1.02;
            s.done((u64)(w * 1e6), (u64)(t * 1e6), 3);
        }
    }
};

int main() {
    {
        Chip c(8, 4);
        c.run(20, 2, 8);
        check(c.s.now == 8 && !c.s.changes, "with time left it stays the largest");
        c.run(3, 2, 22);
        c.run(5, 2, 22);
        check(!c.late && c.s.now < 8 && c.s.now >= 5, "a heavy scene fits, and not smaller than needed");
        const u32 was = c.s.changes;
        c.run(60, 2, 22);
        check(c.s.changes - was <= 6 && c.late < c.n / 50, "it doesn't go up and down all the time");
        c.run(6, 2, 8);
        check(c.s.now == 8, "it's the largest again soon");
    }
    {
        Chip c(8, 6);
        c.run(5, 2, 60);
        check(c.s.now == 6, "never smaller than asked for");
    }
    {
        Chip c(8, 4);
        c.run(5, 14, 3);
        c.run(20, 14, 3);
        printf("%.2f of the work goes with the size, really %.2f\n", c.s.follows, 3 / 17.0);
        check(c.s.follows < 0.45, "it learns that little goes with the size");
    }
    {
        Chip c(16, 8);
        c.run(10, 1, 8, 20);
        check(c.s.now == 16, "a program that's late by itself stays the largest");
        c.run(2, 1, 40);
        c.run(4, 1, 40);
        check(!c.late, "from far too much, in two seconds");
    }
    {
        Chip c(8, 4);
        c.noise = 0.12;
        c.run(3, 3, 15);
        c.run(60, 3, 15);
        check(c.s.changes < 20 && c.late < c.n / 12, "scenes that change from one picture to the next");
    }
    {
        Chip c(8, 4);
        c.run(5, 2, 30, 1000 / 30.0);
        check(c.s.now == 8 || !c.late, "thirty pictures a second have twice the time");
    }
    {
        Chip c(8, 4);
        c.run(3, 2, 22), c.s.least = 0, c.run(1, 2, 22);
        check(c.s.now == 8, "without the option, the largest");
        c.s.fixed = 5, c.run(0.2, 2, 22);
        check(c.s.now == 5, "for tests, the one asked for");
    }
    printf("%d of %d right\n", g_right, g_all);
    return g_right != g_all;
}
