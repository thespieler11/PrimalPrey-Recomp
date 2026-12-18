#include <windows.h>
#include "render.hpp"
#include <chrono>
#include <fstream>
#include <memory>
using namespace pp;
using namespace std;
using Clock=chrono::steady_clock;
fs::path home;
Canvas screen(1080,640);
vector<fs::path> animals;
unique_ptr<Model> current;
unsigned selected=0,clip=0;
float angle=.24f;
bool paused=false,smoke=false;
double elapsed=0;
auto tick=Clock::now();

BITMAPINFO bitmap(){
    BITMAPINFO info{};
    auto& b=info.bmiHeader;
    b.biSize=sizeof b;b.biWidth=screen.w;b.biHeight=-screen.h;b.biPlanes=1;b.biBitCount=32;
    return info;
}
void snapshot(){
    ofstream out("preview.bmp",ios::binary);
    auto info=bitmap();
    BITMAPFILEHEADER header{};
    header.bfType=0x4d42;header.bfOffBits=sizeof header+sizeof info.bmiHeader;
    header.bfSize=header.bfOffBits+4*screen.w*screen.h;
    out.write((char*)&header,sizeof header);
    out.write((char*)&info.bmiHeader,sizeof info.bmiHeader);
    out.write((char*)screen.pixels.data(),screen.pixels.size()*4);
    require(bool(out),"preview write failed");
}
int verify(){
    ofstream log("verification.txt");
    int decoded=0,models=0,textures=0,maps=0,frames=0,clips=0,errors=0;
    for(auto& file:fs::recursive_directory_iterator(home)){
        auto path=file.path();
        auto ext=path.extension().wstring();
        try{
            if(!_wcsicmp(ext.c_str(),L".ssm")){
                Reader r(path);Model m(r);
                if(path.parent_path().filename()=="animals"){
                    pp::bind(m,path.parent_path());
                    screen.draw(m,0,.1,angle);
                }
                ++models;frames+=int(m.frames.size());clips+=int(m.clips.size());
                if(!_wcsicmp(path.stem().c_str(),L"t_rex")){
                    log<<"T. rex: "<<m.frames.front().size()<<" vertices, "<<m.faces.size()<<" faces\n";
                    for(auto& c:m.clips)log<<c.name<<" "<<c.keys.size()<<"\n";
                    screen.draw(m,1,0,angle);
                    auto first=screen.pixels;
                    screen.draw(m,1,.145,angle);
                    require(first!=screen.pixels,"static walk");
                    require(count_if(screen.depth.begin(),screen.depth.end(),[](float z){return z>-1e29f;})>10000,"empty render");
                    snapshot();
                    r.bytes.resize(50);r.pos=0;
                    try{Model bad(r);++errors;log<<"truncation accepted\n";}catch(const runtime_error&){}
                }
            }else if(!_wcsicmp(ext.c_str(),L".stx")){
                Reader r(path);if(texture(r).w)++decoded;++textures;
            }else if(!_wcsicmp(ext.c_str(),L".zon")){
                Reader r(path);Zone z(r);++maps;
                log<<path.filename()<<" "<<z.width<<"x"<<z.height<<" scale "<<z.scale<<" tags "<<z.tags.size()
                   <<" start "<<z.start.x<<" "<<z.start.y<<" "<<z.start.z<<"\n";
            }
        }catch(const exception& e){++errors;log<<path.filename()<<" "<<e.what()<<"\n";}
    }
    log<<models<<" models, "<<frames<<" frames, "<<clips<<" clips, "<<textures<<" texture headers ("<<decoded<<" decoded), "<<maps<<" maps, "<<errors<<" errors\n";
    return (!log||errors||models!=113||decoded!=307||textures!=307||maps!=3);
}
void loadAnimal(){
    Reader r(animals.at(selected));current=make_unique<Model>(r);
    pp::bind(*current,animals.at(selected).parent_path());
    clip=0;elapsed=0;
    for(unsigned i=0;i<current->clips.size();++i)if(current->clips[i].name=="walk")clip=i;
    tick=Clock::now();
}
LRESULT CALLBACK windowProc(HWND hwnd,UINT msg,WPARAM key,LPARAM data){
    try{
        switch(msg){
        case WM_DESTROY:PostQuitMessage(0);return 0;
        case WM_ACTIVATEAPP:tick=Clock::now();return 0;
        case WM_TIMER:{
            if(smoke && key==2){DestroyWindow(hwnd);return 0;}
            if(key!=1)return 0;
            auto now=Clock::now();
            if(!paused && GetForegroundWindow()==hwnd && !IsIconic(hwnd)){
                const double dt=clamp(chrono::duration<double>(now-tick).count(),0.0,0.1);
                elapsed=advanceClipTime(elapsed,dt,*current,clip);
                InvalidateRect(hwnd,nullptr,FALSE);
            }
            tick=now;return 0;
        }
        case WM_KEYDOWN:
            if(key==VK_ESCAPE){DestroyWindow(hwnd);return 0;}
            if(key==VK_SPACE){paused=!paused;tick=Clock::now();}
            if(key==VK_LEFT||key==VK_RIGHT)angle+=key==VK_LEFT?-.14f:.14f;
            if(key==VK_TAB && !current->clips.empty()){
                clip=(clip+1)%current->clips.size();
                elapsed=0;
                tick=Clock::now();
            }
            if(key==VK_UP||key==VK_DOWN){
                selected=(selected+(key==VK_UP?animals.size()-1:1))%animals.size();
                loadAnimal();
            }
            InvalidateRect(hwnd,nullptr,FALSE);return 0;
        case WM_PAINT:{
            screen.draw(*current,clip,elapsed,angle);
            auto info=bitmap();RECT area;GetClientRect(hwnd,&area);
            PAINTSTRUCT paint;auto dc=BeginPaint(hwnd,&paint);
            FillRect(dc,&area,(HBRUSH)GetStockObject(BLACK_BRUSH));
            double s=min(double(area.right)/screen.w,double(area.bottom)/screen.h);
            int w=int(s*screen.w),h=int(s*screen.h);
            StretchDIBits(dc,(area.right-w)/2,(area.bottom-h)/2,w,h,0,0,screen.w,screen.h,
                          screen.pixels.data(),&info,DIB_RGB_COLORS,SRCCOPY);
            string label=animals[selected].stem().string()+"    /    "+
                (current->clips.empty()?"static":current->clips[clip].name)+(paused?"    PAUSED":"");
            SetBkMode(dc,TRANSPARENT);SetTextColor(dc,RGB(207,231,216));
            SelectObject(dc,GetStockObject(DEFAULT_GUI_FONT));
            TextOutA(dc,22,18,label.c_str(),int(label.size()));
            const char help[]="Up / Down   animal       Left / Right   rotate       Tab   clip       Space   pause       Esc   exit";
            TextOutA(dc,22,area.bottom-32,help,sizeof(help)-1);
            EndPaint(hwnd,&paint);return 0;
        }}
        return DefWindowProc(hwnd,msg,key,data);
    }catch(const exception& e){MessageBoxA(hwnd,e.what(),"Asset error",MB_ICONERROR);PostQuitMessage(1);return 0;}
}
int WINAPI wWinMain(HINSTANCE app,HINSTANCE,PWSTR args,int show){
    bool test=wstring(args)==L"--verify";
    try{
        wchar_t path[32768];
        const DWORD size = test ? GetEnvironmentVariableW(L"PREY_VERIFY_HOME", path, 32768) : 0;
        if (size) {
            require(size < 32768, "Verification path too long");
            home = fs::path(path);
            require(fs::is_directory(home), "Verification Home directory missing");
            return verify();
        }
        GetModuleFileNameW(nullptr,path,32768);
        auto root=fs::path(path).parent_path();
        while(!fs::exists(root/"Primal Prey"/"Home")){
            require(root!=root.parent_path(),"Cannot locate installed Home directory");root=root.parent_path();
        }
        home=root/"Primal Prey"/"Home";
        if(test)return verify();
        for(auto& file:fs::directory_iterator(home/"models"/"animals")){
            auto p=file.path();
            if(!_wcsicmp(p.extension().c_str(),L".ssm")&&p.stem().string().find("_troph")==string::npos)animals.push_back(p);
        }
        sort(animals.begin(),animals.end());
        for(unsigned i=0;i<animals.size();++i)if(animals[i].stem()=="t_rex")selected=i;
        loadAnimal();
        WNDCLASS wc{};wc.hInstance=app;wc.lpszClassName=L"PreyNative";wc.lpfnWndProc=windowProc;
        wc.hCursor=LoadCursor(nullptr,IDC_ARROW);
        require(RegisterClass(&wc)!=0,"window class");
        auto win=CreateWindow(wc.lpszClassName,L"Primal Prey  /  Native model viewer",WS_OVERLAPPEDWINDOW,
            CW_USEDEFAULT,CW_USEDEFAULT,1100,720,nullptr,nullptr,app,nullptr);
        require(win!=nullptr,"window creation");
        smoke=wstring(args)==L"--smoke";
        ShowWindow(win,show);SetTimer(win,1,16,nullptr);
        if(smoke){
            if(!SetTimer(win,2,1200,nullptr))return 1;
            for(auto key:{VK_TAB,VK_RIGHT,VK_DOWN,VK_UP}){
                SendMessage(win,WM_KEYDOWN,key,0);UpdateWindow(win);
            }
        }
        MSG msg{};
        while(GetMessage(&msg,nullptr,0,0)>0){TranslateMessage(&msg);DispatchMessage(&msg);}
        return int(msg.wParam);
    }catch(const exception& e){
        if(!test)MessageBoxA(nullptr,e.what(),"PreyNative",MB_ICONERROR);
        return 1;
    }
}
