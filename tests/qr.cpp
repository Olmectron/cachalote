// QR codes (front/qr.h) as pictures, of every size there is, for tests/qr.py to read them with somebody else's reader: g++ -std=c++20 tests/qr.cpp -o qr && ./qr FOLDER && python tests/qr.py FOLDER
#include "../src/front/qr.h"

int main(int argc, char **argv) {
    const std::string to = argc > 1 ? argv[1] : ".";
    u32 seed = 1;
    for (int v = 1; v <= 41; v++) for (int k = 0; k < 2; k++) {
        const int n = v > 40 ? qr::holds(40) + 1 : qr::holds(v) - (v < 10 ? 2 : 3) - k * 7;
        std::string s = "https://a.b/?";
        while ((int)s.size() < n) seed = seed * 1103515245 + 12345, s += "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789%+&=-_."[(seed >> 16) % 69];
        s.resize(n);
        const qr::Code c = qr::make(s);
        if (v > 40) return c.side ? puts("one too long was made"), 1 : 0;
        const std::string name = to + "/" + std::to_string(v) + "-" + std::to_string(k);
        if (c.side != 4 * v + 17) return printf("%d: %d a side\n", v, c.side), 1;
        FILE *f = fopen((name + ".pgm").c_str(), "wb");
        const int one = 4, side = (c.side + 8) * one;
        fprintf(f, "P5 %d %d 255\n", side, side);
        for (int y = 0; y < side; y++) for (int x = 0; x < side; x++) { const int a = x / one - 4, b = y / one - 4; fputc(a >= 0 && b >= 0 && a < c.side && b < c.side && c.at(a, b) ? 0 : 255, f); }
        fclose(f), f = fopen((name + ".txt").c_str(), "wb"), fwrite(s.data(), 1, s.size(), f), fclose(f);
    }
}
