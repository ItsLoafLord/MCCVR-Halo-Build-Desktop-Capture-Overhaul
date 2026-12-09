#pragma once

// Each eye has separate endpoints, motion estimates and output.
inline constexpr char kStereoOpticalFlowCs[] = R"(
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

// Symmetric optical flow. Use the shared search as a starting estimate,
// then solve the RGB brightness equations at each pixel. A one-pixel
// correction can resolve motion between the coarse two-pixel steps.
float3 midpoint(int2 p, int2 origin, uint eye, int2 last) {
    float2 f = float2(p-origin)/16.0;
    float3 recent = readEye(newer,p,eye,last);
    float3 prior = readEye(older,p,eye,last);
    int2 seed = int2(0,0);
    float best = luma(abs(prior-recent));
    float3 sum=0;
    float weights=0;
    [unroll] for (int corner=0; corner<4; ++corner) {
        float wx = (corner & 1) ? f.x : 1-f.x;
        float wy = (corner & 2) ? f.y : 1-f.y;
        int2 d = shifts[corner];
        float3 a = readEye(older,p-d,eye,last);
        float3 b = readEye(newer,p+d,eye,last);
        float mismatch=luma(abs(a-b));
        float confidence=1/(1+100*mismatch*mismatch);
        float weight=wx*wy*confidence*confidence;
        sum+=weight*(a+b)*.5;
        weights+=weight;
        float score = mismatch * (2-wx*wy);
        if (score < best) { best=score; seed=d; }
    }
    int2 x=int2(1,0), y=int2(0,1);
    int2 u=p-seed, v=p+seed;
    float3 a0=readEye(older,u,eye,last), b0=readEye(newer,v,eye,last);
    float3 gx=.5*(readEye(older,u+x,eye,last)-readEye(older,u-x,eye,last)
                +readEye(newer,v+x,eye,last)-readEye(newer,v-x,eye,last));
    float3 gy=.5*(readEye(older,u+y,eye,last)-readEye(older,u-y,eye,last)
                +readEye(newer,v+y,eye,last)-readEye(newer,v-y,eye,last));
    float xx=dot(gx,gx)+.00001, yy=dot(gy,gy)+.00001, xy=dot(gx,gy);
    float2 rhs=float2(dot(gx,a0-b0),dot(gy,a0-b0));
    float2 delta=float2(yy*rhs.x-xy*rhs.y,xx*rhs.y-xy*rhs.x)/max(xx*yy-xy*xy,1e-10);
    int2 flow=seed+int2(round(clamp(delta,-1.0,1.0)));
    float3 a=readEye(older,p-flow,eye,last), b=readEye(newer,p+flow,eye,last);
    if (luma(abs(a-b)) >= luma(abs(a0-b0))) { flow=seed; a=a0; b=b0; }
    if (any(p-abs(flow)<0) || any(p+abs(flow)>last)) return recent;

    // Reject accidental colour matches on opposite sides of a silhouette.
    // A small cross must agree in both images, including at workgroup seams.
    float residual=luma(abs(a-b));
    float crossError=0;
    [unroll] for (int k=0;k<4;++k) {
        int2 offset=(k<2 ? x : y)*(k%2==0 ? 1 : -1);
        crossError+=luma(abs(readEye(older,p-flow+offset,eye,last)
                           -readEye(newer,p+flow+offset,eye,last)));
    }
    float error=max(residual,.25*crossError);
    // Preserve an exact local correspondence. With ambiguous motion, pool
    // the refined result with neighbouring estimates instead of snapping
    // from one motion vector to another at a player or scenery edge.
    float3 refined=.5*(a+b);
    float trust=1/(1+1600*error*error);
    sum+=trust*refined;
    weights+=trust;
    float3 pooled=lerp(recent,sum/max(weights,1e-6),smoothstep(.025,.275,weights));
    return lerp(refined,pooled,smoothstep(0,.012,error));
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
