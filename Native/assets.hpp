#pragma once
#include <filesystem>
#include <fstream>
#include <vector>
#include <string>
#include <cmath>
#include <algorithm>
#include <stdexcept>
#include <cstdint>
namespace pp {
namespace fs=std::filesystem;
using namespace std;
inline void require(bool ok,const char* msg){if(!ok) throw runtime_error(msg);}
struct Reader {
    vector<char> bytes;
    size_t pos=0;
    explicit Reader(const fs::path& file){
        auto n=fs::file_size(file);
        require(n<=64000000,"oversize asset");
        bytes.resize(n);
        ifstream in(file,ios::binary);
        require(bool(in.read(bytes.data(),n)),"read failed");
    }
    const char* take(size_t n){
        require(n<=bytes.size()-pos,"truncated record");
        pos+=n;
        return bytes.data()+pos-n;
    }
    template<class T> T get(){T v; memcpy(&v,take(sizeof v),sizeof v);return v;}
    unsigned word(){return get<uint16_t>();}
    unsigned dword(){return get<uint32_t>();}
    float real(){float v=get<float>(); require(isfinite(v)&&abs(v)<1e8f,"invalid float"); return v;}
    string str(){auto n=word(); return string(take(n),n);}
    void magic(const char* s){require(string(take(4),4)==s,"wrong signature");}
};
struct Point {float x,y,z;};
struct Face {unsigned idx[3],group; float uv[6];};
struct Clip {string name; vector<unsigned> keys; vector<float> duration;};
struct Skin {
    unsigned w=0,h=0;
    vector<unsigned> pixels;
};
struct Model {
    vector<vector<pair<unsigned,string>>> groupskins;
    vector<Skin> skin;
    vector<Face> faces;
    vector<string> textures;
    vector<vector<Point>> frames;
    vector<Clip> clips;
    explicit Model(Reader& r){
        r.magic("SSMO"); require(r.dword()==1,"unknown SSM version");
        auto vertices=r.word(), triangles=r.word(), materials=r.word();
        auto count=r.word(), animations=r.word(), groups=r.word();
        auto modelTags=r.word();
        require(vertices && triangles && count && uint64_t(vertices)*count<=r.bytes.size()/12,"invalid counts");
        for(unsigned t=0;t<triangles;++t){
            Face face{};
            for(auto& i:face.idx){i=r.word(); require(i<vertices,"vertex index");}
            r.take(2);
            for(auto& uv:face.uv) uv=r.real();
            face.group=r.word(); require(face.group<groups,"group index");
            r.take(2); faces.push_back(face);
        }
        for(unsigned k=0;k<materials;++k){r.take(4);textures.push_back(r.str());}
        for(unsigned k=0;k<count;++k){
            r.take(8); r.str(); r.take(groups);
            auto& frame=frames.emplace_back();
            frame.reserve(vertices);
            for(unsigned j=0;j<vertices;++j) frame.push_back({r.real(),r.real(),r.real()});
        }
        for(unsigned k=0;k<animations;++k){
            r.take(8); auto n=r.word();
            auto& clip=clips.emplace_back(); clip.name=r.str();
            for(unsigned j=0;j<n;++j){
                auto key=r.word();require(key<count,"frame index");clip.keys.push_back(key);
            }
            for(unsigned j=0;j<n;++j) clip.duration.push_back(r.real());
        }
        for(unsigned k=0;k<groups;++k){
            r.take(8);r.str();
            auto& list=groupskins.emplace_back();
            auto n=r.word();
            for(unsigned j=0;j<n;++j){
                auto id=r.word();require(id<materials,"material index");
                list.emplace_back(id,r.str());
            }
            auto tags=r.word();
            if(tags)r.take(1);
            for(unsigned j=0;j<tags;++j){r.str();r.str();}
        }
        if(modelTags)r.take(1);
        for(unsigned i=0;i<modelTags;++i){r.str();r.str();}
        require(r.pos==r.bytes.size(),"SSM trailing bytes");
    }
};
struct Zone {
    unsigned width,height;
    float scale;
    vector<pair<string,string>> tags;
    Point start;
    explicit Zone(Reader& r){
        r.magic("SMAP");require(r.word()==0x202,"unknown zone version");
        width=r.dword();height=r.dword();scale=r.real();r.take(26);
        auto n=r.dword();
        for(unsigned i=0;i<n;++i){
            auto a=r.word(),b=r.word();
            string key(r.take(a),a);
            tags.emplace_back(key,string(r.take(b),b));
        }
        r.take(10);require(r.str()=="PlayerStart","unexpected first object");
        start={r.real(),r.real(),r.real()};
    }
};
inline Skin texture(Reader& r){
    r.magic("STEX");require(r.dword()==1,"unknown STX version");r.take(8);
    auto w=r.dword(),h=r.dword(),levels=r.dword();
    require(w && h && levels && w<=4096 && h<=4096 && levels<=16,"texture bounds");
    r.take(4);auto tags=r.dword(),regions=r.dword();r.magic("STEX");
    for(unsigned i=0;i<tags;++i){r.str();r.str();}
    for(unsigned i=0;i<regions;++i){
        r.take(2);auto n=r.word(),t=r.word();r.take(8*n);
        for(unsigned j=0;j<t;++j){r.str();r.str();}
    }
    auto format=r.str();
    bool packed=format=="555"||format=="5551";
    unsigned stride=packed?2:3;
    require(packed||format=="888"||format=="8888","pixel format");
    require(r.dword()==w && r.dword()==h,"texture size mismatch");
    r.take(1104);auto n=r.word();
    for(unsigned i=0;i<n;++i){r.str();r.str();}
    require(r.dword()==w && r.dword()==h && r.dword()==w*stride,"mip stride");
    r.take(16);auto offset=r.dword(),alpha=r.dword();r.take(36*(levels-1));
    require(offset==r.pos,"mip offset");
    auto rgb=(const unsigned char*)r.take(w*h*stride);
    const unsigned char* mask=nullptr;
    if(format=="8888"||format=="5551"){require(alpha==r.pos,"alpha offset");mask=(const unsigned char*)r.take(w*h);}
    Skin s{w,h};s.pixels.reserve(w*h);
    for(unsigned i=0;i<w*h;++i){
        unsigned color;
        if(packed){
            unsigned v=rgb[2*i]|(rgb[2*i+1]<<8);
            auto channel=[&](int shift){return ((v>>shift)&31)*255/31;};
            color=(channel(10)<<16)|(channel(5)<<8)|channel(0);
        }else color=(rgb[i*3+2]<<16)|(rgb[i*3+1]<<8)|rgb[i*3];
        bool transparent=mask && mask[i]<(packed?1:128);
        s.pixels.push_back(transparent?0u:0xff000000u|color);
    }
    return s;
}
inline void bind(Model& m,const fs::path& dir){
    m.skin.clear();
    for(auto& list:m.groupskins){
        auto& s=m.skin.emplace_back();
        if(list.empty())continue;
        auto name=m.textures[list[0].first];
        if(name.rfind("file;",0)!=0)continue;
        auto path=dir/fs::path(name.substr(5)).filename();
        if(fs::is_regular_file(path)){Reader r(path);s=texture(r);}
    }
}
}
