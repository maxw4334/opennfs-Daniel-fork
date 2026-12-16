#include "../src/Audio/SirenPlayback.h"
#include "../src/Audio/SkidPlayback.h"
#include <fstream>

int main(int argc, char **argv) {
    using namespace OpenNFS;
    auto render=[](AudioSource &source,int blocks) {
        float peak=0;
        float stereo[882]{};
        while(blocks-->0) {
            source.Render(stereo);
            for (auto x:stereo) {
                if (!std::isfinite(x) || std::abs(x)>1) throw std::runtime_error("Invalid output");
                peak=std::max(peak,std::abs(x));
            }
        }
        return peak;
    };
    SirenPlayback fallback;
    if (render(fallback,10)!=0) return 1;
    fallback.Set(1,0);
    if (render(fallback,50)<.02f) return 2;
    // Optional integration run with the player's gamedata/audio directory.
    if(argc!=2) return 0;
    std::filesystem::path root(argv[1]);
    SkidPlayback skid(root/"sfx/gen.bnk",1,SkidPlayback::PcSquealSlot);
    if (render(skid,800)!=0) return 3;
    skid.Update(0,.8f,7,0);
    if(render(skid,80)<.04f) return 4;
    for(int i=0;i<9;++i) {
        SirenPlayback player;
        player.radio.Load(root,"trk00"+std::to_string(i));
        if (!player.radio.Ready()) return 5;
        player.Set(.8f,.4f);
        if(render(player,500)<.03f) return 6;
        player.Set(0,0);
        render(player,50);
        for(int j=0;j<3;++j) {
            auto cue=[&](float dt,int cop,int tickets,bool arrest) {
                player.radio.Update(dt,cop,10,210,tickets,arrest,1);
                return render(player,500)>.02f;
            };
            if(!cue(.1f,j,j,false) || !cue(5,j,j,false) || !cue(8,j,j,false)) return 7;
            player.radio.Update(8,j,50,60,j,false,1,true);
            if(render(player,500)<.02f) return 10;
            if(!cue(.1f,-1,j,false) || !cue(.1f,j,j,false)) return 8;
            if(!cue(.1f,-1,std::min(j+1,2),j==2)) return 9;
        }
    }
}
