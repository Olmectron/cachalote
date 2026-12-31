#include <nn/act.h>
extern "C" unsigned char slot_number(void) { return nn::act::GetSlotNo(); }
extern "C" void acts(int yes) { yes ? (void)nn::act::Initialize() : (void)nn::act::Finalize(); }
