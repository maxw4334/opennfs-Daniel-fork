#include "../src/Scene/NFS3Prop.h"
#include "../src/Audio/NFS3/Impact.h"
#include <array>

int main() {
    using namespace OpenNFS;
    glm::vec3 sign[]{{0,0,0},{1,9,.4f}};
    glm::vec3 roof[]{{10,6,-20},{18,6,-20},{18,7,-14}};
    glm::vec3 slab[]{{0,0,0},{5,1,4}};
    if (IsStructuralSpan(sign) || !IsStructuralSpan(roof) || !IsStructuralSpan(slab)) return 1;
    NFS3::Impact impact;
    std::array<float, 1024> block{};
    impact.Post(.8f, 0);
    impact.Post(10, 80);
    impact.Mix(block);
    for (auto x : block) if (x != 0) return 2;
    impact.Post(10, 3);
    impact.Mix(block);
    float peak = 0;
    for (unsigned i=0;i<block.size();i+=2) {
        if (block[i] != block[i+1] || !std::isfinite(block[i]) || std::abs(block[i]) > 1) return 3;
        peak = std::max(peak, std::abs(block[i]));
    }
    if (peak < .2f) return 4;
    for (int i=0;i<30;++i) { block.fill(0); impact.Mix(block); }
    for (auto x : block) if (x != 0) return 5;
}
