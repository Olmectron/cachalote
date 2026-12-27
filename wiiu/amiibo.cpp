#include "amiibo.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <thread>

#include "../src/input/link.h"

namespace amiibo {
using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
static u16 rd16(const u8 *p) { return p[0] | p[1] << 8; }
static u32 rd32(const u8 *p) { return rd16(p) | (u32)rd16(p + 2) << 16; }

void take(const u8 *a, Figure &f) {
    const auto day = [&](u32 at) { return Day{rd16(a + at), a[at + 2], a[at + 3]}; };
    f.written = day(0x40), f.writes = rd16(a + 0x44), f.version = a[0x46];
    if ((f.owned = a[0x18E] & 1)) {
        memcpy(f.mii, a + 0x80, sizeof f.mii), f.since = day(0xE8), f.letters = a[0x102];
        for (u32 k = 0; k < 10; k++) f.name[k] = rd16(a + 0xEC + 2 * k);
    }
    f.known = true;
    if ((f.has_area = a[0x18E] & 2)) f.whose = rd32(a + 0x188), f.title = rd32(a + 0x180) | (u64)rd32(a + 0x184) << 32, f.made_on = a[0x190], memcpy(f.area, a + 0x1C0, AREA);
}

struct Reader::Parts {
    std::unique_ptr<Own> own;
    std::mutex shown;                       // what's on it: held only to copy it
    Figure now;
    u32 number = 0, last = 0;
    std::mutex talk;                        // with the readers: one at a time
    u32 mine = 0;                           // the number of the one on this console's
    std::atomic<u32> theirs = 0;            // and on the other's, who sent it whole: it's answered from what we have of it
    u8 their_uid[7]{};
    Link *link = nullptr;
    Clock::time_point again;                // when this console's is tried again: a controller that has one may come meanwhile
    std::mutex asked;
    std::condition_variable wake;
    bool want = false, over = false;
    std::atomic<bool> working = false;                   // there's a job to do; done: it's over, and nobody has asked yet how it went
    std::atomic<bool> done = false;
    Job job;
    Answer answer = OK;
    std::atomic<bool> on = false;
    std::thread thread;

    u32 put(const Figure *f) {
        std::lock_guard l(shown);
        if (!f) return number = 0;
        return now = *f, last += last + 1 ? 1 : 2, number = last;
    }
    void step() {
        on = true;
        if (Link::Amiibo a; link && link->amiibo(a) && !mine && !(theirs && !memcmp(their_uid, a.uid, 7))) {  // (it sends each three times)
            Figure f;
            f.uid_size = 7, memcpy(f.uid, a.uid, 7), f.character[0] = (u8)a.character, f.character[1] = a.character >> 8, f.character[2] = a.variant, f.series = a.series, f.number = a.number, f.type = a.type;
            take(a.all, f), memcpy(their_uid, a.uid, 7), theirs = put(&f);
            LOG("[amiibo] one on the other console, %s\n", f.has_area ? "with a game's data" : "without a game's data");
        }
        if (!own || Clock::now() < again) return;
        Figure f;
        const Own::Saw s = own->look(f);
        if (s == Own::CLOSED) again = Clock::now() + std::chrono::seconds(1);
        if (s == Own::NEW) theirs = 0, mine = put(&f), LOG("[amiibo] one is here, %s\n", !f.known ? "its game's data can't be seen yet" : f.has_area ? "with a game's data" : "without a game's data");
        if (mine && (s == Own::CLOSED || s == Own::EMPTY)) mine = 0, put(nullptr), LOG("[amiibo] it was taken away\n");
    }
    void rest() {
        put(nullptr), mine = 0, theirs = 0;  // (first: the program mustn't be shown one that's being let go)
        if (own) own->off();
        on = false;
    }
    void run() {
        while (true) {
            bool looking;
            {
                std::unique_lock l(asked);
                wake.wait(l, [&] { return over || want || on || working; });
                // It's let go a moment after nobody looks: a program that saves to a figure stops looking and starts again at once, and the figure's still there
                if (!want) wake.wait_for(l, milliseconds(400), [&] { return over || want || working; });
                if (over) break;
                looking = want;
            }
            if (working) { std::lock_guard l(talk); answer = work(), working = false, done = true; continue; }
            { std::lock_guard l(talk); if (looking) step(); else rest(); }
            std::unique_lock l(asked);
            wake.wait_for(l, milliseconds(50), [&] { return over || want != looking || working; });
        }
        std::lock_guard l(talk);
        rest();
    }
    Answer work() {
        if (job.what == Job::OWNER) return rest(), own && own->owner() ? OK : FAILED;
        Answer a = GONE;
        const u32 n = job.number;
        if (n && n == mine) a = job.what == Job::SEE ? own->area(job.whose, job.area) : own->write(job.what == Job::CREATE, job.whose, job.area, AREA);
        else if (n && n == theirs && link && job.what != Job::SEE) {
            static constexpr Answer said[6] = {OK, GONE, FAILED, ANOTHERS, NO_AREA, ALREADY};
            const int r = link->write_amiibo(job.what == Job::CREATE, job.whose, their_uid, job.area, AREA);
            a = r < 0 || r > 5 ? FAILED : said[r];
            if (r < 0) LOG("[amiibo] the other console didn't answer: it may have an older Toronja Link\n");
        }
        LOG("[amiibo] a game's data %s: %d\n", job.what == Job::SEE ? "seen" : job.what == Job::CREATE ? "made on it" : "written to it", a);
        std::lock_guard l(shown);
        if (a == OK && number == n) now.known = now.has_area = true, now.whose = job.whose, now.made_on = job.what == Job::SEE ? now.made_on : 1, memcpy(now.area, job.area, AREA);
        return a;
    }
};
Reader::Reader(std::unique_ptr<Own> own) : p(new Parts) { p->own = std::move(own); }
Reader::~Reader() {
    { std::lock_guard l(p->asked); p->over = true; }
    p->wake.notify_all();
    if (p->thread.joinable()) p->thread.join();
}
void Reader::link(Link *l) {
    std::lock_guard t(p->talk);
    std::lock_guard a(p->asked);
    if ((p->link = l)) l->amiibo_wanted = p->want;
}
void Reader::look(bool on) {
    {
        std::lock_guard l(p->asked);
        p->want = on;
        if (p->link) p->link->amiibo_wanted = on;
        if (on && !p->thread.joinable()) p->thread = std::thread([this] { plat_link_starts(false), p->run(); });
    }
    p->wake.notify_all();
}
void Reader::start(const Job &j) {
    {
        std::lock_guard l(p->asked);
        p->job = j, p->done = false, p->working = true;
        if (!p->thread.joinable()) p->thread = std::thread([this] { plat_link_starts(false), p->run(); });
    }
    p->wake.notify_all();
}
bool Reader::finished(Job &j, Answer &a) { return p->done.exchange(false) && (j = p->job, a = p->answer, true); }
u32 Reader::there() { std::lock_guard l(p->shown); return p->number; }
bool Reader::read(u32 number, Figure &f) { std::lock_guard l(p->shown); return number && number == p->number && (f = p->now, true); }
}  // namespace amiibo
