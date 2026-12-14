#pragma once
#include "../core/Ports.h"
#include <filesystem>
#include <mutex>
#include <thread>

namespace miniwindow {
struct PhoneEvent {
    std::wstring status, url, title, error;
    uint64_t tab = 0;
    bool connected = false, loading = false, back = false, supportsDesktop = false;
};
struct DeviceList {
    std::vector<std::wstring> devices;
    std::wstring message;
};
class AdbBrowser final : public IBrowserPort {
public:
    static DeviceList Devices();
    AdbBrowser(std::filesystem::path directory, std::wstring serial, std::function<void(PhoneEvent)> notify);
    ~AdbBrowser() override;
    OperationResult Navigate(const std::wstring&) override;
    OperationResult SyncTabs(const std::vector<xiaochuang::TabData>&, size_t) override;
    void ExecuteMedia(MediaCommand, int) override;
    void SetVisible(bool) override {} // Hiding the controller leaves the second screen playing.
    void Close() override;
    std::wstring RuntimeVersion() const override { return L"Android WebView · " + serial_; }
    void RequestDiagnostics(std::function<void(std::wstring)> done) override { done(RuntimeVersion()); }
    void Command(const wchar_t* op);
    static std::string Screenshot(const std::wstring& serial,std::stop_token stop);
    static void Tap(const std::wstring& serial,POINT pixel,std::stop_token stop);
    void Scroll(int delta);
private:
    void Run(std::stop_token);
    OperationResult Send(std::string);
    std::filesystem::path directory_;
    std::wstring serial_;
    std::function<void(PhoneEvent)> notify_;
    std::mutex mutex_;
    std::string pending_;
    bool failed_ = false;
    std::jthread worker_;
};
}
