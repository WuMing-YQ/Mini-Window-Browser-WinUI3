#include <winsock2.h>
#include "Test.h"
#include "../browser/PhonePreview.h"
#include <fcntl.h>
#include <io.h>
#include "TestFiles.h"
#include "../browser/AdbBrowser.h"
#include <winrt/Windows.Data.Json.h>
#include <wil/resource.h>
#include <future>
#include <sstream>

// The child process is a copy of this test binary. No real adb daemon or
// Android device is involved. A local socket stands in for "adb forward".
int FakeAdb(int argc,char** argv) {
    std::string args;
    for(int i=1;i<argc;++i)args+=(i==1?"":" ")+std::string(argv[i]);
    std::filesystem::path dir=std::filesystem::path(argv[0]).parent_path();
    std::ofstream(dir/"calls",std::ios::app)<<args<<"\n";
    if(args=="devices"){
        std::cout<<"List of devices attached\nA\tdevice\nB\tunauthorized\nC\toffline\nD\tdevice\n";
        return 0;
    }
    if(!args.starts_with("-s D "))return 1;
    args.erase(0,5);
    if(args=="exec-out screencap -p"){
        _setmode(_fileno(stdout),_O_BINARY);
        std::cout<<"\x89PNG\r\n\x1a\n"<<std::string(300000,'\0');
        return 0;
    }
    if(args=="shell input tap 540 1120")return 0;
    if(args=="shell am get-current-user")std::cout<<"10\n";
    else if(args=="shell pm list packages --user 10 io.miniwindow.screen"){
        std::cout<<"package:io.miniwindow.screen.other\n";
        if(exists(dir/"installed"))std::cout<<"package:io.miniwindow.screen\n";
    }else if(args=="shell dumpsys package io.miniwindow.screen"){
        std::cout<<"    versionCode="<<Bytes(dir/"installed")<<" minSdk=26 targetSdk=35\n";
    }else if(args.starts_with("install --user 10 ")||args.starts_with("install -r --user 10 ")){
        std::ofstream(dir/"installed")<<"2";std::cout<<"Success\n";
    }else if(args.starts_with("shell am start -W --user 10 -n io.miniwindow.screen/.ScreenActivity --es session ")){
        std::ofstream(dir/"key")<<argv[argc-1];
    }else if(args=="forward tcp:0 localabstract:miniwindow."+Bytes(dir/"key"))std::cout<<Bytes(dir/"port")<<"\n";
    else if(args=="shell am force-stop --user 10 io.miniwindow.screen")return 0;
    else if(args!="forward --remove tcp:"+Bytes(dir/"port"))return 1;
    return 0;
}

void AdbTests(){
    using namespace miniwindow;
    using namespace winrt::Windows::Data::Json;
    TestDirectory fixture;
    auto dir=fixture.path;
    wchar_t exe[32768]{}, path[32768]{};
    GetModuleFileNameW(nullptr,exe,ARRAYSIZE(exe));
    std::filesystem::copy_file(exe,dir/"adb.exe");
    GetEnvironmentVariableW(L"PATH",path,ARRAYSIZE(path));
    auto restore=wil::scope_exit([&]{SetEnvironmentVariableW(L"PATH",path);});
    CHECK(SetEnvironmentVariableW(L"PATH",dir.c_str()));
    auto list=AdbBrowser::Devices();
    CHECK(list.devices.size()==2&&list.devices[0]==L"A"&&list.devices[1]==L"D");
    for(auto [width,expected]:{std::pair{320,3},std::pair{650,6},std::pair{1080,9}}){
        const int columns=PhoneActionColumns(width);
        CHECK(columns==expected);
        int cells=0;
        for(int i=0;i<9;++i){
            int span=PhoneActionSpan(columns,i);
            CHECK((cells%columns)+span<=columns);
            cells+=span;
        }
        CHECK(cells%columns==0);
    }
    auto center=PhonePixel(240,300,480,600,1080,2240);
    CHECK(center&&center->x==540&&center->y==1120);
    CHECK(!PhonePixel(10,300,480,600,1080,2240));
    CHECK(!PhonePixel(240,10,480,600,2240,1080));
    CHECK(!PhonePixel(240,300,0,600,1080,2240));
    auto landscape=PhonePixel(120,300,480,600,2240,1080);
    CHECK(landscape&&landscape->x==560&&landscape->y==540);
    CHECK(AdbBrowser::Screenshot(L"D",{}).size()==300008);
    AdbBrowser::Tap(L"D",*center,{});
    CHECK(Bytes(dir/"calls").find("-s D shell input tap 540 1120")!=std::string::npos);
    WSADATA data{};
    CHECK(WSAStartup(MAKEWORD(2,2),&data)==0);
    auto cleanup=wil::scope_exit([]{WSACleanup();});
    auto listener=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);
    auto close=wil::scope_exit([&]{closesocket(listener);});
    sockaddr_in addr{};
    addr.sin_family=AF_INET;
    addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    CHECK(bind(listener,reinterpret_cast<sockaddr*>(&addr),sizeof(addr))==0);
    int size=sizeof(addr);
    CHECK(getsockname(listener,reinterpret_cast<sockaddr*>(&addr),&size)==0);
    CHECK(listen(listener,1)==0);
    std::ofstream(dir/"port")<<ntohs(addr.sin_port);
    std::ofstream(dir/"MiniWindowScreen.apk")<<"fixture";
    std::ofstream(dir/"MiniWindowScreen.version")<<"2";
    for(int i=0;i<4;++i){
        if(i==2)std::ofstream(dir/"installed")<<"1";
        if(i==3)std::ofstream(dir/"installed")<<"3";
        std::ofstream(dir/"calls").close();
        std::promise<PhoneEvent> page,disconnected;
        {
            AdbBrowser phone(dir,L"D",[&](PhoneEvent e){
                if(e.tab)page.set_value(e);
                else if(!e.connected && e.status.find(L"正在")!=0)disconnected.set_value(e);
            });
            std::vector<xiaochuang::TabData> tabs(2);
            const std::wstring url=L"https://example.org/?q=中文&a=1#end";
            phone.Command(i==0?L"desktop":L"mobile");
            CHECK(phone.SyncTabs(tabs,1).ok);
            CHECK(phone.Navigate(url).ok);
            phone.ExecuteMedia(MediaCommand::HoldForward,4);
            phone.ExecuteMedia(MediaCommand::StopHold,4);
            phone.Command(L"back");
            fd_set fds;
            FD_ZERO(&fds);FD_SET(listener,&fds);
            timeval wait{8,0};
            CHECK(select(0,&fds,nullptr,nullptr,&wait)==1);
            auto client=accept(listener,nullptr,nullptr);
            auto release=wil::scope_exit([&]{closesocket(client);});
            DWORD timeout=4000;
            setsockopt(client,SOL_SOCKET,SO_RCVTIMEO,reinterpret_cast<char*>(&timeout),sizeof(timeout));
            auto key=Bytes(dir/"key")+"\n";
            CHECK(key.size()==33);
            CHECK(send(client,key.data(),33,0)==33);
            auto read=[&]{
                std::string line;
                for(char c;recv(client,&c,1,0)==1 && c!='\n';)line+=c;
                CHECK(!line.empty());
                return JsonObject::Parse(winrt::to_hstring(line));
            };
            CHECK(read().GetNamedString(L"op")==(i==0?L"desktop":L"mobile"));
            CHECK(read().GetNamedString(L"id")==std::to_wstring(tabs[1].runtimeId));
            CHECK(read().GetNamedString(L"url")==url);
            auto hold=read();
            CHECK(hold.GetNamedString(L"name")==L"holdForward"&&hold.GetNamedNumber(L"rate")==4);
            CHECK(read().GetNamedString(L"name")==L"stopHold");
            CHECK(read().GetNamedString(L"op")==L"back");
            std::string state="{\"id\":\"42\",\"supportsDesktop\":true,\"loading\":false,\"back\":true,\"error\":\"\",\"url\":\"https://example.org/\",\"title\":\"手机\"}\n";
            CHECK(send(client,state.data(),static_cast<int>(state.size()),0)>0);
            auto received=page.get_future();
            CHECK(received.wait_for(std::chrono::seconds(3))==std::future_status::ready);
            auto event=received.get();
            CHECK(event.supportsDesktop);
            CHECK(event.tab==42&&event.title==L"手机"&&event.back&&!event.loading);
            if(i==0){
                shutdown(client,SD_BOTH);
                CHECK(disconnected.get_future().wait_for(std::chrono::seconds(3))==std::future_status::ready);
            }else{
                phone.Close();
                CHECK(read().GetNamedString(L"op")==L"finish");
                shutdown(client,SD_SEND);
                char c;
                CHECK(recv(client,&c,1,0)==0);
            }
        }
        auto calls=Bytes(dir/"calls");
        CHECK((calls.find("install --user")!=calls.npos)==(i==0));
        CHECK((calls.find("install -r --user 10")!=calls.npos)==(i==2));
        CHECK(Bytes(dir/"installed")== (i==3?"3":"2"));
        CHECK(calls.find("shell am start")!=calls.npos);
        CHECK(calls.find("forward --remove")!=calls.npos);
        CHECK(calls.find("example.org")==calls.npos);
        CHECK((calls.find("-s D shell am force-stop --user 10 io.miniwindow.screen")!=calls.npos)==(i!=0));
    }
    std::cout<<"PASS simulated ADB sessions\n";
}
