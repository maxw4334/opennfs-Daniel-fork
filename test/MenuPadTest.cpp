#include <initializer_list>
#include "../src/Input/MenuPad.h"
#include <cstdio>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "Failed: %s\n", #expr); return 1; } } while (false)

int main() {
    OpenNFS::MenuPad pad;
    CHECK(!pad.Poll({.accept=true}, 0, 0, 0).accept);
    pad.Poll({}, 0, 0, .01);
    CHECK(pad.Poll({.accept=true}, 0, 0, .02).accept);
    CHECK(!pad.Poll({.accept=true}, 0, 0, 1).accept);
    CHECK(pad.Poll({.back=true}, 0, 0, 2).back);
    CHECK(!pad.Poll({.back=true}, 0, 0, 3).back);
    CHECK(!pad.Poll({}, .4f, 0, 4).right);
    CHECK(pad.Poll({}, .8f, 0, 5).right);
    CHECK(!pad.Poll({}, .45f, 0, 5.2).right);
    CHECK(pad.Poll({}, .7f, .75f, 5.4).right);
    CHECK(pad.Poll({.up=true}, .9f, 0, 5.41).up);
    CHECK(pad.Poll({.down=true}, 0, 0, 5.42).down);
    CHECK(pad.Poll({.left=true}, 0, 0, 5.43).left);
    CHECK(pad.Poll({.right=true}, 0, 0, 5.44).right);
    CHECK(pad.Poll({}, 0, -1, 6).up);
    CHECK(pad.Poll({}, 0, 1, 7).down);
    for (int fps : {30, 60, 120, 240}) {
        pad = {};
        pad.Poll({}, 0, 0, 0);
        int count = 0;
        for (int i = 0; i < fps; ++i)
            count += pad.Poll({.down=true}, 0, 0, double(i)/fps).down;
        CHECK(count >= 7 && count <= 8);
    }
}
