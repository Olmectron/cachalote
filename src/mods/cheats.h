// What a game's settings have of its mods: the codes there are for it, whether there's a pack of textures and, while it plays, its memory to look in.
#pragma once
#include "codes.h"
#include "search.h"

struct Cheats {
    codes::Book book;
    bool pack = false;
    Search *search = nullptr;  // null: it isn't playing
};
