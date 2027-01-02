// Run from the repository root with g++ -std=c++20 tests/steamgrid.cpp src/icon/steamgrid.cpp -o /tmp/sgtest && /tmp/sgtest
#include "../src/icon/steamgrid.h"
#include "../src/icon/shot.h"
#include <cassert>
#include <filesystem>

struct Mock : icon::Net {
    int status = 200, calls = 0;
    int get(const std::string &host, const std::string &path, std::string &body, std::string &) override {
        ++calls;
        if (host == "www.steamgriddb.com") {
            assert(pass == "Bearer test");
            if (path == "/api/v2/search/autocomplete/A%20%26%20B") body = R"({"success":true,"data":[{"id":42,"name":"A & B"}]})";
            else {
                assert(path.starts_with("/api/v2/grids/game/42?") || path.starts_with("/api/v2/icons/game/42?"));
                body = R"({"success":true,"data":[{"url":"portrait"},{"url":"wide","width":460,"height":215},{"url":"bad","nsfw":true}]})";
            }
        } else {
            assert(host == "cdn2.steamgriddb.com" && pass.empty());
            body = "image";
        }
        return status;
    }
};
int main() {
    using icon::PreviewBatch;
    for (int n : {1, 47, 48, 49, 96, 230}) {
        for (int i = 1; i <= n; ++i) {
            PreviewBatch b((i-1)/48, n);
            assert(b.progress(i-b.first) == std::to_string(i) + "/" + std::to_string(std::min(n, ((i+47)/48)*48)) + " (" + std::to_string(n) + ")");
        }
    }
    Mock net;
    std::vector<icon::Match> titles;
    std::vector<icon::Artwork> art;
    std::string why, file;
    assert(icon::matches(net, "test", "A & B", titles, why) && titles.size()==1 && titles[0].id==42);
    assert(icon::gallery(net, "test", 42, icon::Grids, art, why) && art.size()==2 && art[0].url=="wide");
    assert(icon::gallery(net, "test", 42, icon::Icons, art, why) && art[0].url=="portrait");
    assert(icon::image_file(net, "https://cdn2.steamgriddb.com/abc", file, why) && file=="image");
    assert(!icon::image_file(net, "https://cdn2.steamgriddb.com.evil/abc", file, why));
    assert(!icon::image_file(net, "https://cdn2.steamgriddb.com/abc\r\n", file, why) && net.calls==4);
    net.status=401;
    assert(!icon::matches(net, "test", "A & B", titles, why) && why.find("key")!=why.npos && net.pass.empty());
    net.status=429;
    assert(!icon::matches(net, "test", "A & B", titles, why) && why.find("limit")!=why.npos);
    char dir[]="/tmp/sgdb-XXXXXX";
    assert(mkdtemp(dir));
    assert(icon::steamgrid_save_key(dir,"first") && icon::steamgrid_save_key(dir,"second"));
    assert(icon::steamgrid_key(dir)=="second" && !icon::steamgrid_save_key(dir,"\ninvalid"));
    assert(icon::steamgrid_save_key(dir,"") && icon::steamgrid_key(dir).empty());
    std::filesystem::remove(dir);
    icon::Shot s{"",512,256,std::vector<u32>(512*256)};
    for (int i=0;i<512*256;i++) s.px[i]=0xff000000u+i;
    for (int w : {240,256}) {
        int h=w==240?135:256;
        std::vector<u32> pixels(w*h);
        icon::icon_detail::draw(pixels,s,100,0,w,h,0,0,w,h,w);
        for (int y=0;y<h;y++) for (int x=0;x<w;x++) assert(pixels[y*w+x]==s.px[y*512+100+x]);
    }
}
