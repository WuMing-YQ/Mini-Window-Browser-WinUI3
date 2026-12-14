#include <winsock2.h>
#include "AdbBrowser.h"
#include <wil/resource.h>
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <sstream>
#include <fstream>
#include <bcrypt.h>
#pragma comment(lib,"ws2_32.lib")
#pragma comment(lib,"bcrypt.lib")

namespace miniwindow {
namespace {
using namespace winrt::Windows::Data::Json;
JsonObject Message(const wchar_t* op) {
    JsonObject obj;
    obj.SetNamedValue(L"op", JsonValue::CreateStringValue(op));
    return obj;
}

bool ValidSerial(const std::wstring& s) {
    return !s.empty() && s.size() <= 256 &&
        s.find_first_not_of(L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.:[]%") == std::wstring::npos;
}

std::wstring AdbPath() {
    wchar_t path[32768]{}, exe[32768]{};
    auto size = GetEnvironmentVariableW(L"PATH", path, ARRAYSIZE(path));
    if (size && size < ARRAYSIZE(path)) {
        size = SearchPathW(path,L"adb.exe",nullptr,ARRAYSIZE(exe),exe,nullptr);
        if (size && size < ARRAYSIZE(exe)) return exe;
    }
    throw std::wstring(L"找不到 adb.exe，请将 Android platform-tools 加入 PATH 并重启小窗。");
}

// No command shell. Only the verified serial, generated session, port and APK
// path reach adb. Web content travels exclusively over the forwarded socket.
std::string AdbBytes(std::stop_token stop,const std::wstring& args,DWORD timeout,bool binary) {
    if (stop.stop_requested()) throw std::wstring(L"已取消连接");
    auto exe = AdbPath();
    auto command = L"\"" + exe + L"\" " + args;
    SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
    HANDLE read{}, write{};
    winrt::check_bool(CreatePipe(&read,&write,&sa,binary?262144:0));
    wil::unique_handle reader(read), writer(write);
    winrt::check_bool(SetHandleInformation(read,HANDLE_FLAG_INHERIT,0));
    wil::unique_handle input(CreateFileW(L"NUL",GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,&sa,OPEN_EXISTING,0,nullptr));
    STARTUPINFOW si{};
    si.cb=sizeof(si); si.dwFlags=STARTF_USESTDHANDLES;
    si.hStdOutput=si.hStdError=write; si.hStdInput=input.get();
    PROCESS_INFORMATION pi{};
    winrt::check_bool(CreateProcessW(exe.c_str(),command.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW,
        nullptr,nullptr,&si,&pi));
    wil::unique_handle process(pi.hProcess), thread(pi.hThread);
    writer.reset();
    auto start=GetTickCount64();
    std::string output;
    for (;;) {
        bool done=WaitForSingleObject(process.get(),binary?5:25)==WAIT_OBJECT_0;
        DWORD count=0;
        while (PeekNamedPipe(read,nullptr,0,nullptr,&count,nullptr) && count) {
            char buf[32768];
            DWORD n=0;
            if (!ReadFile(read,buf,(std::min)(count,DWORD(sizeof(buf))),&n,nullptr) || !n) break;
            if (binary && (stop.stop_requested() || output.size()+n>32*1024*1024)) {
                TerminateProcess(process.get(),1);
                throw std::wstring(L"截图已取消或过大。");
            }
            if (binary || output.size()<65536) output.append(buf,n);
        }
        if (done) break;
        if (stop.stop_requested() || GetTickCount64()-start>timeout) {
            TerminateProcess(process.get(),1);
            throw std::wstring(L"ADB 操作超时，请检查手机授权或安装确认。");
        }
    }
    DWORD code=1;
    GetExitCodeProcess(process.get(),&code);
    if(code)throw std::wstring(L"ADB 操作失败 ")+(binary?L"":std::wstring(winrt::to_hstring(output.substr(0,400))));
    return output;
}
std::wstring Adb(std::stop_token stop,const std::wstring& args,DWORD timeout=12000) {
    std::wstring result(winrt::to_hstring(AdbBytes(stop,args,timeout,false)));
    if (result.find(L"Error:")!=result.npos || result.find(L"Failure [")!=result.npos)
        throw std::wstring(L"ADB 操作失败 ") + result.substr(0,400);
    return result;
}

bool UpdateAvailable(std::stop_token stop,const std::wstring& target,const std::filesystem::path& directory) {
    // Older portable folders contain only the APK. Leave installed apps intact
    // if the build did not include a version, or the phone has a newer build.
    std::ifstream version(directory/L"MiniWindowScreen.version");
    int bundled=0;
    if(!(version>>bundled)||bundled<1)return false;
    std::wistringstream details(Adb(stop,target+L"shell dumpsys package io.miniwindow.screen"));
    std::wstring field;
    while(details>>field){
        if(!field.starts_with(L"versionCode="))continue;
        int installed=0;
        std::wistringstream code(field.substr(12));
        if((code>>installed)&&code.eof()&&installed>=0)return installed<bundled;
    }
    return false;
}

std::wstring SessionKey() {
    unsigned char random[16];
    winrt::check_bool(BCryptGenRandom(nullptr,random,sizeof(random),BCRYPT_USE_SYSTEM_PREFERRED_RNG)==0);
    std::wstring key;
    for (auto b:random) {
        constexpr auto hex=L"0123456789abcdef";
        key+=hex[b>>4]; key+=hex[b&15];
    }
    return key;
}

PhoneEvent Decode(const std::string& line) {
    auto obj=JsonObject::Parse(winrt::to_hstring(line));
    PhoneEvent event;
    event.connected=true;
    event.supportsDesktop=obj.GetNamedBoolean(L"supportsDesktop",false);
    event.tab=std::stoull(obj.GetNamedString(L"id").c_str());
    event.loading=obj.GetNamedBoolean(L"loading");
    event.back=obj.GetNamedBoolean(L"back");
    event.error=obj.GetNamedString(L"error");
    event.url=obj.GetNamedString(L"url",L"");
    event.title=obj.GetNamedString(L"title",L"");
    if (event.url.size()>4092 || event.url.find_first_of(L"\r\n")!=std::wstring::npos ||
        event.url.find(L'\0')!=std::wstring::npos) event.url.clear();
    return event;
}
}

DeviceList AdbBrowser::Devices() {
    DeviceList result;
    try {
        std::wistringstream lines(Adb({},L"devices"));
        std::wstring line;
        while (std::getline(lines,line)) {
            std::wistringstream fields(line);
            std::wstring serial,state;
            if (fields>>serial>>state && state==L"device" && ValidSerial(serial))
                result.devices.push_back(serial);
        }
        if (result.devices.empty()) result.message=L"没有在线设备，请连接手机、开启 USB 调试并允许此电脑调试。";
    } catch (const std::wstring& error) { result.message=error; }
    catch (...) { result.message=L"无法读取 ADB 设备列表。"; }
    return result;
}

AdbBrowser::AdbBrowser(std::filesystem::path directory,std::wstring serial,std::function<void(PhoneEvent)> notify)
    : directory_(std::move(directory)), serial_(std::move(serial)), notify_(std::move(notify)),
      worker_([this](std::stop_token stop) { Run(stop); }) {}
AdbBrowser::~AdbBrowser() { Close(); }
void AdbBrowser::Close() { worker_.request_stop(); }

void AdbBrowser::Run(std::stop_token stop) {
    std::wstring error;
    try {
        winrt::init_apartment();
        auto apartment=wil::scope_exit([]{winrt::uninit_apartment();});
        if (!ValidSerial(serial_)) throw std::wstring(L"请重新选择 ADB 设备。");
        const auto target=L"-s \""+serial_+L"\" ";
        const std::wstring package=L"io.miniwindow.screen";
        auto user=Adb(stop,target+L"shell am get-current-user");
        user.resize(user.find_last_not_of(L"\r\n ")+1);
        user.erase(0,user.find_last_of(L"\n")+1); // adb may print a daemon startup banner.
        if(user.empty()||user.find_first_not_of(L"0123456789")!=user.npos)
            throw std::wstring(L"无法确定手机当前用户，请检查设备授权。");
        auto packages=Adb(stop,target+L"shell pm list packages --user "+user+L" "+package);
        std::wistringstream results(packages);
        std::wstring row;
        bool installed=false;
        while (results>>row) if (row==L"package:"+package) installed=true;
        const auto apk=directory_/L"MiniWindowScreen.apk";
        const bool update=installed&&std::filesystem::is_regular_file(apk)&&UpdateAvailable(stop,target,directory_);
        if (!installed||update) {
            if (!std::filesystem::is_regular_file(apk)) throw std::wstring(L"程序目录缺少 MiniWindowScreen.apk。");
            notify_({update?L"正在更新小窗第二屏，请留意手机上的确认提示…":L"正在安装小窗第二屏，请留意手机上的确认提示…"});
            auto install=Adb(stop,target+(update?L"install -r --user ":L"install --user ")+user+L" \""+apk.wstring()+L"\"",120000);
            if (install.find(L"Success")==install.npos) throw std::wstring(L"手机安装未成功。")+install.substr(0,300);
        }
        notify_({L"正在启动手机 WebView…"});
        const auto key=SessionKey();
        if(stop.stop_requested())return;
        // The socket closes first. Stop the selected companion even if the
        // desktop exits while Android is still starting the activity.
        auto stopCompanion=wil::scope_exit([&]{
            if(!stop.stop_requested())return;
            try { Adb({},target+L"shell am force-stop --user "+user+L" "+package,3000); }
            catch (...) {} // Offline devices rely on the activity's EOF handler.
        });
        Adb(stop,target+L"shell am start -W --user "+user+L" -n "+package+L"/.ScreenActivity --es session "+key,30000);
        auto port=Adb(stop,target+L"forward tcp:0 localabstract:miniwindow."+key);
        port.resize(port.find_last_not_of(L"\r\n ")+1);
        if (port.empty() || port.size()>5 || port.find_first_not_of(L"0123456789")!=port.npos || std::stoi(port)>65535)
            throw std::wstring(L"ADB 未返回有效端口，请更新 platform-tools。");
        auto remove=wil::scope_exit([&]{try { Adb({},target+L"forward --remove tcp:"+port,2000); } catch (...) {}});
        WSADATA data{};
        winrt::check_bool(WSAStartup(MAKEWORD(2,2),&data)==0);
        auto cleanup=wil::scope_exit([]{WSACleanup();});
        SOCKET client=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);
        winrt::check_bool(client!=INVALID_SOCKET);
        auto closeSocket=wil::scope_exit([&]{closesocket(client);});
        sockaddr_in addr{};
        addr.sin_family=AF_INET;
        addr.sin_port=htons(static_cast<u_short>(std::stoi(port)));
        addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
        winrt::check_bool(connect(client,reinterpret_cast<sockaddr*>(&addr),sizeof(addr))==0);
        DWORD timeout=2000;
        setsockopt(client,SOL_SOCKET,SO_SNDTIMEO,reinterpret_cast<char*>(&timeout),sizeof(timeout));
        std::string buffer;
        auto start=GetTickCount64();
        bool ready=false,canFinish=false;
        while (!stop.stop_requested()) {
            if (ready) {
                std::string outgoing;
                { std::lock_guard lock(mutex_); outgoing.swap(pending_); }
                for (size_t offset=0;offset<outgoing.size();) {
                    int n=send(client,outgoing.data()+offset,static_cast<int>(outgoing.size()-offset),0);
                    winrt::check_bool(n>0);
                    offset+=n;
                }
            } else if (GetTickCount64()-start>8000) throw std::wstring(L"手机应用未响应，请重连。");
            fd_set sockets;
            FD_ZERO(&sockets); FD_SET(client,&sockets);
            timeval wait{0,40000};
            int count=select(0,&sockets,nullptr,nullptr,&wait);
            if (!count) continue;
            char chunk[8192];
            int n=count<0?-1:recv(client,chunk,sizeof(chunk),0);
            if (n<=0) throw std::wstring(L"手机已断开，请检查连接并重试。");
            buffer.append(chunk,n);
            if (buffer.size()>262144) throw std::wstring(L"手机响应过长。");
            for (size_t end;(end=buffer.find('\n'))!=buffer.npos;) {
                auto line=buffer.substr(0,end);
                buffer.erase(0,end+1);
                if (ready) {
                    auto event=Decode(line);
                    canFinish=event.supportsDesktop;
                    notify_(std::move(event));
                }
                else {
                    if (line!=winrt::to_string(key)) throw std::wstring(L"手机连接校验失败。");
                    ready=true;
                    PhoneEvent event{L"已连接 · "+serial_};
                    event.connected=true;
                    notify_(event);
                }
            }
        }
        // Give the companion time to persist its own cookie store before
        // the ADB stop fallback. Never block shutdown on an offline phone.
        if(canFinish){
            constexpr char finish[]="{\"op\":\"finish\"}\n";
            if(send(client,finish,sizeof(finish)-1,0)>0){
                const auto deadline=GetTickCount64()+750;
                while(GetTickCount64()<deadline){
                    fd_set sockets;
                    FD_ZERO(&sockets);FD_SET(client,&sockets);
                    timeval wait{0,50000};
                    int count=select(0,&sockets,nullptr,nullptr,&wait);
                    char chunk[1024];
                    if(count<0||(count&&recv(client,chunk,sizeof(chunk),0)<=0))break;
                }
            }
        }
        return;
    } catch (const std::wstring& reason) { error=reason; }
    catch (...) { error=L"ADB 通信失败，请重新连接设备。"; }
    { std::lock_guard lock(mutex_); failed_=true; }
    if (!stop.stop_requested()) notify_({error});
}

OperationResult AdbBrowser::Send(std::string line) {
    std::lock_guard lock(mutex_);
    if (failed_) return {false,L"请重新连接手机。"};
    if (pending_.size()>1048576) return {false,L"手机命令队列已满。"};
    pending_+=line;
    pending_+='\n';
    return {};
}
OperationResult AdbBrowser::SyncTabs(const std::vector<xiaochuang::TabData>& tabs,size_t active) {
    auto obj=Message(L"sync");
    JsonArray ids;
    for (const auto& tab:tabs) ids.Append(JsonValue::CreateStringValue(std::to_wstring(tab.runtimeId)));
    obj.SetNamedValue(L"ids",ids);
    obj.SetNamedValue(L"id",ids.GetAt(static_cast<uint32_t>(active)));
    obj.SetNamedValue(L"url",JsonValue::CreateStringValue(tabs.at(active).url));
    return Send(winrt::to_string(obj.Stringify()));
}
OperationResult AdbBrowser::Navigate(const std::wstring& url) {
    auto obj=Message(L"navigate");
    obj.SetNamedValue(L"url",JsonValue::CreateStringValue(url));
    return Send(winrt::to_string(obj.Stringify()));
}
void AdbBrowser::ExecuteMedia(MediaCommand cmd,int rate) {
    auto obj=Message(L"media");
    obj.SetNamedValue(L"name",JsonValue::CreateStringValue(xiaochuang::MediaBridge::CommandName(cmd)));
    obj.SetNamedValue(L"rate",JsonValue::CreateNumberValue(rate));
    Send(winrt::to_string(obj.Stringify()));
}
void AdbBrowser::Command(const wchar_t* op) { Send(winrt::to_string(Message(op).Stringify())); }
std::string AdbBrowser::Screenshot(const std::wstring& serial,std::stop_token stop) {
    if(!ValidSerial(serial))throw std::wstring(L"无效的设备。");
    auto png=AdbBytes(stop,L"-s \""+serial+L"\" exec-out screencap -p",10000,true);
    if(!png.starts_with("\x89PNG\r\n\x1a\n"))throw std::wstring(L"未收到手机截图。");
    return png;
}
void AdbBrowser::Tap(const std::wstring& serial,POINT pixel,std::stop_token stop) {
    if(!ValidSerial(serial)||pixel.x<0||pixel.y<0)throw std::wstring(L"无效的点击位置。");
    Adb(stop,L"-s \""+serial+L"\" shell input tap "+std::to_wstring(pixel.x)+L" "+std::to_wstring(pixel.y),5000);
}
void AdbBrowser::Scroll(int delta) {
    auto obj=Message(L"scroll");
    obj.SetNamedValue(L"dy",JsonValue::CreateNumberValue(-delta*20.0));
    Send(winrt::to_string(obj.Stringify()));
}
}
