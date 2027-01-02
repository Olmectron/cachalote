#include "front.h"
#include "picture.h"
#include "../icon/shot.h"
#include "../icon/steamgrid.h"

using namespace controls;
using namespace ui;
using icon::Shot;

namespace {
struct Placement {
    int x = 0, y = 0, opacity = 100;
    float zoom = 1;
};
// Sample the visible region only. Coordinates are in final output pixels.
void layer(std::vector<u32> &frame, int w, int h, const Shot &s, float width, float height, const Placement &p) {
    const float left = (w-width)/2+p.x, top = (h-height)/2+p.y;
    const int x0 = std::max(0,int(std::round(left))), y0 = std::max(0,int(std::round(top)));
    const int x1 = std::min(w,int(std::round(left+width))), y1 = std::min(h,int(std::round(top+height)));
    if (x1 <= x0 || y1 <= y0) return;
    const float sx = s.w/width, sy = s.h/height;
    if (p.opacity == 100) {
        icon::icon_detail::draw(frame,s,(x0-left)*sx,(y0-top)*sy,(x1-x0)*sx,(y1-y0)*sy,x0,y0,x1-x0,y1-y0,w);
        return;
    }
    auto copy = frame;
    icon::icon_detail::draw(copy,s,(x0-left)*sx,(y0-top)*sy,(x1-x0)*sx,(y1-y0)*sy,x0,y0,x1-x0,y1-y0,w);
    for (size_t i=0;i<frame.size();++i)
        frame[i] = Canvas::over(frame[i],copy[i],p.opacity*255/100) | 0xff000000;
}
}

std::vector<u32> Front::adjust(const Shot &s, bool home, const Game &g, u64 match) {
    if (s.w < 1 || s.h < 1 || s.px.size() != size_t(s.w)*s.h) return {};
    const int w = home ? icon::SIDE : list::PIC_W, h = home ? icon::SIDE : list::PIC_H;
    const int left = 640-w, top = 365-h;
    enum { Fill, Fit, Stretch, Manual };
    const char *modes[] = {"Fill","Fit","Stretch","Manual"};
    int mode = Fill;
    Placement bg, mark, saved;
    // Keep the accepted image until A commits the new one.
    Shot logo, draft;
    bool editing = false, choose = false, dirty = true;
    std::vector<u32> base, frame;
    for (fresh = true; !over;) {
        if (fresh) {
            head(choose ? "Add logo" : editing ? "Edit logo" : home ? "HOME icon" : "Menu cover",home ? "256 x 256" : "240 x 135");
            if (dirty) {
                base.assign(w*h,0xff303030);
                const float k = std::max(float(w)/s.w,float(h)/s.h)*bg.zoom;
                if (mode == Fit && home) base = icon::icon_of(s,false);
                else layer(base,w,h,s,mode==Stretch ? w : s.w*k,mode==Stretch ? h : s.h*k,bg);
                dirty = false;
            }
            frame = base;
            const Shot &shown = draft.px.empty() ? logo : draft;
            if (!shown.px.empty()) {
                const float k = std::min(.82f*w/shown.w,.45f*h/shown.h)*mark.zoom;
                layer(frame,w,h,shown,k*shown.w,k*shown.h,mark);
            }
            c.rect(left-2,top-2,2*w+4,2*h+4,S_PICK);
            for (int y=0;y<2*h;++y) for (int x=0;x<2*w;++x)
                picture[(top+y)*1280+left+x] = frame[(y/2)*w+x/2];
            if (choose) foot("B  Back     X  SteamGridDB     Y  SD logos");
            else if (editing) {
                c.text(40,634,("Move  Stick/D-pad    ZL/ZR  Size    L/R  Opacity "+std::to_string(mark.opacity)+"%").c_str(),S_TEXT);
                foot("B  Undo     -  Reset     X  Center     Y  Remove     +  Replace     A  Done");
            } else {
                c.text(40,634,(std::string(modes[mode])+"    Stick/D-pad  Move    ZL/ZR  Zoom").c_str(),S_TEXT);
                foot("B  Back     -  Reset     Y  Mode     X  Logo     A  Apply");
            }
        }
        if (!next()) break;
        if (choose) {
            if (in.down & (X|Y)) {
                Shot other;
                if (in.down & X) artwork(g,home,&other,match);
                else local_art(g,home,&other);
                if (!other.px.empty()) {
                    if (!editing) saved = mark;
                    draft = std::move(other);
                    mark = Placement{};
                    mark.y = h/5;
                    editing = true;
                }
                choose = false;
                fresh = true;
            } else if (in.down & B) choose = false, fresh = true;
            continue;
        }
        if (in.down & B) {
            if (!editing) return {};
            draft = Shot{};
            mark = saved;
            editing = false;
            fresh = true;
            continue;
        }
        if (in.down & A) {
            if (!editing) return frame;
            if (!draft.px.empty()) logo = std::exchange(draft, Shot{});
            editing = false;
            fresh = true;
            continue;
        }
        if (editing && in.down & MINUS) {
            mark = Placement{};
            fresh = true;
            continue;
        }
        if (editing && in.down & PLUS) { choose = fresh = true; continue; }
        if (in.down & X) {
            if (editing) mark.x = mark.y = 0;
            else if (logo.px.empty()) choose = true;
            else saved = mark, editing = true;
            fresh = true;
            continue;
        }
        if (editing && in.down & Y) {
            draft = Shot{};
            logo = Shot{};
            editing = false;
            fresh = true;
            continue;
        }
        if (!editing && in.down & (Y|MINUS)) {
            mode = in.down & MINUS ? Fill : (mode+1)%4;
            bg = Placement{};
            if (mode==Fit) bg.zoom = std::min(float(w)/s.w,float(h)/s.h)/std::max(float(w)/s.w,float(h)/s.h);
            dirty = fresh = true;
            continue;
        }
        Placement &p = editing ? mark : bg;
        const u32 held = in.held | (in.held >> 12);
        const int dx = !!(held&RIGHT)-!!(held&LEFT), dy = !!(held&DOWN)-!!(held&UP);
        if (editing && in.held & (L|R)) {
            p.opacity = std::clamp(p.opacity + (in.held & R ? 1 : -1),0,100);
            fresh = true;
        }
        if (dx || dy || in.held & (ZL|ZR)) {
            if (!editing) mode = Manual, dirty = true;
            p.x = std::clamp(p.x+dx,-w,w);
            p.y = std::clamp(p.y+dy,-h,h);
            const float minZoom = editing ? .05f : .25f*std::min(float(w)/s.w,float(h)/s.h)/std::max(float(w)/s.w,float(h)/s.h);
            p.zoom = std::clamp(p.zoom*(in.held & ZR ? 1.03f : in.held & ZL ? 1/1.03f : 1.f),minZoom,8.f);
            fresh = true;
        }
    }
    return {};
}

namespace {
bool fetch(icon::Net &net, const std::string &url, Shot &s, std::string &why) {
    std::string file;
    s.pixels = false;
    return icon::image_file(net, url, file, why) &&
        picture::read((const u8 *)file.data(), file.size(), s.w, s.h, s.px, why);
}
}

std::vector<u32> Front::artwork(const Game &g, bool home, Shot *logo, u64 match) {
    const auto key = icon::steamgrid_key(host.home);
    if (key.empty() || !host.net) {
        say("SteamGridDB", key.empty() ? "Set an API key in Settings > Games list > Game covers > SteamGridDB first." : "Network unavailable.");
        return {};
    }
    constexpr int count = 6, batch = icon::PreviewBatch::size;
    static_assert(batch % count == 0);
    std::vector<bool> ready;
    std::string query = g.name.empty() ? g.file : g.name, why;
    std::vector<icon::Match> titles;
    std::vector<icon::Artwork> art;
    std::vector<Shot> previews;
    icon::Category kind = logo ? icon::Logos : home ? icon::Icons : icon::Grids;
    const char *names[] = {"Covers","Icons","Heroes","Logos"};
    if (match) titles.push_back({match,query});
    bool search = !match, list_art = true;
    int game = 0, selected = 0, previous = 0;
    while (!over) {
        // Use the selected index so wrapping to the last page skips intermediate blocks.
        const int block = selected / batch;
        const bool more = !list_art && !art.empty() && !ready[block];
        if (list_art || more) {
            why.clear();
            std::atomic<int> loaded = 0, results = 0;
            const bool ok = online("SteamGridDB", [&](float &part) {
                const int n = results.load();
                if (!n) return std::string("Looking for artwork");
                const icon::PreviewBatch range(block, n);
                const int done = loaded.load();
                part = float(done)/(range.end-range.first);
                return "Loading previews " + range.progress(done);
            }, [&](icon::Net &net, std::string &error) {
                if (search && !icon::matches(net, key, query, titles, error)) return false;
                if (titles.empty()) return error = "No matching games. Try another title.", true;
                if (list_art && !icon::gallery(net, key, titles[game].id, kind, art, error)) return false;
                if (art.empty()) return error = "No compatible images. Switch category or game.", true;
                if (list_art) ready.assign((art.size()+batch-1)/batch, false);
                const icon::PreviewBatch range(block, int(art.size()));
                results = range.total;
                // Bound the thumbnail pool to about 32 MiB for large galleries.
                const float factor = std::min(1.f,std::sqrt(120.f / float(art.size())));
                previews.resize(art.size());
                for (int i = range.first; i < range.end && !net.stopped; ++i) {
                    if (!previews[i].px.empty()) { ++loaded; continue; }
                    const auto &a = art[i];
                    Shot s;
                    std::string no;
                    if ((!a.thumb.empty() && fetch(net, a.thumb, s, no)) || fetch(net, a.url, s, no))
                        previews[i] = icon::small_of(s, std::max(1,int(350*factor)), std::max(1,int(198*factor)));
                    else error = "Preview unavailable: " + no;
                    ++loaded;
                }
                return true;
            }, why);
            if (over) return {};
            if (!ok && more) {
                // Keep previously loaded pages when cancelling or losing the connection.
                selected = previous;
                fresh = true;
                continue;
            }
            if (!ok && why.empty()) return {};
            if (ok && !art.empty()) ready[block] = true;
            if (!ok) {
                art.clear();
                previews.clear();
            }
            search = list_art = false;
            fresh = true;
        }
        const int n = int(art.size()), start = selected / count * count;
        if (fresh) {
            head(std::string("SteamGridDB ") + names[kind], n ? "Page " + std::to_string(start/count+1) + " / " + std::to_string((n+count-1)/count) : "");
            const std::string label = titles.empty() ? query : "L/R  Game " + std::to_string(game+1) + "/" + std::to_string(titles.size()) + "   " + titles[game].name;
            c.text(40, 102, plain_name(label, 73).c_str(), S_TEXT);
            for (int i = 0; i < count && start+i < n; ++i) {
                const int x = 50 + i%3*400, y = 142 + i/3*232;
                const auto &s = previews[start+i];
                if (start+i == selected) ring(c, x, y, 380, 216, S_ROW);
                c.round_rect(x, y, 380, 216, 7, S_ROW);
                if (s.px.empty()) c.text(x+100, y+98, "A  Retry", S_ROW_TEXT);
                else if (n > 120) {
                    const auto scaled = icon::small_of(s,350,198);
                    put_at(scaled,x+(380-scaled.w)/2,y+(216-scaled.h)/2);
                } else put_at(s,x+(380-s.w)/2,y+(216-s.h)/2);
                zones.push_back({x,y,380,216,0,start+i});
            }
            c.text(40, 617, why.empty() ? "D-pad  Browse     ZL / ZR  Page" : plain_name(why, 74).c_str(), why.empty() ? S_DIM : S_WARN);
            foot(std::string("B  Back") + (host.type ? "     X  Search" : "") + (logo ? std::string() : std::string("     Y  ")+names[(kind+1)%3]) + (n ? "     A  Adjust" : ""));
        }
        if (!next() || in.down & B) return {};
        if (host.type && in.down & X) {
            auto title = query;
            host.type(title, "Search SteamGridDB");
            in.held = ~0u;
            fresh = true;
            if (title.empty()) continue;
            query = title;
            titles.clear();
            game = 0;
            search = true;
        } else if (!logo && in.down & Y) kind = icon::Category((kind+1)%3);
        else if (!titles.empty() && in.down & (L | R)) {
            const int total = int(titles.size());
            game = (game + (in.down & L ? total-1 : 1)) % total;
        } else {
            if (!n) continue;
            const int was = selected;
            if (tapped >= 0 && tapped < n) selected = tapped, in.down |= A;
            if (in.down & ZR) selected = start+count<n ? start+count : 0;
            else if (in.down & ZL) selected = start ? start-count : (n-1)/count*count;
            else if (in.moves & RIGHT) selected = (selected+1)%n;
            else if (in.moves & LEFT) selected = (selected+n-1)%n;
            else if (in.moves & UP) selected = std::max(0,selected-3);
            else if (in.moves & DOWN) selected = std::min(n-1,selected+3);
            if (selected / batch != was / batch) {
                previous = was;
                why.clear();
                fresh = true;
                continue;
            }
            if (in.down & A) {
                Shot s;
                std::string no;
                if (online("SteamGridDB", [](float &) { return "Downloading original"; }, [&](icon::Net &net, std::string &error) {
                    return fetch(net, art[selected].url, s, error);
                }, no)) {
                    if (logo) { *logo = std::move(s); return {}; }
                    auto frame = adjust(s, home, g, titles[game].id);
                    if (!frame.empty()) return frame;
                } else if (!over && !no.empty()) say("SteamGridDB", no);
                fresh = true;
            }
            fresh |= selected != was;
            continue;
        }
        selected = previous = 0;
        ready.clear();
        art.clear();
        previews.clear();
        list_art = true;
    }
    return {};
}

// Keep only the visible page of thumbnails. Reopen the original for cropping.
std::vector<u32> Front::local_art(const Game &g, bool home, Shot *logo) {
    constexpr int count = 6;
    bool icons = home;
    while (!over) {
        const std::string folder = logo ? "/logos" : icons ? "/icons" : "/covers";
        const std::string dir = host.home + folder;
        const auto files = picture::in(dir);
        const int n = int(files.size());
        const std::string title = logo ? "SD > Logo" : home ? "SD > HOME icon" : "SD > Menu cover";
        int pos = 0, page = -1;
        std::vector<Shot> thumbs;
        fresh = true;
        while (!over) {
            const int start = pos/count*count;
            if (page != start) {
                page = start;
                thumbs.clear();
                if (n && !meanwhile(title, "Reading images", [&] {
                    for (int k = start; k < std::min(start+count,n); ++k) {
                        Shot s;
                        s.pixels = false;
                        std::string why;
                        if (picture::read(dir + "/" + files[k], s.w, s.h, s.px, why))
                            thumbs.push_back(icon::small_of(s, 350, 198));
                        else thumbs.emplace_back();
                    }
                })) return {};
            }
            if (fresh) {
                head(title, "cachalote" + folder + (n ? "   " + std::to_string(pos+1) + "/" + std::to_string(n) : ""));
                c.text(40, 102, plain_name(g.name, 73).c_str(), S_TEXT);
                if (!n) {
                    c.text(40, 230, ("Copy PNG, JPG or BMP files to cachalote" + folder + "/").c_str(), S_TEXT);
                    if (!logo) c.text(40, 270, "Use Y to check the other folder.", S_DIM);
                }
                for (int i = 0; i < int(thumbs.size()); ++i) {
                    const int x = 50 + i%3*400, y = 142 + i/3*232;
                    const auto &s = thumbs[i];
                    if (start+i == pos) ring(c, x, y, 380, 216, S_ROW);
                    c.round_rect(x, y, 380, 216, 7, S_ROW);
                    if (s.px.empty()) c.text(x+100, y+98, "Unreadable", S_ROW_WARN);
                    else put_at(s, x+(380-s.w)/2, y+(216-s.h)/2);
                    zones.push_back({x,y,380,216,0,start+i});
                }
                if (n) c.text(40, 617, plain_name(files[pos], 73).c_str(), S_TEXT);
                foot(std::string("B  Back") + (logo ? "" : icons ? "     Y  Covers" : "     Y  Icons") + (n ? "     L/R  Page     A  Adjust" : ""));
            }
            if (!next() || in.down & B) return {};
            if (!logo && in.down & Y) { icons = !icons; break; }
            if (!n) continue;
            const int was = pos;
            if (tapped >= 0 && tapped < n) pos = tapped, in.down |= A;
            if (in.down & R) pos = start+count < n ? start+count : 0;
            else if (in.down & L) pos = start ? start-count : (n-1)/count*count;
            else if (in.moves & RIGHT) pos = (pos+1)%n;
            else if (in.moves & LEFT) pos = (pos+n-1)%n;
            else if (in.moves & UP) pos = std::max(0,pos-3);
            else if (in.moves & DOWN) pos = std::min(n-1,pos+3);
            else if (in.down & A) {
                Shot s;
                s.pixels = false;
                std::string why;
                bool ok = false;
                if (meanwhile(title, "Opening image", [&] {
                    ok = picture::read(dir + "/" + files[pos], s.w, s.h, s.px, why);
                })) {
                    if (!ok) say(title, files[pos] + ": " + why);
                    else {
                        if (logo) { *logo = std::move(s); return {}; }
                        auto frame = adjust(s, home, g);
                        if (!frame.empty()) return frame;
                    }
                }
                fresh = true;
            }
            fresh |= pos != was;
        }
    }
    return {};
}
