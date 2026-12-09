#include "../src/common/dlssg_camera.h"
#include <cstdio>
#define CHECK(test) do { if (!(test)) { std::fprintf(stderr,"failed line %d\n",__LINE__); return 1; } } while(0)
static bool Identity(dlssg::Matrix m) {
    for(int i=0;i<4;++i) for(int j=0;j<4;++j)
        if(!(std::fabs(m.m[i][j]-float(i==j))<.0002f)) return false;
    return true;
}
int main() {
    dlss::CameraSample c[2]{}, prev[2]{};
    for (auto& v:c) {
        v.valid=true; v.right[0]=v.up[1]=v.forward[2]=1;
        auto& p=v.projection;
        p.valid=true; p.tanX=1.37638f; p.tanY=1.42815f;
        p.centerX=-.018f; p.centerY=.06f;
        p.depthA=-.0000008f; p.depthB=.00781f; p.depthInverted=true;
        float n=0,f=0;
        CHECK(dlssg::Planes(p,n,f) && n>.0078f && n<.00782f && f>9700 && f<9900);
        CHECK(Identity(dlssg::Multiply(dlssg::Projection(p),dlssg::Unproject(p))));
    }
    CHECK(dlssg::ResetPair(c,prev));
    prev[0]=c[0]; prev[1]=c[1];
    CHECK(!dlssg::ResetPair(c,prev));
    prev[0].position[0]=.01f;
    auto m=dlssg::Reproject(c[0],prev[0]);
    CHECK(Identity(dlssg::Multiply(m,dlssg::Reproject(prev[0],c[0]))));
    float d=c[0].projection.depthA+c[0].projection.depthB/2;
    CHECK(std::fabs(d*m.m[2][0]+m.m[3][0]+.01f/(2*1.37638f))<1.e-6f);
    prev[1].valid=false; CHECK(dlssg::ResetPair(c,prev));
    auto p=c[0].projection;
    p.depthInverted=false; p.depthA=1.001f; p.depthB=-.1001f;
    float n=0,f=0;
    CHECK(dlssg::Planes(p,n,f) && std::fabs(n-.1f)<.00001f && f>100);
    p.depthB=0; CHECK(!dlssg::Planes(p,n,f));
    std::puts("DLSS-G camera tests passed");
}
