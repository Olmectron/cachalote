// What a Wii U game says of itself, for the list and its window: no more of it is needed there.
#pragma once
#include <string>
#include <vector>

#include "../src/common.h"

struct AboutCafe { std::string id, name, maker, why; };
bool is_cafe_file(const std::string &file);       // by its name: .wua, .wux, .wud
bool is_cafe_folder(const std::string &path);     // with its code, content and meta
enum CafePicture { CAFE_ICON, CAFE_START };       // the one its console's menu has, and what's seen on the television while it starts
// `home`: where the user has the keys discs need. Pictures: w x h, R lowest; null: not wanted. False: it can't be opened, `why` says it
bool about_cafe(const std::string &path, const std::string &home, AboutCafe &a, std::vector<u32> *picture, u32 w, u32 h, CafePicture which);
struct CafeImage { std::string what; u32 w = 0, h = 0; std::vector<u32> px; };
std::vector<CafeImage> cafe_images(const std::string &path, const std::string &home);  // those it has of itself, 512 wide at most: its icon first
bool cafe_tune(const std::string &path, const std::string &home, std::vector<s16> &stereo, u32 &again);  // what's heard when it's chosen, at 48 kHz; again: from where it goes on
