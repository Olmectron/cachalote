#include "picture.h"

#include <dirent.h>
#include <strings.h>

#include <algorithm>

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_NO_STDIO
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_BMP
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "../../third_party/stb/stb_image.h"
#pragma GCC diagnostic pop

namespace picture {
bool is_one(const char *file) {
    const char *const dot = strrchr(file, '.');
    if (file[0] != '.' && dot) for (const char *k : {".png", ".jpg", ".jpeg", ".bmp"}) if (!strcasecmp(dot, k)) return true;
    return false;
}
std::vector<std::string> in(const std::string &folder) {
    std::vector<std::string> v;
    if (DIR *d = opendir((folder + "/").c_str())) {
        while (const dirent *e = readdir(d)) if (is_one(e->d_name)) v.push_back(e->d_name);
        closedir(d);
    }
    std::sort(v.begin(), v.end(), [](const std::string &a, const std::string &b) { return strcasecmp(a.c_str(), b.c_str()) < 0; });
    return v;
}
bool read(const u8 *p, size_t size, int &w, int &h, std::vector<u32> &px, std::string &why, int least) {
    int n = 0;
    w = h = 0;
    // (its size first: a broken file can say anything)
    if (size > 1 << 30 || !stbi_info_from_memory(p, (int)size, &w, &h, &n)) return why = "it isn't a picture that can be read", false;
    if (w < least || h < least || (s64)w * h > 20000000) return why = "it's too large, or too small", false;
    u8 *const src = stbi_load_from_memory(p, (int)size, &w, &h, &n, 4);
    if (!src) return why = "it can't be read", false;
    px.resize((size_t)w * h), memcpy(px.data(), src, 4 * px.size()), stbi_image_free(src);
    return true;
}
bool read(const std::string &path, int &w, int &h, std::vector<u32> &px, std::string &why, int least) {
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) return why = "it isn't there", false;
    std::vector<u8> all;
    for (size_t n = 1; n && all.size() < 64 << 20;) { const size_t at = all.size(); all.resize(at + (1 << 18)), n = fread(&all[at], 1, 1 << 18, f), all.resize(at + n); }
    fclose(f);
    return read(all.data(), all.size(), w, h, px, why, least);
}
}  // namespace picture
