// The Wii's layouts: panes, one inside the other, with pictures, what the graphics chip does with each, and how all that changes with time.
// It's what the console's menu shows for a disc's channel. They're drawn by the chip's own commands (gx.h), so they look as they do there.
#pragma once
#include <string>
#include <vector>

#include "../common.h"

struct System;

struct WiiLayout {
    // An archive of banner.h. font: 16x16, a bit a point, from the letter 0 on, for texts in the console's own letters, which aren't on the disc
    bool load(const std::vector<u8> &archive, const u16 *font = nullptr);
    // Its textures to the console's memory, from there on. Where they end
    u32 place(System &s, u32 at);
    // One picture later, sixty a second: once from its beginning, if it has one, and from then on what's repeated
    void step();
    void begin();
    float width = 608, height = 456;  // what's seen of it, around its middle
    // Draws it over x, y, w, h of the frame buffer. wide: it will be seen in 16:9, and what must keep its shape is made narrower
    struct Area { u32 x, y, w, h; };
    void draw(System &s, const Area &a, bool wide, float seen_width, float seen_height);
    bool empty() const { return panes.empty(); }

private:
    struct Texture { u32 w = 0, h = 0, format = 0, wrap_s = 0, wrap_t = 0, at = 0, colors = 0, color_format = 0, color_count = 0; std::vector<u8> bytes, palette; };
    struct Map { u32 texture; u8 wrap_s, wrap_t; };
    struct Stage { u8 b[16]; };
    struct Material {
        std::string name;
        std::vector<Map> maps;
        std::vector<u8> stages, gens;           // sixteen bytes each, four bytes each
        u8 channel[2] = {1, 1}, swap[4] = {0xE4, 0xE4, 0xE4, 0xE4}, compare[4] = {0x77, 0, 0, 0}, blend[4] = {1, 4, 5, 3};
        std::vector<float> turns;               // of its textures: place, turn and size, five numbers each
        float colors[32];                       // the material's own, three of the combiner's, its four constants
    };
    struct Pane {
        std::string name;
        int parent = -1, material = -1;
        bool visible = true, passes = false, narrow = false;
        u8 origin = 4;
        float v[10]{};                          // place, turn, size's two factors, width and height
        float colors[17];                       // its corners', and how much of it is seen
        u32 sets = 0;
        float coords[8][8]{};
    };
    struct Key { float at, value, slope; };
    struct Track { bool material; u32 which, kind, index, target; bool steps; std::vector<Key> keys; };
    struct Motion { u32 frames = 0; bool again = false; std::vector<Track> tracks; std::vector<u32> patterns; };
    std::vector<Texture> textures;
    std::vector<std::string> texture_names;
    std::vector<Material> materials, materials_first;
    std::vector<Pane> panes, panes_first;
    Motion start, loop;
    bool starting = false;
    float now = 0;
    bool placed = false;

    bool read_layout(const u8 *p, size_t n, const u16 *font);
    void read_motion(const u8 *p, size_t n, Motion &to);
    void read_texture(const u8 *p, size_t n, Texture &to);
    void words(const u8 *text, u32 n, float w, float h, u32 align, const u16 *font, Pane &p);
    void apply(const Motion &m, float at);
};
