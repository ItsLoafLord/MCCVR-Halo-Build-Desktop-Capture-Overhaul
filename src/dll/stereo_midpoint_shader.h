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

// Adjacent workgroups independently evaluate the same displacement at their
// common corners. Blend hypotheses in colour space so a player and a wall can
// both contribute their own motion without inventing an intermediate velocity.
inline constexpr char kOverlappingStereoMidpointCs[] = R"(
Texture2DArray<float4> older : register(t0);
Texture2DArray<float4> newer : register(t1);
Texture2DArray<float4> truth : register(t2);
#ifdef VALIDATE
RWTexture2DArray<float2> errors : register(u0);
#else
RWTexture2DArray<float4> outputImage : register(u0);
#endif
groupshared float costs[64];
groupshared int2 shifts[4];

float3 readEye(Texture2DArray<float4> image, int2 p, uint eye, int2 last) {
    return image.Load(int4(clamp(p,int2(0,0),last),eye,0)).rgb;
}
float luma(float3 c) { return dot(c,float3(.299,.587,.114)); }

float3 midpoint(int2 p, int2 origin, uint eye, int2 last) {
    float2 f = float2(p-origin)/16.0;
    float3 sum = 0;
    float weights = 0;
    [unroll] for (int corner=0; corner<4; ++corner) {
        float wx = (corner & 1) ? f.x : 1-f.x;
        float wy = (corner & 2) ? f.y : 1-f.y;
        int2 d = shifts[corner];
        float3 a = readEye(older,p-d,eye,last);
        float3 b = readEye(newer,p+d,eye,last);
        float mismatch = luma(abs(a-b));
        float confidence = 1/(1+100*mismatch*mismatch);
        float weight = wx*wy*confidence*confidence;
        weights += weight;
        sum += weight*(a+b)*.5;
    }
    // Where no two endpoints agree, prefer a real silhouette. Continuous
    // confidence avoids turning rejection into another visible block edge.
    float3 recent = readEye(newer,p,eye,last);
    return lerp(recent,sum/max(weights,1e-6),smoothstep(.025,.25,weights));
}
[numthreads(8,8,1)]
void main(uint3 group : SV_GroupID, uint3 local : SV_GroupThreadID, uint lane : SV_GroupIndex) {
    uint w,h,n;
    older.GetDimensions(w,h,n);
    int2 last = int2(w-1,h-1);
    int2 origin = int2(group.xy)*16;
    int2 d = (int2(lane%7,lane/7)-3)*2;
    [unroll] for (int corner=0; corner<4; ++corner) {
        int2 centre = origin + int2(corner&1,corner>>1)*16;
        float cost = 100;
        if (lane<49) {
            cost = .0001*dot(float2(d),float2(d));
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
            shifts[corner]=(int2(best%7,best/7)-3)*2;
        }
        GroupMemoryBarrierWithGroupSync();
    }
#ifdef VALIDATE
    if (lane!=0) return;
    int2 p=min(origin+8,last);
    float actual=luma(readEye(truth,p,group.z,last));
    errors[group]=float2(abs(luma(midpoint(p,origin,group.z,last))-actual),
                         abs(luma(readEye(older,p,group.z,last))-actual));
#else
    [unroll] for (int j=0;j<2;++j)
    [unroll] for (int i=0;i<2;++i) {
        int2 p=origin+int2(local.xy)*2+int2(i,j);
        if (all(p<=last)) outputImage[uint3(p,group.z)]=float4(midpoint(p,origin,group.z,last),1);
    }
#endif
}
)";
