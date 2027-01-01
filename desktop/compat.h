// What Unix has and MinGW-w64 doesn't, in every file (-include): the bodies are in system.cpp and dirent.cpp
#pragma once
#include <fcntl.h>
#include <io.h>
#include <direct.h>
#include <sys/stat.h>
#include <time.h>
inline int mkdir(const char *path, int) { return _mkdir(path); }
inline int fsync(int f) { return _commit(f); }
