#include "../src/Menu/ReleaseChoice.h"
int main() {
    using OpenNFS::ChooseRelease;
    auto valid = [](auto const &id) { return id != "bad"; };
    auto a = ChooseRelease({"traffic/a","knoc","bad","zdiab","zf355"}, {".cache","zzztr01a","zzztr00a"}, "", "", valid);
    if (a.car != "zdiab" || a.track != "zzztr00a") return 1;
    auto b = ChooseRelease({"a","b"}, {"t1","t2"}, "b", "t2", valid);
    if (b.car != "b" || b.track != "t2") return 2;
    if (ChooseRelease({"bad","traffic/pursuit"}, {"t"}, "", "", valid).Available()) return 3;
    if (ChooseRelease({"c"}, {"",".cache"}, "", "", valid).Available()) return 4;
    if (ChooseRelease({}, {"t"}, "", "", valid).Available()) return 5;
    return 0;
}
