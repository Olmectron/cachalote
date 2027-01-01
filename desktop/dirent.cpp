#include <dirent.h>

#include <windows.h>

#include <string>

#include "words.h"

struct DIR {
    HANDLE h;
    WIN32_FIND_DATAW next;
    bool there;
    dirent e;
};
DIR *opendir(const char *path) {
    DIR *const d = new DIR;
    d->h = FindFirstFileExW((wide(path) + L"/*").c_str(), FindExInfoBasic, &d->next, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH), d->there = d->h != INVALID_HANDLE_VALUE;
    return d->there ? d : (delete d, nullptr);
}
dirent *readdir(DIR *d) {
    if (!d->there) return nullptr;
    d->e.d_type = d->next.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY ? DT_DIR : DT_REG;
    snprintf(d->e.d_name, sizeof d->e.d_name, "%s", narrow(d->next.cFileName).c_str());
    d->there = FindNextFileW(d->h, &d->next);
    return &d->e;
}
int closedir(DIR *d) { return FindClose(d->h), delete d, 0; }
