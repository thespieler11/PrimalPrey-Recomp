#pragma once
#include "assets.hpp"
#include "core/playback.hpp"
#include <algorithm>
#include <cmath>
namespace pp {
using namespace std;
struct Canvas {
    int w,h;
    vector<unsigned> pixels;
    vector<float> depth;
    Canvas(int width,int height):w(width),h(height),pixels(w*h),depth(w*h){}
    static bool groupInBounds(const Model& model,unsigned group) noexcept {
        if(group<model.groupFlags0.size()){
            const std::uint32_t flags0=model.groupFlags0[group];
            return (flags0&0x08u)==0u && (flags0&0x02u)!=0u;
        }
        return true;
    }
    static bool groupVisible(const Model& model,unsigned frame,unsigned group) noexcept {
        if(group<model.groupFlags0.size() && (model.groupFlags0[group]&0x02u)==0u)return false;
        if(frame<model.frameInfo.size()){
            const auto& gb=model.frameInfo[frame].groupBytes;
            if(group<gb.size() && gb[group]==0u)return false;
        }
        return true;
    }
    void triangle(Point a,Point b,Point c,const Face& face,const Skin& skin){
        unsigned group=face.group;
        const float ux=b.x-a.x,uy=b.y-a.y,uz=b.z-a.z;
        const float vx=c.x-a.x,vy=c.y-a.y,vz=c.z-a.z;
        float nx=uy*vz-uz*vy,ny=uz*vx-ux*vz,nz=ux*vy-uy*vx;
        if(abs(nz)<.001f)return;
        float l=abs(.28f*nx+.73f*ny-.61f*nz)/sqrt(nx*nx+ny*ny+nz*nz);
        float intensity=.28f+.72f*l;
        unsigned palette[]={0x8eb5a5,0xc1d4bc,0xe6b477,0x89a5aa};
        auto col=palette[group%4];
        auto channel=[&](int shift){return min(255u,unsigned(((col>>shift)&255)*intensity))<<shift;};
        unsigned color=channel(16)|channel(8)|channel(0);
        int xmax=min(w-1,int(max({a.x,b.x,c.x}))),ymax=min(h-1,int(max({a.y,b.y,c.y})));
        int xmin=max(0,int(min({a.x,b.x,c.x}))),ymin=max(0,int(min({a.y,b.y,c.y})));
        for(int y=ymin;y<=ymax;++y)for(int x=xmin;x<=xmax;++x){
            float dx=x+.5f-a.x,dy=y+.5f-a.y;
            float s=(dx*vy-dy*vx)/nz,t=(dy*ux-dx*uy)/nz;
            if(s<0||t<0||s+t>1)continue;
            float z=a.z+s*uz+t*vz;
            int k=y*w+x;
            if(z<=depth[k])continue;
            if(skin.w){
                auto coord=[&](int d,unsigned size){
                    float uv=(1-s-t)*face.uv[d]+s*face.uv[d+2]+t*face.uv[d+4];
                    return min(size-1,unsigned((uv-floor(uv))*size));
                };
                col=skin.pixels[coord(1,skin.h)*skin.w+coord(0,skin.w)];
                if(!col)continue;
                intensity=.63f+.48f*l;
                color=channel(16)|channel(8)|channel(0);
            }
            pixels[k]=color;depth[k]=z;
        }
    }
    void draw(const Model& model,unsigned clip,double seconds,float angle,
              PlaybackOptions playback={}){
        fill(depth.begin(),depth.end(),-1e30f);
        for(int y=0;y<h;++y)fill_n(pixels.begin()+w*y,w,0x0c161d+0x010101*(y*17/h));
        if(model.frames.empty()||model.frames[0].empty())return;
        const PlaybackSample sample=sampleClip(model,clip,seconds,playback);
        const unsigned a=sample.frameA;
        const unsigned b=sample.frameB;
        const float mix=sample.mix;
        if(a>=model.frames.size()||model.frames[a].empty())return;
        const bool interp=sample.hasNextFrame&&mix!=0.0f&&a!=b&&
            b<model.frames.size()&&model.frames[b].size()==model.frames[a].size();
        Point lo{},hi{};
        bool hasBounds=false;
        auto include=[&](Point p){
            if(!hasBounds){lo=hi=p;hasBounds=true;}
            else{
                lo={min(lo.x,p.x),min(lo.y,p.y),min(lo.z,p.z)};
                hi={max(hi.x,p.x),max(hi.y,p.y),max(hi.z,p.z)};
            }
        };
        for(const auto& f:model.faces){
            if(!groupInBounds(model,f.group))continue;
            for(unsigned idx:f.idx)if(idx<model.frames[0].size())include(model.frames[0][idx]);
        }
        if(!hasBounds){
            for(auto p:model.frames[0])include(p);
        }
        const float scale=min(.81f*w/max({.001f,hi.y-lo.y,hi.x-lo.x}),.69f*h/max(.001f,hi.z-lo.z));
        const float cs=cos(angle),sn=sin(angle);
        const auto& vertsA=model.frames[a];
        const auto& vertsB=interp?model.frames[b]:vertsA;
        const float cx=(hi.x+lo.x)*.5f,cy=(hi.y+lo.y)*.5f,cz=(hi.z+lo.z)*.5f;
        vector<Point> projected;
        projected.reserve(vertsA.size());
        for(size_t i=0;i<vertsA.size();++i){
            const Point p=vertsA[i];
            float x=p.x-cx,y=p.y-cy,z=p.z-cz;
            if(interp){
                const Point q=vertsB[i];
                x=p.x+(q.x-p.x)*mix-cx;
                y=p.y+(q.y-p.y)*mix-cy;
                z=p.z+(q.z-p.z)*mix-cz;
            }
            float d=x*cs-y*sn;
            projected.push_back({clamp(w*.5f+scale*(y*cs+x*sn),-1e5f,1e5f),
                clamp(h*.51f+scale*(d*.14f-z*.99f),-1e5f,1e5f),scale*(d*.99f+z*.14f)});
        }
        static const Skin fallback;
        for(auto& f:model.faces){
            if(!groupVisible(model,a,f.group))continue;
            if(f.idx[0]>=projected.size()||f.idx[1]>=projected.size()||f.idx[2]>=projected.size())continue;
            triangle(projected[f.idx[0]],projected[f.idx[1]],projected[f.idx[2]],f,f.group<model.skin.size()?model.skin[f.group]:fallback);
        }
    }
};
}
