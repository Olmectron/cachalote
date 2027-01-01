// What's in a folder, as Unix tells it: with what each is, which MinGW-w64's own doesn't say (dirent.cpp)
#pragma once
enum { DT_UNKNOWN = 0, DT_DIR = 4, DT_REG = 8 };
struct dirent { unsigned char d_type; char d_name[1024]; };
struct DIR;
DIR *opendir(const char *path);
dirent *readdir(DIR *d);
int closedir(DIR *d);
