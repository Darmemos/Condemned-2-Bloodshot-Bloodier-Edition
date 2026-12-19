#pragma once
namespace gpu {
inline constexpr const char* kSpotShadowProjection=R"(
{
    float4 shadowProjection;
    float4 shadowLight;
    float4 shadowRange;
};
float4 SpotProject(float4 clipPosition) {
    float3 view=float3((clipPosition.xy-shadowProjection.zw*clipPosition.w)*shadowProjection.xy,clipPosition.w);
    float3 p=view-shadowLight.xyz;
    float a=shadowRange.x/(shadowRange.x-shadowLight.w);
    return float4(p.xy/shadowRange.y,a*(p.z-shadowLight.w),p.z);
}
)";
inline constexpr const char* kSpotShadowReceiver=R"(
float SpotVisibility(float4 projected) {
    if (!all(isfinite(projected)) || projected.w<=shadowLight.w || projected.w>=shadowRange.x) return 1;
    float2 uv=projected.xy/projected.w*float2(.5,-.5)+.5;
    if(any(uv<0)||any(uv>=1))return 1;
    // Compare against the receiver plane at each sample, not the centre depth.
    // A fixed world bias alone produces stripes on sloped walls and floors.
    float receiverDepth=projected.z/projected.w;
    float2 ux=ddx(uv),uy=ddy(uv);
    float zx=ddx(receiverDepth),zy=ddy(receiverDepth);
    float determinant=ux.x*uy.y-ux.y*uy.x;
    float2 gradient=abs(determinant)>1e-12?float2(uy.y*zx-ux.y*zy,ux.x*zy-uy.x*zx)/determinant:0;
    if(!all(isfinite(gradient)))gradient=0;
    float bias=shadowRange.z*shadowLight.w*shadowRange.x/((shadowRange.x-shadowLight.w)*projected.w*projected.w);
    // Reuse the three texel centres on each axis across the nine plane comparisons.
    int2 at=int2(uv*spotSize);
    float3 dx=(float(at.x)+float3(-.5,.5,1.5))/spotSize-uv.x;
    float3 dy=(float(at.y)+float3(-.5,.5,1.5))/spotSize-uv.y;
    float visible=0;
    [unroll]for(int y=-1;y<=1;++y)[unroll]for(int x=-1;x<=1;++x){
        int2 tap=at+int2(x,y);
        float depth=spotShadowDepth.Load(int3(clamp(tap,0,spotSize-1),0));
        float2 delta=float2(dx[x+1],dy[y+1]);
        visible+=any(uint2(tap)>=uint(spotSize)) || receiverDepth+dot(gradient,delta)-bias<=depth;
    }
    return visible/9;
}
)";
}
