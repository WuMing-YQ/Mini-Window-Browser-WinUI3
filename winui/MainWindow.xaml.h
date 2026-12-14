#pragma once
#include "MainWindow.g.h"
#include <map>
#include <optional>
#include <winrt/Windows.UI.ViewManagement.h>
#include "browser/BrowserHost.h"
#include "settings/VersionedConfigStore.h"
#include "window/WindowService.h"
#include "window/TrayController.h"
#include "input/InputService.h"
#include "core/AppCoordinator.h"
#include "browser/BrowserPort.h"
#include "browser/AdbBrowser.h"
#include "management/ManagementWindow.xaml.h"
#include "immersion/ImmersionPanel.xaml.h"
namespace winrt::MiniWindow::implementation {
struct MainWindow : MainWindowT<MainWindow> {
    MainWindow();
    void AddressKeyDown(Windows::Foundation::IInspectable const&,Microsoft::UI::Xaml::Input::KeyRoutedEventArgs const&);
    void NavigateClick(Windows::Foundation::IInspectable const&,Microsoft::UI::Xaml::RoutedEventArgs const&);
    void RetryClick(Windows::Foundation::IInspectable const&,Microsoft::UI::Xaml::RoutedEventArgs const&);
    void WebSlotSizeChanged(Windows::Foundation::IInspectable const&,Microsoft::UI::Xaml::SizeChangedEventArgs const&);
    void MaximizeClick(Windows::Foundation::IInspectable const&,Microsoft::UI::Xaml::RoutedEventArgs const&);
    void ImmersionClick(Windows::Foundation::IInspectable const&,Microsoft::UI::Xaml::RoutedEventArgs const&);
    void HideClick(Windows::Foundation::IInspectable const&,Microsoft::UI::Xaml::RoutedEventArgs const&);
private:
    static LRESULT CALLBACK WindowProcedure(HWND,UINT,WPARAM,LPARAM,UINT_PTR,DWORD_PTR);
    void InitializeBrowserInput();
    void ForwardBrowserPointer(UINT,Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const&);
    UINT browserButtons_=0,lastBrowserButton_=0;
    ULONGLONG lastBrowserClick_=0;POINT lastBrowserPoint_{},browserPointer_{};
    void InitializeChrome();void RenderSnapshot(const miniwindow::AppSnapshot&);void UpdateChromeLayout();
    void OpenManagement(miniwindow::ManagementPage);void OpenImmersionPanel();
    void ShowBookmarks(Microsoft::UI::Xaml::FrameworkElement const&);
    void FillBookmarkMenu(Windows::Foundation::Collections::IVector<Microsoft::UI::Xaml::Controls::MenuFlyoutItemBase> const&);
    void ShowPresets(Microsoft::UI::Xaml::FrameworkElement const&);
    void FillPresetMenu(Windows::Foundation::Collections::IVector<Microsoft::UI::Xaml::Controls::MenuFlyoutItemBase> const&);
    Windows::Foundation::IAsyncAction ApplyPresetAsync(std::wstring name);
    void ShowTabMenu();
    Windows::Foundation::IAsyncAction ToggleBookmarkAsync();
    Windows::Foundation::IAsyncAction RequestCloseAsync();
    void ApplyFrame(miniwindow::WindowMode);
    void UpdateCaptionLayout();
    void SyncWindowState();
    void HandleHotkey(miniwindow::HotkeyAction,miniwindow::HotkeyGesture);
    void RefreshOwnedFocus();
    void StartBrowser();
    void SelectDevice(std::wstring serial);
    void PhoneUpdate(miniwindow::PhoneEvent event);
    winrt::fire_and_forget ShowDevices();
    std::unique_ptr<miniwindow::AdbBrowser> phone_;
    uint64_t deviceGeneration_=0;
    bool phoneSupportsDesktop_=false;
    bool phoneBack_=false,phoneReady_=false,phoneExpanded_=false;
    bool previewActive_=false,previewBusy_=false,resizePending_=false;
    uint64_t previewGeneration_=0;
    std::stop_source previewStop_;
    Microsoft::UI::Xaml::DispatcherTimer previewTimer_{nullptr};
    void SetPhoneExpanded(bool);
    void FitPhoneToolbar();
    void SyncPreview();
    void UpdatePhoneLabels();
    winrt::fire_and_forget ReadPhoneScreen(std::optional<POINT> tap={});
    RECT BrowserBounds();
    void LayoutBrowser(bool finishTransition=false);
    Windows::Foundation::IAsyncAction InitializeBrowserAsync();
    Windows::Foundation::IAsyncAction ConfirmCloseAsync(std::wstring);
    void SetDialogActive(bool);
    int dialogDepth_=0;
    void ShowError(const std::wstring&);
    bool AcquireProfile(const std::filesystem::path&);
    HWND hwnd_=nullptr;
    xiaochuang::AppState state_;
    struct LiveTab {
        std::shared_ptr<miniwindow::BrowserHost> host;
        bool ready=false,loading=false,fullscreen=false;
        double aspect=0;
        std::wstring error;
    };
    std::map<uint64_t,std::shared_ptr<LiveTab>> liveTabs_;
    uint64_t activeTabId_=0;
    std::shared_ptr<miniwindow::BrowserHost> browser_;
    miniwindow::OperationResult SyncBrowserTabs();
    winrt::fire_and_forget InitializeTabAsync(uint64_t,std::shared_ptr<LiveTab>);
    void ApplyTabFullscreen();
    Windows::Foundation::IAsyncAction initialization_{nullptr};
    std::unique_ptr<miniwindow::VersionedConfigStore> settings_;
    std::unique_ptr<miniwindow::WindowService> windowService_;
    std::unique_ptr<miniwindow::TrayController> tray_;
    std::unique_ptr<miniwindow::InputService> input_;
    miniwindow::BrowserPort browserPort_;
    std::unique_ptr<miniwindow::AppCoordinator> coordinator_;
    com_ptr<ManagementWindow> management_;com_ptr<ImmersionPanel> immersionPanel_;
    bool syncingTabs_=false;
    std::wstring renderedTabs_,renderedUrl_;
    int renderedTab_=-1;
    bool webFullscreen_=false,webFocused_=false;
    std::wstring inputError_;
    winrt::Windows::UI::ViewManagement::UISettings systemTheme_;
    winrt::event_token themeToken_{};
    std::filesystem::path directory_,profile_;
    std::wstring configError_;
    HANDLE profileLock_=nullptr;
    Windows::Foundation::IAsyncAction closePrompt_{nullptr};
    bool closed_=false,starting_=false,closeApproved_=false,closePending_=false;
};
}
namespace winrt::MiniWindow::factory_implementation { struct MainWindow : MainWindowT<MainWindow, implementation::MainWindow> {}; }
