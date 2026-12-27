// The console's own reader of amiibos: in the right Joy-Con, a Pro Controller, or whatever else the system says has one
#pragma once
#include "../amiibo.h"
std::unique_ptr<amiibo::Own> new_console_reader();
