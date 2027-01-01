// A page this console shows to a browser of its same network while it's open: a log, for a phone. Its address has a word nobody else knows
#pragma once
#include <atomic>
#include <string>
#include <thread>

#include "../common.h"

struct Page {
    std::string address;               // "192.168.1.20:8080/abcdef/"
    std::atomic<u32> seen = 0, kept = 0;  // how often it, and the file, have been given
    Page(const std::string &here, std::string html, std::string file);
    ~Page();
    bool good() const { return listens >= 0; }

private:
    int listens = -1;
    u32 sockets = 0;
    std::atomic<bool> ends = false;
    std::thread thread;
    void answer(int s, const std::string &word, const std::string &html, const std::string &file);
};
