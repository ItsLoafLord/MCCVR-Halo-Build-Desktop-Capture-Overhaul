#include "../src/common/dlssg_camera.h"
#include "../src/common/halo2_saber_dlss.h"
#include <cstdio>
#include <random>
#define CHECK(test) do { if (!(test)) { std::fprintf(stderr,"failed line %d\n",__LINE__); return 1; } } while(0)
static bool Identity(dlssg::Matrix m) {
    for(int i=0;i<4;++i) for(int j=0;j<4;++j)
        if(!(std::fabs(m.m[i][j]-float(i==j))<.0002f)) return false;
    return true;
}
int main() {
    {
        Halo2CameraBasis eye{};
        eye.position[0]=10; eye.position[1]=20; eye.position[2]=30;
        eye.forward[0]=eye.up[2]=1;
        Halo2SaberCameraConstants constants{1000,2,3,.1f};
        Halo2SaberViewMatrix camera{};
        CHECK(Halo2BuildSaberViewMatrix(eye,constants,camera));
        float projection[16]{};
        projection[0]=.81f; projection[5]=1.07f;
        projection[10]=-.00001f; projection[11]=1; projection[14]=.05f;
        float view[16]{},product[16]{};
        Halo2SaberViewWithoutTranslation(camera.m,view);
        Halo2MultiplyMatrix4x4(view,projection,product);
        auto valid=[&] { return Halo2SaberEyeGeometryValid(eye,constants,camera.m,projection,product); };
        CHECK(valid());
        auto c=dlss::MakeCameraSample(camera.m+12,camera.m+8,camera.m+4,projection,0,0);
        CHECK(c.valid && c.position[0]>1030 && c.forward[0]==1 && c.up[1]==1);
        CHECK(c.projection.depthInverted && Identity(dlssg::Reproject(c,c)));
        camera.m[12]+=.064f; CHECK(!valid());
        CHECK(Halo2BuildSaberViewMatrix(eye,constants,camera));
        product[5]+=.12f; CHECK(!valid());
        Halo2MultiplyMatrix4x4(view,projection,product);
        projection[14]=0; CHECK(!valid());
        projection[10]=1; projection[14]=-.05f;
        Halo2MultiplyMatrix4x4(view,projection,product);
        CHECK(!valid());
    }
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
    // Compare both pixel and NGX-normalized motion against the independent
    // clip transform. Exercise native and reduced depth with both depth conventions.
    for (unsigned height : {2304u, 1836u})
    {
        constexpr unsigned width = 2112;
        float scale[2]{};
        dlssg::SetMotionScale(scale,width,height);
        std::mt19937 randomEngine(12);
        auto num=[&](){return std::uniform_real_distribution<float>(-1,1)(randomEngine);};
        float worst=0;
        for(int i=0;i<20000;i++){
           auto camera=[&](){
               dlss::CameraSample c{}; c.valid=true;
               float a=num()*.1f;
               c.right[0]=c.forward[2]=cosf(a); c.up[1]=1;
               c.right[2]=-sinf(a); c.forward[0]=sinf(a);
               c.position[0]=num()*.1f; c.position[1]=num()*.1f; c.position[2]=num()*.1f;
               auto& p=c.projection;p.valid=true;p.depthInverted=i%2;
               p.depthA=i%2?-.0000008f:1.0002f; p.depthB=i%2?.00781f:-.02f;
               p.tanX=1.37638f; p.tanY=1.42815f;
               p.centerX=num()*.05f; p.centerY=num()*.05f;
               return c;
           };
           auto c=camera(),b=camera();
           float z=2.f+1.5f*num(),x=num()*.95f,y=num()*.95f;
           float uv[4]={x,y,c.projection.depthA+c.projection.depthB/z,1},v[4]{};
           float mvx,mvy;
           CHECK(dlss::ReprojectPixel(c,b,.5f*(x+1),.5f*(1-y),uv[2],width,height,mvx,mvy));
           auto m=dlssg::Reproject(c,b);
           for(int j=0;j<4;j++)for(int k=0;k<4;k++)v[j]+=uv[k]*m.m[k][j];
           const float du=(v[0]/v[3]-x)*.5f, dv=(y-v[1]/v[3])*.5f;
           CHECK(std::fabs(du-mvx*scale[0])<1e-5f);
           CHECK(std::fabs(dv-mvy*scale[1])<1e-5f);
           float err=std::max(std::fabs(du*width-mvx),std::fabs(dv*height-mvy));
           CHECK(err<.01f);
           worst=std::max(worst,err);
        }
        std::printf("%ux%u: 20,000 camera transforms, maximum component error %.6f px\n",width,height,worst);
    }
    std::puts("DLSS-G camera tests passed");
}
