// What the C library opens as usb:/... and net:/NAME/...: a drive on USB, and the places on the network (src/places/places.h). Both are only read.
#pragma once
#include <string>

namespace places {
void devices(const std::string &home);       // from now on they're there: nobody is asked for anything until somebody looks in them
bool drive(std::string &name, std::string &why);  // takes the drive, if it hasn't been: what it calls itself. It may take some seconds
// Somebody who went away while a game reads from there is waited for, or it's over: what to say of it, or "". False: nothing new since it was asked
bool news(std::string &what);
void let_go();                               // of the drive and the connections: before the program ends, whoever comes after it may want them
}  // namespace places
