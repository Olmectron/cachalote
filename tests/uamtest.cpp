// The shader compiler on several threads at once, as the console's painter has it: every program of the lists given (programs.bin), its text made here,
// and the picture filters that come with the program, must come out the same from each: uamtest THREADS ROUNDS LIST... The threads go first: what the compiler keeps for all is made in the first few, and that's where
// two of them can meet
// On the console (tests/uamtest.sh makes its program), as its painter has them: a thread on each core; what it says goes to uamtest.txt
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstdlib>
#include <set>
#include <string>
#include <thread>
#include <vector>
#include "../src/front/filter_texts.h"
#include "../src/gx/paint.h"
#include "../src/gx/render.h"
#ifdef __SWITCH__
#include <switch.h>
#endif
extern "C" int uam_compile_mem(int vertex, const char *glsl, void **data, unsigned *size);
extern "C" void uam_free(void *data);
void log_line(const char *f, ...) { va_list a; va_start(a, f), vprintf(f, a), va_end(a); }
#ifdef __SWITCH__
struct Many {  // (a std::thread has too little of a stack here)
    Thread all[8];
    u32 n = 0;
    template <class F> void add(F &f) { threadCreate(&all[n], [](void *w) { (*(F *)w)(); }, (void *)&f, nullptr, 0x100000, n ? 0x2D : 0x2C, n % 3), n++; }
    void run() { for (u32 k = 0; k < n; k++) threadStart(&all[k]); for (u32 k = 0; k < n; k++) threadWaitForExit(&all[k]), threadClose(&all[k]); }
};
#else
struct Many {
    std::vector<std::thread> all;
    template <class F> void add(F &f) { all.emplace_back([&f] { f(); }); }
    void run() { for (std::thread &t : all) t.join(); }
};
#endif
static const std::string k_head = "#version 450\n#define BLOCK layout(std140, binding = 0)\n#define WAY(n) layout(location = n)\n#define EVEN noperspective\n#define MAPS layout(binding = 0)\n#define EXACT\n";
int main(int argc, char **argv) {
    const u32 threads = argc > 1 ? atoi(argv[1]) : 3, rounds = argc > 2 ? atoi(argv[2]) : 1;
    std::set<std::pair<bool, std::string>> all;
    for (const FilterText &f : k_filter_texts) all.insert({false, k_filter_head + filter_shader(f.text)});
    for (int k = 3; k < argc; k++) {
        FILE *f = fopen(argv[k], "rb");
        u32 head;
        ShaderKey key;
        if (!f || fread(&head, 4, 1, f) != 1 || head != SHADER_KEYS) return printf("%s: not a list of programs\n", argv[k]), 1;
        while (fread(&key.n, 4, 1, f) == 1 && key.n <= std::size(key.v) && fread(key.v, 4, key.n, f) == key.n) all.insert({true, vertex_shader(key)}), all.insert({false, fragment_shader(key)});
        fclose(f);
    }
    const std::vector<std::pair<bool, std::string>> list(all.begin(), all.end());
    const auto make = [](bool vertex, const std::string &text) {
        void *d = nullptr;
        unsigned n = 0;
        std::string out;
        if (uam_compile_mem(vertex, (k_head + text).c_str(), &d, &n)) out.assign((char *)d, n), uam_free(d);
        return out;
    };
    std::vector<std::string> alone, met(rounds * list.size());
    const auto one_by_one = [&] { for (const auto &[v, t] : list) alone.push_back(make(v, t)); };
    const auto now = [] { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); };
    const double t0 = now();
    std::atomic<u32> next = 0;
    u32 wrong = 0;
    Many many;
    const auto some = [&] {
        for (u32 n; (n = next++) < met.size();) met[n] = make(list[n % list.size()].first, list[n % list.size()].second);
    };
    for (u32 k = 0; k < threads; k++) many.add(some);
    many.run();
    const double t1 = now();
    { Many m; m.add(one_by_one), m.run(); }
    const double t2 = now();
    for (u32 n = 0; n < met.size(); n++) wrong += met[n] != alone[n % list.size()];
    u64 sum = 14695981039346656037ull;  // (of all that came out: to compare runs)
    for (const std::string &s : alone) for (const char c : s) sum = (sum ^ (u8)c) * 1099511628211ull;
    const size_t none = std::count(alone.begin(), alone.end(), "");
    printf("%zu programs, %zu can't be made: %.2f s by one thread; %u rounds by %u threads: %.2f s each, %u wrong; %016llx\n", list.size(), none, t2 - t1, rounds, threads, (t1 - t0) / rounds, wrong, (unsigned long long)sum);
    return none || wrong;
}
