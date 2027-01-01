// Lends the Game Boy games of a folder to a program on this PC (src/net/lender.h): for trying a Transfer Pak without another console.
//   T=<Toronja Loader's source>; g++ -std=c++20 -O1 -I$T/port/gba -I$T/third_party/3dsrecomp/runtime tests/lender.cpp $T/port/gba/net.cpp $T/port/gba/pc/localplay_pc.cpp -o lender
//   GBX_ADDR=1 ./lender FOLDER SECONDS    (each program of the PC has its own GBX_ADDR, 1 to 4)
#include <algorithm>
#include <cstdarg>
#include <cstdlib>
#include <filesystem>

#include "../src/net/lender.h"

namespace fs = std::filesystem;
void gbx::log(const char *f, ...) { va_list a; va_start(a, f), vprintf(f, a), va_end(a); }
int main(int n, char **a) {
    if (n < 3) return puts("lender FOLDER SECONDS"), 1;
    lend::Lender l;
    l.me = "The other one", l.tell = [](const std::string &s) { printf("lender: %s\n", s.c_str()), fflush(stdout); };
    for (const auto &e : fs::directory_iterator(a[1])) if (e.path().extension() == ".gb" || e.path().extension() == ".gbc") {
        lend::Game g{e.path().stem().string(), e.path().string(), (e.path().parent_path() / (e.path().stem().string() + ".sav")).string(), {}};
        for (const auto &s : fs::directory_iterator(a[1])) if (s.path().extension() == ".sav" && s.path().stem().string().rfind(g.name, 0) == 0) g.saves.push_back({s.path().filename().string(), "today", s.path().string()});
        std::sort(g.saves.begin(), g.saves.end(), [](const lend::Save &x, const lend::Save &y) { return x.name < y.name; });
        l.games.push_back(std::move(g));
    }
    if (!l.open(lend::Net::NETWORK)) return puts("lender: there's no network here"), 1;
    printf("lender: %zu games\n", l.games.size()), fflush(stdout);
    for (const double end = gbx::net_seconds() + atof(a[2]); gbx::net_seconds() < end;) l.step(10);
    printf("lender: %u lent, %u came back\n", l.lent, l.kept);
}
