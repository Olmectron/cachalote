// The internet by the curl there is, for a PC's tests
#pragma once
#include <cstdio>
#include <string>

#include "../src/icon/cover.h"

struct CurlNet final : icon::Net {
    int get(const std::string &host, const std::string &path, std::string &body, std::string &why) override {
        std::string c = "curl -s -i --http1.1 -A Cachalote 'https://" + host + path + "'";
        if (up_to) c += " -r " + std::to_string(from) + "-" + std::to_string(up_to - 1);
        from = up_to = 0;
        FILE *p = popen(c.c_str(), "r");
        icon::HttpAnswer a;
        char b[4096];
        for (size_t n; (n = fread(b, 1, sizeof b, p));) a.take(b, n);
        pclose(p), a.closed();
        if (!a.done) return why = "nothing", 0;
        return body = a.body, moved = a.moved, a.status;
    }
};
