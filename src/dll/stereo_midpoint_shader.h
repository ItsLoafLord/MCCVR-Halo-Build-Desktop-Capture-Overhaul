#pragma once

// RGB is in headset signal space. Each group estimates the symmetric displacement
// of one 16x16 block. Both temporal samples always come from the same eye slice.
inline constexpr char kStereoMidpointCs[] = R"(
Texture2DArray<float4> older : register(t0);
Texture2DArray<float4> newer : register(t1);
Texture2DArray<float4> truth : register(t2);
#ifdef VALIDATE
RWTexture2DArray<float2> errors : register(u0);
#else
RWTexture2DArray<float4> outputImage : register(u0);
#endif
groupshared float costs[64];
groupshared int2 bestShift;

float3 readEye(Texture2DArray<float4> image, int2 p, uint eye, int2 last) {
    return image.Load(int4(clamp(p, int2(0,0), last), eye, 0)).rgb;
}
float luma(float3 c) { return dot(c, float3(.299,.587,.114)); }

[numthreads(8,8,1)]
void main(uint3 group : SV_GroupID, uint3 local : SV_GroupThreadID, uint lane : SV_GroupIndex) {
    uint w,h,n;
    older.GetDimensions(w,h,n);
    int2 last = int2(w-1,h-1);
    int2 origin = int2(group.xy)*16;
    int2 centre = origin+8;
    int2 d = (int2(lane%7,lane/7)-3)*2;
    float cost = 100;
    if (lane < 49) {
        cost = .0001 * dot(float2(d),float2(d));
        [unroll] for (int y=-4; y<=4; y+=4)
        [unroll] for (int x=-4; x<=4; x+=4) {
            int2 p = centre+int2(x,y);
            cost += abs(luma(readEye(older,p-d,group.z,last))-luma(readEye(newer,p+d,group.z,last)));
        }
    }
    costs[lane]=cost;
    GroupMemoryBarrierWithGroupSync();
    if (lane==0) {
        uint best=24;
        for (uint i=0;i<49;++i) if (costs[i]<costs[best]) best=i;
        bestShift=(int2(best%7,best/7)-3)*2;
    }
    GroupMemoryBarrierWithGroupSync();
#ifdef VALIDATE
    if (lane!=0) return;
    int2 p=min(centre,last);
    float3 estimate=.5*(readEye(older,p-bestShift,group.z,last)+readEye(newer,p+bestShift,group.z,last));
    float3 actual=readEye(truth,p,group.z,last);
    errors[group]=float2(abs(luma(estimate)-luma(actual)),abs(luma(readEye(older,p,group.z,last))-luma(actual)));
#else
    [unroll] for (int j=0;j<2;++j)
    [unroll] for (int i=0;i<2;++i) {
        int2 p=origin+int2(local.xy)*2+int2(i,j);
        if (all(p<=last))
            outputImage[uint3(p,group.z)]=float4(.5*(readEye(older,p-bestShift,group.z,last)+readEye(newer,p+bestShift,group.z,last)),1);
    }
#endif
}
)";
