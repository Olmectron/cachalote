// Filters of the picture shown: the twelve that come with the program (filter_texts.h) and any other in some folders. Each is a file with a function of
// GLSL, the color of each point: Toronja Loader's readme says how one is written, and the same files do here (gx/shaders.cpp has what they can use).
#pragma once
#include <string>
#include <vector>

struct Filter { std::string file, name, about, text; float heavy = 0; };  // heavy: ms of a Switch's graphics chip, for those that take many
namespace filters {
void open(const std::vector<std::string> &folders);  // one of ours changed in the first of them is taken from there
const std::vector<Filter> &list();
const Filter *find(const std::string &file);         // null: none, or it isn't there now
std::string next(const std::string &file, int by);   // "" is among them: no filter
std::string warning(const Filter &f);
}  // namespace filters
