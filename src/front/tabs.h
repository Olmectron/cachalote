#pragma once
#include <array>
#include <cstdio>
#include <string>
#include <algorithm>
#include "../common.h"

inline std::string favorite_file(const std::string &home, const std::string &path) {
    u64 key = 14695981039346656037ull;
    for (unsigned char ch : path) key = (key ^ ch) * 1099511628211ull;
    return home + "/settings/" + std::to_string(key) + ".fav";
}
inline bool marked(const std::string &path) {
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) return false;
    fclose(f);
    return true;
}
struct Tabs {
    enum { All, N64, Cube, Wii, U, Favorites, Count };
    std::array<int, Count> order{All,N64,Cube,Wii,U,Favorites};
    int mask = 31, current = All;
    bool enabled(int id) const { return (mask >> id) & 1; }
    void step(int direction) {
        int i = int(std::find(order.begin(), order.end(), current) - order.begin());
        do { i = (i+Count+direction)%Count; } while (!enabled(order[i]));
        current = order[i];
    }
    void toggle(int id) {
        if (mask == (1 << id)) return;
        mask ^= 1 << id;
        if (!enabled(current)) step(1);
    }
    const char *label(int id) const {
        static constexpr const char *names[] = {"All","N64","GameCube","Wii","Wii U","Favorites"};
        return names[id];
    }
    bool save(const std::string &home) const {
        FILE *f = fopen((home+"/tabs.txt").c_str(),"w");
        if (!f) return false;
        // Preserve the VI14 file layout. The third field is reserved.
        fprintf(f,"%d %d -1",mask,current);
        for (int id : order) fprintf(f," %d",id);
        return fclose(f)==0;
    }
    void load(const std::string &home) {
        FILE *f = fopen((home+"/tabs.txt").c_str(),"r");
        if (!f) return;
        Tabs t;
        bool ok = fscanf(f,"%d%d%*d",&t.mask,&t.current)==2 && t.mask>0 && t.mask<64 &&
            t.current>=0 && t.current<Count && t.enabled(t.current);
        int seen=0;
        for (int &id : t.order) {
            if (fscanf(f,"%d",&id)!=1 || id<0 || id>=Count) { ok=false; break; }
            seen |= 1<<id;
        }
        fclose(f);
        if (ok && seen==63) *this=t;
    }
};
