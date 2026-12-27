// What the console itself asks the player for a program: a text by its keyboard, and what to do with an error. Whoever runs the program puts them
// on the screen; the program's time stands still meanwhile.
#pragma once
#include <functional>
#include <string>

struct TextWanted { std::u16string hint, was; unsigned most; };
extern std::function<bool(const TextWanted &, std::u16string &text)> g_ask_text;  // false: the player doesn't want to
struct Said { std::u16string text, buttons[2]; unsigned count; int code; };       // count: of its buttons
extern std::function<unsigned(const Said &)> g_say;                               // which one
