#include "pch.h"
#include "browser/PhonePreview.h"
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/Microsoft.UI.Xaml.Media.Imaging.h>
#include "window/AppIcon.h"
#include "MainWindow.xaml.h"
#include "MainWindow.g.cpp"
#include "core/SessionController.h"
#include "core/ChromeLayout.h"
#include "management/UIHelpers.h"
#include "window/ThemeSync.h"
#include "input/OwnedFocus.h"
#include "input/WindowSizePolicy.h"
#include <commctrl.h>
#include <wil/resource.h>
#include <windowsx.h>
#pragma comment(lib,"comctl32.lib")
#include "../src/ConfigStore.h"
#include "../src/WindowFrameBounds.h"
#include <microsoft.ui.xaml.window.h>
#include <winrt/Windows.System.h>
#include <winrt/Microsoft.UI.Input.h>
#include <cmath>
#include <fstream>
#include <cwctype>
#include <winrt/Microsoft.UI.Windowing.h>
namespace winrt::MiniWindow::implementation {
MainWindow::MainWindow() {
    InitializeComponent();
    winrt::check_hresult(this->try_as<IWindowNative>()->get_WindowHandle(&hwnd_));
    miniwindow::ApplyApplicationIcon(AppWindow());

    wchar_t executable[32768]{};GetModuleFileNameW(nullptr,executable,32768);
    directory_=std::filesystem::path(executable).parent_path();
    settings_=std::make_unique<miniwindow::VersionedConfigStore>(directory_/L"config.winui.ini",directory_/L"config.ini");
    const auto loaded=settings_->LoadOrMigrate(state_);
    if(!loaded.ok){configError_=loaded.message;ShowError(L"");miniwindow::SessionController(state_).CloseAll();}
    auto rect=state_.session.normalRect;
    SetWindowPos(hwnd_,HWND_TOPMOST,rect.left,rect.top,rect.right-rect.left,rect.bottom-rect.top,SWP_NOACTIVATE);
    Address().Text(state_.tabs[static_cast<size_t>(state_.currentTabIndex)].url);
    AppWindow().Closing([weak=get_weak()](auto&&,Microsoft::UI::Windowing::AppWindowClosingEventArgs const& args){
        auto self=weak.get();if(!self||self->closeApproved_)return;
        if(self->closePending_){args.Cancel(true);return;}
        args.Cancel(true);self->closePending_=true;self->closePrompt_=self->RequestCloseAsync();
    });
    tray_=std::make_unique<miniwindow::TrayController>(hwnd_,[weak=get_weak()](miniwindow::TrayAction action){if(auto self=weak.get();self&&!self->closed_){
        if(action==miniwindow::TrayAction::Exit){self->Close();return;}
        if(action==miniwindow::TrayAction::Settings){self->OpenManagement(miniwindow::ManagementPage::Settings);return;}
        if(action==miniwindow::TrayAction::ImmersionControls){self->OpenImmersionPanel();return;}
        auto result=action==miniwindow::TrayAction::Show?self->windowService_->SetHidden(false):self->windowService_->RestoreNormal();
        self->SyncWindowState();if(!result.ok)self->ShowError(result.message);
    }});
    windowService_=std::make_unique<miniwindow::WindowService>(hwnd_,state_.settings,[weak=get_weak()](bool visible){if(auto self=weak.get()){
        using Microsoft::UI::Xaml::Visibility;
        self->Chrome().Visibility(visible?Visibility::Visible:Visibility::Collapsed);
        self->ErrorPanel().Visibility(visible&&!self->ErrorText().Text().empty()?Visibility::Visible:Visibility::Collapsed);
    }},[weak=get_weak()]{if(auto self=weak.get()){
        self->UpdateChromeLayout();self->Root().UpdateLayout();self->LayoutBrowser(true);
    }});
    windowService_->SetContentRectProvider([weak=get_weak()]()->RECT{
        if(auto self=weak.get();self&&!self->closed_){
            self->UpdateChromeLayout();self->Root().UpdateLayout();
            auto rect=self->BrowserBounds();POINT origin{};
            if(ClientToScreen(self->hwnd_,&origin)){OffsetRect(&rect,origin.x,origin.y);return rect;}
        }
        return {};
    });
    windowService_->SetFrameHandler([weak=get_weak()](auto mode){if(auto self=weak.get())self->ApplyFrame(mode);});
    windowService_->SetThemeHandler([weak=get_weak()](auto mode){if(auto self=weak.get()){miniwindow::ThemeSync::Apply(self->hwnd_,mode,self->Root(),self->AppWindow());if(self->management_)self->management_->RefreshTheme();if(self->immersionPanel_)self->immersionPanel_->RefreshTheme();}});
    windowService_->SetRecoveryHandler([weak=get_weak()](bool immersive,bool hidden,bool minimize){if(auto self=weak.get()){self->tray_->Sync(immersive,hidden,minimize);return !miniwindow::NeedsTray(immersive,hidden,minimize)||self->tray_->Available();}return false;});
    windowService_->SetErrorHandler([weak=get_weak()](auto error){if(auto self=weak.get()){self->SyncWindowState();self->ShowError(error);}});
    windowService_->Initialize(state_.session.normalRect,state_.session.maximized);windowService_->RefreshTheme(state_.settings.themeMode);
    SetWindowSubclass(hwnd_,WindowProcedure,1,reinterpret_cast<DWORD_PTR>(this));
    themeToken_=systemTheme_.ColorValuesChanged([weak=get_weak()](auto&&,auto&&){if(auto self=weak.get())self->DispatcherQueue().TryEnqueue([weak]{if(auto window=weak.get();window&&!window->closed_)window->windowService_->RefreshTheme(window->state_.settings.themeMode);});});
    coordinator_=std::make_unique<miniwindow::AppCoordinator>(browserPort_,*windowService_,*settings_,state_);
    coordinator_->SetRuntimeHandler([weak=get_weak()]()->miniwindow::OperationResult{if(auto self=weak.get()){if(self->input_){auto result=self->input_->ReloadBindings();if(!result.ok)return result;}for(auto& [id,tab]:self->liveTabs_){auto result=tab->host->Configure(self->state_.settings);if(!result.ok)return result;}self->windowService_->RefreshTheme(self->state_.settings.themeMode);return self->windowService_->RefreshVisuals();}return {false,L"窗口已关闭。"};});
    browserPort_.syncTabs=[weak=get_weak()](){if(auto self=weak.get();self&&!self->closed_)return self->SyncBrowserTabs();return miniwindow::OperationResult{false,L"窗口已关闭。"};};
    coordinator_->Subscribe([weak=get_weak()](const auto& snapshot){if(auto self=weak.get();self&&!self->closed_)self->RenderSnapshot(snapshot);});
    InitializeChrome();
    input_=std::make_unique<miniwindow::InputService>(hwnd_,state_,[weak=get_weak()](auto action,auto gesture){if(auto self=weak.get();self&&!self->closed_)self->HandleHotkey(action,gesture);});
    input_->SetStatusHandler([weak=get_weak()]{if(auto self=weak.get();self&&!self->closed_){self->inputError_.clear();for(const auto& error:self->input_->Errors())self->inputError_+=error+L"\n";self->ShowError(L"");if(self->coordinator_){self->coordinator_->OnHotkeyErrors(self->input_->Errors());self->coordinator_->OnCaptureStatus(self->input_->CaptureStatus());}}});
    auto focusChanged=[weak=get_weak()](auto&&,auto&&){if(auto self=weak.get();self&&!self->closed_)self->DispatcherQueue().TryEnqueue([weak]{if(auto window=weak.get();window&&!window->closed_)window->RefreshOwnedFocus();});};
    Root().GotFocus(focusChanged);Root().LostFocus(focusChanged);
    Root().PreviewKeyDown([weak=get_weak()](auto&&,Microsoft::UI::Xaml::Input::KeyRoutedEventArgs const& args){if(auto self=weak.get();self&&!self->closed_&&self->input_&&self->input_->CaptureKey(static_cast<UINT>(args.Key()),miniwindow::CurrentKeyModifiers()))args.Handled(true);});
    input_->SetCaptureHandler([weak=get_weak()](auto action,auto binding){if(auto self=weak.get();self&&!self->closed_)self->coordinator_->UpdateHotkey(action,binding);});
    coordinator_->SetHotkeyValidator([weak=get_weak()](auto action,const auto& binding){if(auto self=weak.get();self&&!self->closed_)return self->input_->ValidateBinding(action,binding);return miniwindow::OperationResult{false,L"窗口已关闭。"};});
    InitializeBrowserInput();
    input_->Start();
    Root().Loaded([weak=get_weak()](auto&&,auto&&){if(auto self=weak.get();self&&!self->closed_)self->SelectDevice(self->state_.adbSerial);});
    Closed([weak=get_weak()](auto&&,auto&&){if(auto self=weak.get()){self->closed_=true;self->SyncPreview();self->phone_.reset();if(self->management_)self->management_->Shutdown();if(self->immersionPanel_)self->immersionPanel_->Shutdown();if(self->coordinator_)self->coordinator_->Subscribe({});self->browserPort_.host=nullptr;if(self->input_)self->input_->Stop();self->systemTheme_.ColorValuesChanged(self->themeToken_);RemoveWindowSubclass(self->hwnd_,WindowProcedure,1);self->windowService_.reset();self->tray_.reset();for(auto& [id,tab]:self->liveTabs_)tab->host->Close();self->liveTabs_.clear();if(self->initialization_)self->initialization_.Cancel();self->browser_.reset();if(self->profileLock_){CloseHandle(self->profileLock_);self->profileLock_=nullptr;}}});
}
void MainWindow::SetDialogActive(bool active){if(active)WebSlot().ReleasePointerCaptures();dialogDepth_=std::max(0,dialogDepth_+(active?1:-1));if(browser_)browser_->SetOccluded(dialogDepth_>0);}
void MainWindow::ShowError(const std::wstring& error) {const auto message=configError_+(configError_.empty()?L"":L"\n")+inputError_+error;ErrorText().Text(message);ErrorPanel().Visibility(message.empty()||(windowService_&&windowService_->Immersive())?Microsoft::UI::Xaml::Visibility::Collapsed:Microsoft::UI::Xaml::Visibility::Visible);}
bool MainWindow::AcquireProfile(const std::filesystem::path& path) {
    auto identity=std::filesystem::absolute(path).wstring();for(auto& c:identity)c=static_cast<wchar_t>(towlower(c));
    const auto name=L"Local\\MiniWindow.Profile."+std::to_wstring(std::hash<std::wstring>{}(identity));
    HANDLE lock=CreateMutexW(nullptr,FALSE,name.c_str());const DWORD error=GetLastError();
    if(!lock)return false;if(error==ERROR_ALREADY_EXISTS){CloseHandle(lock);return false;}
    profileLock_=lock;profile_=path;return true;
}
void MainWindow::StartBrowser() {if(closed_||starting_||phone_)return;starting_=true;initialization_=InitializeBrowserAsync();}
Windows::Foundation::IAsyncAction MainWindow::InitializeBrowserAsync() {
    auto lifetime=get_strong();
    try {

        if(profile_.empty()) {
            const auto legacy=directory_/L"XiaoChuang.exe.WebView2";
            auto candidate=std::filesystem::exists(legacy)?legacy:directory_/L"data"/L"webview-profile";
            while((candidate==legacy&&miniwindow::LegacyBrowserRunning(directory_))||!AcquireProfile(candidate)) {
                Microsoft::UI::Xaml::Controls::ContentDialog dialog;
                dialog.XamlRoot(Root().XamlRoot());dialog.Title(box_value(L"浏览器数据正在使用"));
                dialog.Content(box_value(L"请关闭旧版或同一目录中的浏览器后重新检查，也可以使用独立测试数据。"));
                dialog.PrimaryButtonText(L"使用独立测试数据");dialog.SecondaryButtonText(L"重新检查");dialog.CloseButtonText(L"暂不打开");
                const auto choice=co_await dialog.ShowAsync();if(closed_)co_return;
                if(choice==Microsoft::UI::Xaml::Controls::ContentDialogResult::Primary){candidate=directory_/L"data"/(L"test-profile-"+std::to_wstring(GetTickCount64())+L"-"+std::to_wstring(GetCurrentProcessId()));}
                else if(choice!=Microsoft::UI::Xaml::Controls::ContentDialogResult::Secondary){ShowError(L"尚未打开网页，可在关闭旧浏览器后点击重试。");starting_=false;co_return;}
            }
        }
        if(closed_)co_return;
        SyncBrowserTabs();
    }catch(const winrt::hresult_error& error){if(!closed_)ShowError(std::wstring(error.message()));}
    catch(const std::exception&){if(!closed_)ShowError(L"浏览器数据目录初始化失败。");}
    starting_=false;
}
miniwindow::OperationResult MainWindow::SyncBrowserTabs(){
    if(phone_){
        const auto index=static_cast<size_t>(state_.currentTabIndex);
        if(activeTabId_!=state_.tabs.at(index).runtimeId){
            input_->CancelGesture();phoneBack_=false;
            activeTabId_=state_.tabs.at(index).runtimeId;
        }
        return phone_->SyncTabs(state_.tabs,index);
    }
    if(closed_||profile_.empty())return {};
    const auto& active=state_.tabs.at(static_cast<size_t>(state_.currentTabIndex));
    const uint64_t id=active.runtimeId;
    const bool switched=id!=activeTabId_;
    if(switched){
        if(input_)input_->CancelGesture();WebSlot().ReleasePointerCaptures();browserButtons_=0;
        if(browser_){browser_->CancelMouseInput();browser_->SetOccluded(true);}
        windowService_->OnWebFullscreen(false);webFullscreen_=false;webFocused_=false;
        activeTabId_=id;browser_.reset();browserPort_.host=nullptr;
    }
    for(auto it=liveTabs_.begin();it!=liveTabs_.end();){
        const auto exists=std::any_of(state_.tabs.begin(),state_.tabs.end(),[&](const auto& tab){return tab.runtimeId==it->first;});
        if(exists){++it;continue;}
        auto removed=it->second;it=liveTabs_.erase(it);removed->host->Close();
    }
    auto found=liveTabs_.find(id);
    if(found==liveTabs_.end()){
        auto tab=std::make_shared<LiveTab>();liveTabs_.emplace(id,tab);
        // The coroutine owns the record until initialization completes, even if
        // the user closes this tab during WebView2's asynchronous creation.
        InitializeTabAsync(id,tab);
    }else{
        auto tab=found->second;browser_=tab->host;browserPort_.host=browser_.get();
        browser_->SetOccluded(dialogDepth_>0);LayoutBrowser();
        coordinator_->OnBrowserState(tab->ready,tab->loading,tab->error);
        if(switched)ApplyTabFullscreen();
    }
    return {};
}
void MainWindow::ApplyTabFullscreen(){
    const auto found=liveTabs_.find(activeTabId_);if(found==liveTabs_.end())return;
    const auto& tab=*found->second;webFullscreen_=tab.fullscreen;
    windowService_->OnWebFullscreen(tab.fullscreen,tab.aspect);
    SyncWindowState();
    input_->SetImmersiveWebFullscreen(tab.fullscreen&&windowService_->Immersive());
}
winrt::fire_and_forget MainWindow::InitializeTabAsync(uint64_t id,std::shared_ptr<LiveTab> tab){
    auto lifetime=get_strong();
    const auto weak=get_weak();
    auto current=[weak,id,record=std::weak_ptr<LiveTab>(tab)]()->com_ptr<MainWindow>{
        auto self=weak.get();if(!self||self->closed_)return {};
        auto found=self->liveTabs_.find(id);
        return found!=self->liveTabs_.end()&&found->second==record.lock()?self:nullptr;
    };
    try{
        tab->host=std::make_shared<miniwindow::BrowserHost>(hwnd_,profile_,[current,id](bool ready,bool loading,std::wstring error){
            if(auto self=current()){
                auto tab=self->liveTabs_.at(id);tab->ready=ready;tab->loading=loading;tab->error=error;
                if(self->activeTabId_==id){if(!ready&&!error.empty()){self->windowService_->RestoreNormal();self->SyncWindowState();}self->coordinator_->OnBrowserState(ready,loading,error);self->LayoutBrowser();}
            }
        });
        auto host=tab->host;
        auto settings=state_.settings;settings.renderMode=coordinator_->RunningRenderMode();host->Configure(settings);
        host->SetDocumentHandler([current,id](std::wstring url,std::wstring title){if(auto self=current())self->coordinator_->OnDocument(std::move(url),std::move(title),id);});
        host->SetFocusHandler([current,id](bool focused){if(auto self=current();self&&self->activeTabId_==id){self->webFocused_=focused;self->RefreshOwnedFocus();}});
        host->SetNavigationHandlers([current,id]{if(auto self=current();self&&self->activeTabId_==id)self->input_->CancelGesture();},
            [current](std::wstring url){if(auto self=current())self->coordinator_->AddTab(std::move(url));},
            [current,id]{if(auto self=current()){auto found=std::find_if(self->state_.tabs.begin(),self->state_.tabs.end(),[&](const auto& t){return t.runtimeId==id;});if(found!=self->state_.tabs.end())self->coordinator_->CloseTab(static_cast<size_t>(found-self->state_.tabs.begin()));}});
        host->SetPageSignalHandler([current,id](miniwindow::PageSignal signal){if(auto self=current()){
            auto tab=self->liveTabs_.at(id);
            if(signal.kind==miniwindow::PageSignal::Fullscreen){if(tab->fullscreen==signal.flag)return;tab->fullscreen=signal.flag;if(!signal.flag)tab->aspect=0;}
            else {if(std::abs(tab->aspect-signal.aspect)<0.001)return;tab->aspect=signal.aspect;}
            if(self->activeTabId_==id)self->ApplyTabFullscreen();
        }});
        host->SetBounds(BrowserBounds());host->SetOccluded(id!=activeTabId_||dialogDepth_>0);
        if(id==activeTabId_){browser_=host;browserPort_.host=host.get();}
        auto model=std::find_if(state_.tabs.begin(),state_.tabs.end(),[&](const auto& t){return t.runtimeId==id;});
        if(model==state_.tabs.end())co_return;
        host->Navigate(model->url);
        co_await host->InitializeAsync();
    }catch(const winrt::hresult_error& error){if(auto self=current()){tab->error=error.message();if(self->activeTabId_==id){self->windowService_->RestoreNormal();self->SyncWindowState();self->coordinator_->OnBrowserState(false,false,tab->error);}}}
    catch(...){if(auto self=current()){tab->error=L"网页标签初始化失败，请重试。";if(self->activeTabId_==id){self->windowService_->RestoreNormal();self->SyncWindowState();self->coordinator_->OnBrowserState(false,false,tab->error);}}}
}
Windows::Foundation::IAsyncAction MainWindow::ConfirmCloseAsync(std::wstring error) {
    auto lifetime=get_strong();SetDialogActive(true);auto occlusion=wil::scope_exit([this]{SetDialogActive(false);});
    try {
        Microsoft::UI::Xaml::Controls::ContentDialog dialog;dialog.XamlRoot(Root().XamlRoot());
        dialog.Title(box_value(L"配置未保存"));dialog.Content(box_value(error));
        dialog.PrimaryButtonText(L"返回检查");dialog.CloseButtonText(L"不保存并退出");
        const auto result=co_await dialog.ShowAsync();closePending_=false;
        if(!closed_&&result==Microsoft::UI::Xaml::Controls::ContentDialogResult::None){closeApproved_=true;Close();}
    }catch(const winrt::hresult_error&){closePending_=false;}
}
RECT MainWindow::BrowserBounds() {
    const auto point=WebSlot().TransformToVisual(Root()).TransformPoint({0,0});
    const double scale=GetDpiForWindow(hwnd_)/96.0;
    return {static_cast<LONG>(std::round(point.X*scale)),static_cast<LONG>(std::round(point.Y*scale)),static_cast<LONG>(std::round((point.X+WebSlot().ActualWidth())*scale)),static_cast<LONG>(std::round((point.Y+WebSlot().ActualHeight())*scale))};
}
void MainWindow::LayoutBrowser(bool finishTransition) {
    // Presenter/style/visibility changes emit intermediate size events. Only
    // commit the final layout to WebView, keeping its viewport stable throughout.
    if(!browser_||closed_||(windowService_&&windowService_->ApplyingMode()&&!finishTransition))return;
    browser_->SetBounds(BrowserBounds());browser_->NotifyParentMoved();
}
void MainWindow::AddressKeyDown(Windows::Foundation::IInspectable const&,Microsoft::UI::Xaml::Input::KeyRoutedEventArgs const& args) {if(args.Key()==Windows::System::VirtualKey::Enter){NavigateClick(nullptr,nullptr);args.Handled(true);}}
void MainWindow::NavigateClick(Windows::Foundation::IInspectable const&,Microsoft::UI::Xaml::RoutedEventArgs const&) {
    if(!browserPort_.host)return;
    coordinator_->Navigate(std::wstring(Address().Text()));if(coordinator_->Snapshot().error.empty()){if(browser_)browser_->Focus();else DeviceButton().Focus(Microsoft::UI::Xaml::FocusState::Programmatic);}
}
void MainWindow::RetryClick(Windows::Foundation::IInspectable const&,Microsoft::UI::Xaml::RoutedEventArgs const&) {
    if(phone_){SelectDevice(state_.adbSerial);return;}
    auto found=liveTabs_.find(activeTabId_);
    if(found!=liveTabs_.end()) {auto tab=found->second;liveTabs_.erase(found);activeTabId_=0;browserPort_.host=nullptr;browser_.reset();tab->host->Close();windowService_->OnWebFullscreen(false);}
    StartBrowser();
}
void MainWindow::WebSlotSizeChanged(Windows::Foundation::IInspectable const&,Microsoft::UI::Xaml::SizeChangedEventArgs const&) {LayoutBrowser();}
void MainWindow::ApplyFrame(miniwindow::WindowMode mode) {
    if(mode==miniwindow::WindowMode::Hidden)return;
    const bool normal=mode==miniwindow::WindowMode::Normal||mode==miniwindow::WindowMode::Maximized;
    const auto presenter=AppWindow().Presenter().as<Microsoft::UI::Windowing::OverlappedPresenter>();
    // Draw icon and text in one XAML row so both share the same vertical center.
    // Keep system caption buttons and native dragging, including double-click.
    presenter.SetBorderAndTitleBar(normal,normal);
    ExtendsContentIntoTitleBar(true);
    if(normal){
        AppWindow().TitleBar().PreferredHeightOption(Microsoft::UI::Windowing::TitleBarHeightOption::Standard);
        SetTitleBar(CaptionDragArea());
        UpdateCaptionLayout();
    }else SetTitleBar(nullptr);
    miniwindow::ThemeSync::Apply(hwnd_,state_.settings.themeMode,Root(),AppWindow());
}
void MainWindow::UpdateCaptionLayout() {
    if(windowService_&&windowService_->Immersive())return;
    const auto bar=AppWindow().TitleBar();
    const double scale=std::max(1U,GetDpiForWindow(hwnd_))/96.0;
    CaptionRow().Height(std::max(32.0,bar.Height()/scale));
    CaptionLeftInset().Width({bar.LeftInset()/scale,Microsoft::UI::Xaml::GridUnitType::Pixel});
    CaptionRightInset().Width({bar.RightInset()/scale,Microsoft::UI::Xaml::GridUnitType::Pixel});
}
void MainWindow::SyncWindowState(){if(!windowService_)return;if(input_)input_->CancelGesture();state_.windowHidden=windowService_->Hidden();state_.immersionActive=windowService_->Immersive();state_.windowMode=windowService_->VisibleMode();SyncPreview();FitPhoneToolbar();if(state_.windowHidden||state_.immersionActive){WebSlot().ReleasePointerCaptures();if(browser_)browser_->CancelMouseInput();}if(browser_)browser_->SetVisible(!state_.windowHidden);if(input_){input_->RefreshRuntime();input_->SetImmersiveWebFullscreen(webFullscreen_&&state_.immersionActive);}if(coordinator_)coordinator_->OnWindowState(state_.windowMode,state_.windowHidden,state_.immersionActive);UpdateChromeLayout();LayoutBrowser();}
void MainWindow::MaximizeClick(Windows::Foundation::IInspectable const&,Microsoft::UI::Xaml::RoutedEventArgs const&){if(phone_&&!phoneExpanded_)SetPhoneExpanded(true);auto result=windowService_->SetMode(windowService_->Mode()==miniwindow::WindowMode::Maximized?miniwindow::WindowMode::Normal:miniwindow::WindowMode::Maximized);SyncWindowState();if(!result.ok)ShowError(result.message);}
void MainWindow::ImmersionClick(Windows::Foundation::IInspectable const&,Microsoft::UI::Xaml::RoutedEventArgs const&){
    if(phone_){
        const bool hide=!windowService_->Hidden();
        auto result=windowService_->SetHidden(hide);
        input_->SetPhoneImmersion(result.ok&&hide);
        SyncWindowState();
        if(!result.ok)ShowError(result.message);
        return;
    }
    auto result=windowService_->Immersive()?windowService_->SetMode(windowService_->ImmersionReturnMode()):windowService_->SetMode(state_.settings.immersionStyle==miniwindow::ImmersionStyle::Hole?miniwindow::WindowMode::ImmersionHole:miniwindow::WindowMode::ImmersionAutoHide);SyncWindowState();if(!result.ok)ShowError(result.message);}
void MainWindow::HideClick(Windows::Foundation::IInspectable const&,Microsoft::UI::Xaml::RoutedEventArgs const&){auto result=windowService_->SetHidden(true);SyncWindowState();if(!result.ok)ShowError(result.message);}
LRESULT CALLBACK MainWindow::WindowProcedure(HWND hwnd,UINT message,WPARAM parameter,LPARAM data,UINT_PTR,DWORD_PTR reference) {
    auto self=reinterpret_cast<MainWindow*>(reference);if(!self||self->closed_)return DefSubclassProc(hwnd,message,parameter,data);
    if(self->input_)self->input_->OnMessage(message,parameter,data);
    if(self->tray_)self->tray_->HandleMessage(message,parameter,data);
    if(message==WM_SIZE&&self->phone_){
        self->SyncPreview();
        if(parameter!=SIZE_MINIMIZED)self->FitPhoneToolbar();
    }
    if(self->browser_&&(message==WM_MOUSEWHEEL||message==WM_MOUSEHWHEEL)&&self->browser_->HandleParentWheel(message,parameter,data))return 0;
    if(self->windowService_) {
        if(message==WM_SYSCOMMAND){const auto command=parameter&0xfff0;if(command==SC_MAXIMIZE){self->MaximizeClick(nullptr,nullptr);return 0;}if(command==SC_RESTORE&&self->windowService_->Mode()==miniwindow::WindowMode::Maximized){self->MaximizeClick(nullptr,nullptr);return 0;}if(command==SC_MINIMIZE&&self->state_.settings.useSystemTray){self->HideClick(nullptr,nullptr);return 0;}}
        if(message==WM_ACTIVATE&&LOWORD(parameter)!=WA_INACTIVE)self->windowService_->ReassertTopmost();
        if(message==WM_NCHITTEST&&self->windowService_->Immersive())return HTTRANSPARENT;
        if(message==WM_NCHITTEST&&self->windowService_->VisibleMode()==miniwindow::WindowMode::Maximized&&self->state_.settings.maximizedTopDragEnabled){POINT point{GET_X_LPARAM(data),GET_Y_LPARAM(data)};ScreenToClient(hwnd,&point);if(point.y>=0&&point.y<MulDiv(4,GetDpiForWindow(hwnd),96))return HTCAPTION;}
        if(message==WM_NCLBUTTONDOWN&&parameter==HTCAPTION&&self->windowService_->VisibleMode()==miniwindow::WindowMode::Maximized){auto result=self->windowService_->RestoreForDrag({GET_X_LPARAM(data),GET_Y_LPARAM(data)});self->SyncWindowState();if(!result.ok){self->ShowError(result.message);return 0;}}
        if(message==WM_GETMINMAXINFO){auto info=reinterpret_cast<MINMAXINFO*>(data);const bool immersive=self->windowService_->Immersive();const UINT dpi=GetDpiForWindow(hwnd);info->ptMinTrackSize={MulDiv(self->phone_?320:immersive?64:160,dpi,96),MulDiv(self->phone_?(self->phoneExpanded_?340:64):immersive?64:120,dpi,96)};return 0;}
        self->windowService_->HandleMessage(message,parameter,data);
        if(message==WM_MOVING||message==WM_SIZING)return TRUE;
        if(message==WM_DPICHANGED||message==WM_WINDOWPOSCHANGED)self->LayoutBrowser();
    }
    const auto result=DefSubclassProc(hwnd,message,parameter,data);
    if(message==WM_DPICHANGED)self->UpdateCaptionLayout();
    return result;
}

void MainWindow::InitializeBrowserInput(){
    using namespace Microsoft::UI::Xaml::Input;
    auto forward=[weak=get_weak()](UINT kind){return [weak,kind](auto&&,PointerRoutedEventArgs const& args){if(auto self=weak.get();self&&!self->closed_)self->ForwardBrowserPointer(kind,args);};};
    WebSlot().PointerPressed(forward(WM_LBUTTONDOWN));
    WebSlot().PointerReleased(forward(WM_LBUTTONUP));
    WebSlot().PointerMoved(forward(WM_MOUSEMOVE));
    WebSlot().PointerExited(forward(WM_MOUSELEAVE));
    WebSlot().PointerWheelChanged(forward(WM_MOUSEWHEEL));
    auto cancel=[weak=get_weak()](auto&&,PointerRoutedEventArgs const&){if(auto self=weak.get();self&&self->browser_){
        // Release only buttons forwarded to WebView; never leave a stuck drag
        // after capture loss, a dialog, or a mode switch.
        for(auto pair:{std::pair<UINT,UINT>{MK_LBUTTON,WM_LBUTTONUP},{MK_RBUTTON,WM_RBUTTONUP},{MK_MBUTTON,WM_MBUTTONUP},{MK_XBUTTON1,WM_XBUTTONUP},{MK_XBUTTON2,WM_XBUTTONUP}}){
            if(self->browserButtons_&pair.first){self->browserButtons_&=~pair.first;self->browser_->SendMouseInput(pair.second,self->browserButtons_,pair.first==MK_XBUTTON1?XBUTTON1:pair.first==MK_XBUTTON2?XBUTTON2:0,self->browserPointer_);}
        }
        self->browser_->SendMouseInput(WM_MOUSELEAVE,0,0,{});
    }};
    WebSlot().PointerCaptureLost(cancel);WebSlot().PointerCanceled(cancel);
}
void MainWindow::ForwardBrowserPointer(UINT kind,Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const& args){
    if(!browser_||dialogDepth_>0||windowService_->Immersive()||windowService_->Hidden())return;
    if(args.Pointer().PointerDeviceType()!=Microsoft::UI::Input::PointerDeviceType::Mouse)return;
    const auto point=args.GetCurrentPoint(WebSlot());const auto properties=point.Properties();
    const double scale=GetDpiForWindow(hwnd_)/96.0;
    POINT pixels{static_cast<LONG>(std::lround(point.Position().X*scale)),static_cast<LONG>(std::lround(point.Position().Y*scale))};
    UINT keys=(properties.IsLeftButtonPressed()?MK_LBUTTON:0)|(properties.IsRightButtonPressed()?MK_RBUTTON:0)|(properties.IsMiddleButtonPressed()?MK_MBUTTON:0)|(properties.IsXButton1Pressed()?MK_XBUTTON1:0)|(properties.IsXButton2Pressed()?MK_XBUTTON2:0);
    if(GetKeyState(VK_SHIFT)&0x8000)keys|=MK_SHIFT;if(GetKeyState(VK_CONTROL)&0x8000)keys|=MK_CONTROL;
    UINT data=0,button=0;const bool pressed=kind==WM_LBUTTONDOWN,released=kind==WM_LBUTTONUP;
    if(pressed||released){
        using Microsoft::UI::Input::PointerUpdateKind;
        switch(properties.PointerUpdateKind()){
        case PointerUpdateKind::LeftButtonPressed:case PointerUpdateKind::LeftButtonReleased:button=MK_LBUTTON;kind=pressed?WM_LBUTTONDOWN:WM_LBUTTONUP;break;
        case PointerUpdateKind::RightButtonPressed:case PointerUpdateKind::RightButtonReleased:button=MK_RBUTTON;kind=pressed?WM_RBUTTONDOWN:WM_RBUTTONUP;break;
        case PointerUpdateKind::MiddleButtonPressed:case PointerUpdateKind::MiddleButtonReleased:button=MK_MBUTTON;kind=pressed?WM_MBUTTONDOWN:WM_MBUTTONUP;break;
        case PointerUpdateKind::XButton1Pressed:case PointerUpdateKind::XButton1Released:button=MK_XBUTTON1;kind=pressed?WM_XBUTTONDOWN:WM_XBUTTONUP;data=XBUTTON1;break;
        case PointerUpdateKind::XButton2Pressed:case PointerUpdateKind::XButton2Released:button=MK_XBUTTON2;kind=pressed?WM_XBUTTONDOWN:WM_XBUTTONUP;data=XBUTTON2;break;
        default:return;
        }
        if(pressed){
            WebSlot().CapturePointer(args.Pointer());browser_->Focus();
            const auto now=GetTickCount64();
            if(lastBrowserButton_==button&&now-lastBrowserClick_<=GetDoubleClickTime()&&std::abs(pixels.x-lastBrowserPoint_.x)<=GetSystemMetrics(SM_CXDOUBLECLK)/2&&std::abs(pixels.y-lastBrowserPoint_.y)<=GetSystemMetrics(SM_CYDOUBLECLK)/2){kind+=2;lastBrowserButton_=0;}else{lastBrowserButton_=button;lastBrowserClick_=now;}
        }
    }else if(kind==WM_MOUSEWHEEL){
        kind=properties.IsHorizontalMouseWheel()?WM_MOUSEHWHEEL:WM_MOUSEWHEEL;data=static_cast<UINT>(properties.MouseWheelDelta());
    }else if(kind==WM_MOUSELEAVE&&browserButtons_)return;
    if(browser_->SendMouseInput(kind,keys,data,pixels)){
        args.Handled(true);browserPointer_=pixels;browserButtons_=keys&(MK_LBUTTON|MK_RBUTTON|MK_MBUTTON|MK_XBUTTON1|MK_XBUTTON2);
        if(pressed)lastBrowserPoint_=pixels;
    }
    if(released&&!browserButtons_)WebSlot().ReleasePointerCapture(args.Pointer());
}

void MainWindow::RefreshOwnedFocus(){if(input_)input_->RefreshRuntime();}
void MainWindow::HandleHotkey(miniwindow::HotkeyAction action,miniwindow::HotkeyGesture gesture) {
    using miniwindow::HotkeyAction;using miniwindow::HotkeyGesture;using miniwindow::MediaCommand;
    if(action==HotkeyAction::Immersion){ImmersionClick(nullptr,nullptr);return;}
    if(action==HotkeyAction::ToggleHidden){auto result=windowService_->SetHidden(!state_.windowHidden);SyncWindowState();if(!result.ok)ShowError(result.message);return;}
    if(action==HotkeyAction::OpacityUp||action==HotkeyAction::OpacityDown){
        if(!state_.immersionActive||state_.windowHidden)return;
        const auto& settings=state_.settings;
        const int basis=settings.immersionStyle==miniwindow::ImmersionStyle::Hole?settings.holeOpacityPercent:settings.autoHideOpacityPercent;
        coordinator_->UpdateImmersion(settings.immersionStyle,std::clamp(basis+(action==HotkeyAction::OpacityUp?5:-5),0,100),settings.hoverReductionPercent,settings.holeRadius,true);
        return;
    }
    if(action==HotkeyAction::SizeDown||action==HotkeyAction::SizeUp){
        if(phone_)return;
        RECT current{};MONITORINFO monitor{sizeof(monitor)};
        if(state_.windowHidden||IsIconic(hwnd_)||!GetWindowRect(hwnd_,&current)||!GetMonitorInfoW(MonitorFromWindow(hwnd_,MONITOR_DEFAULTTONEAREST),&monitor))return;
        const auto dpi=GetDpiForWindow(hwnd_);const auto frame=xiaochuang::ReadWindowFrameInsets(hwnd_);
        const SIZE minimum{std::max(1L,MulDiv(state_.immersionActive?64:160,dpi,96)-frame.left-frame.right),std::max(1L,MulDiv(state_.immersionActive?64:120,dpi,96)-frame.top-frame.bottom)};
        const auto target=miniwindow::ResizeWindowBySteps(frame.Visible(current),action==HotkeyAction::SizeUp?1:-1,monitor.rcMonitor,minimum,state_.settings.snapThreshold);
        auto result=windowService_->ResizeNormal(frame.Outer(target));SyncWindowState();if(!result.ok)ShowError(result.message);return;
    }
    if(!browserPort_.host)return;
    MediaCommand command=MediaCommand::TogglePlay;
    if(gesture==HotkeyGesture::HoldStop)command=MediaCommand::StopHold;
    else if(action==HotkeyAction::SeekBackward)command=gesture==HotkeyGesture::HoldStart?MediaCommand::HoldBackward:MediaCommand::SeekBackward;
    else if(action==HotkeyAction::SeekForward)command=gesture==HotkeyGesture::HoldStart?MediaCommand::HoldForward:MediaCommand::SeekForward;
    else if(action==HotkeyAction::Previous)command=MediaCommand::Previous;
    else if(action==HotkeyAction::Next)command=MediaCommand::Next;
    browserPort_.ExecuteMedia(command,state_.settings.holdPlaybackRate);
}

}

namespace {
using namespace winrt;
using namespace winrt::Microsoft::UI::Xaml;
using namespace winrt::Microsoft::UI::Xaml::Controls;
MenuFlyoutItem MenuCommand(std::wstring title,std::function<void()> action,bool enabled=true){MenuFlyoutItem item;item.Text(title);item.MaxWidth(420);item.IsEnabled(enabled);item.Click([action](auto&&,auto&&){action();});return item;}
}
namespace winrt::MiniWindow::implementation {
void MainWindow::UpdatePhoneLabels(){
    using miniwindow::HotkeyAction;
    auto label=[&](Button button,const wchar_t* text,HotkeyAction action){
        const auto& key=state_.hotkeys[xiaochuang::HotkeyIndex(action)];
        auto value=std::wstring(text)+L" · "+(key.enabled?xiaochuang::HotkeyDisplayText(key):L"未启用");
        auto caption=button.Content().try_as<TextBlock>();
        if(!caption){
            caption=TextBlock();
            caption.TextAlignment(TextAlignment::Center);
            caption.TextWrapping(TextWrapping::Wrap);
            button.Content(caption);
        }
        if(caption.Text()==value)return;
        caption.Text(value);
        ToolTipService::SetToolTip(button,box_value(value));
    };
    label(PlayButton(),L"播放/暂停",HotkeyAction::PlayPause);
    label(RewindButton(),L"快退",HotkeyAction::SeekBackward);
    label(SeekButton(),L"快进",HotkeyAction::SeekForward);
    label(PreviousButton(),L"上集",HotkeyAction::Previous);
    label(NextButton(),L"下集",HotkeyAction::Next);
    label(PhoneHideButton(),L"沉浸",HotkeyAction::Immersion);
}

void MainWindow::FitPhoneToolbar(){
    if(closed_||!phone_||phoneExpanded_||resizePending_)return;
    resizePending_=true;
    DispatcherQueue().TryEnqueue([weak=get_weak()]{
        auto self=weak.get();
        if(!self)return;
        self->resizePending_=false;
        if(self->closed_||!self->phone_||self->phoneExpanded_||IsIconic(self->hwnd_)||
           self->windowService_->Hidden()||self->windowService_->ApplyingMode())return;
        if(self->windowService_->VisibleMode()==miniwindow::WindowMode::Maximized){
            self->windowService_->RestoreNormal();
            self->SyncWindowState();
        }
        RECT outer{},client{};
        GetWindowRect(self->hwnd_,&outer);
        GetClientRect(self->hwnd_,&client);
        const double scale=GetDpiForWindow(self->hwnd_)/96.0;
        const double rows=self->Chrome().ActualHeight()+
            (self->ErrorPanel().Visibility()==Visibility::Visible?self->ErrorPanel().ActualHeight():0);
        if(rows<=0)return;
        const int height=static_cast<int>(std::ceil(rows*scale))+outer.bottom-outer.top-client.bottom;
        const int width=std::max<int>(outer.right-outer.left,static_cast<int>(320*scale));
        if(height!=outer.bottom-outer.top||width!=outer.right-outer.left)
            SetWindowPos(self->hwnd_,nullptr,0,0,width,height,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
    });
}

void MainWindow::SetPhoneExpanded(bool expanded){
    if(!phone_)return;
    phoneExpanded_=expanded;
    PhonePanel().Visibility(expanded?Visibility::Visible:Visibility::Collapsed);
    auto rect=windowService_->NormalRect();
    if(expanded){
        windowService_->SetExpandedHeight(0);
        rect.bottom=rect.top+std::max<LONG>(rect.bottom-rect.top,MulDiv(500,GetDpiForWindow(hwnd_),96));
        windowService_->ApplyGeometry(rect,false);
        SyncWindowState();
    }else{
        windowService_->SetExpandedHeight(rect.bottom-rect.top);
        FitPhoneToolbar();
    }
    SyncPreview();
}

void MainWindow::SyncPreview(){
    const bool visible=!closed_&&phone_&&phoneReady_&&phoneExpanded_&&
        !windowService_->Hidden()&&!IsIconic(hwnd_);
    if(previewActive_==visible)return;
    previewActive_=visible;
    if(visible){
        PhoneStatus().Text(L"正在获取手机截图…");
        previewTimer_.Start();
        ReadPhoneScreen();
    }else{
        previewTimer_.Stop();
        ++previewGeneration_;
        previewStop_.request_stop();
        previewBusy_=false;
        PhoneImage().Source(nullptr);
    }
}

winrt::fire_and_forget MainWindow::ReadPhoneScreen(std::optional<POINT> tap){
    if(!previewActive_)co_return;
    auto lifetime=get_strong();
    auto serial=state_.adbSerial;
    previewBusy_=true;
    const auto generation=++previewGeneration_;
    previewStop_.request_stop();
    previewStop_=std::stop_source{};
    auto token=previewStop_.get_token();
    winrt::apartment_context ui;
    std::string png;
    std::wstring error;
    co_await winrt::resume_background();
    try{
        if(tap){
            miniwindow::AdbBrowser::Tap(serial,*tap,token);
            co_await winrt::resume_after(std::chrono::seconds(1));
        }
        png=miniwindow::AdbBrowser::Screenshot(serial,token);
    }catch(const std::wstring& reason){error=reason;}
    catch(...){error=L"无法获取手机截图。";}
    co_await ui;
    if(closed_||generation!=previewGeneration_)co_return;
    if(error.empty()){
        try{
            using namespace Windows::Storage::Streams;
            InMemoryRandomAccessStream stream;
            DataWriter writer(stream.GetOutputStreamAt(0));
            auto bytes=reinterpret_cast<const uint8_t*>(png.data());
            writer.WriteBytes(winrt::array_view<const uint8_t>(bytes,bytes+png.size()));
            co_await writer.StoreAsync();
            writer.DetachStream();
            stream.Seek(0);
            Media::Imaging::BitmapImage bitmap;
            co_await bitmap.SetSourceAsync(stream);
            if(closed_||generation!=previewGeneration_)co_return;
            // Fit a newly opened landscape preview once, then respect manual resizing.
            auto old=PhoneImage().Source().try_as<Media::Imaging::BitmapImage>();
            if(bitmap.PixelWidth()>bitmap.PixelHeight()&&(!old||old.PixelWidth()<=old.PixelHeight())&&
               windowService_->VisibleMode()==miniwindow::WindowMode::Normal){
                const auto pad=TouchPad();
                const double needed=pad.ActualWidth()*bitmap.PixelHeight()/bitmap.PixelWidth();
                if(needed>pad.ActualHeight()+1){
                    auto rect=windowService_->NormalRect();
                    rect.bottom+=static_cast<LONG>(std::ceil((needed-pad.ActualHeight())*GetDpiForWindow(hwnd_)/96.0));
                    windowService_->ApplyGeometry(rect,false);
                }
            }
            PhoneImage().Source(bitmap);
            PhoneStatus().Text(L"");
        }catch(...){error=L"无法显示手机截图。";}
    }
    if(closed_||generation!=previewGeneration_)co_return;
    if(!error.empty()){
        PhoneImage().Source(nullptr);
        PhoneStatus().Text(error);
    }
    previewBusy_=false;
}

winrt::fire_and_forget MainWindow::ShowDevices(){
    auto lifetime=get_strong();
    DeviceButton().IsEnabled(false);
    winrt::apartment_context ui;
    co_await winrt::resume_background();
    auto list=miniwindow::AdbBrowser::Devices();
    co_await ui;
    if(closed_)co_return;
    DeviceButton().IsEnabled(true);
    MenuFlyout menu;
    auto select=[weak=get_weak()](std::wstring serial){
        return [weak,serial]{if(auto self=weak.get();self&&!self->closed_)self->SelectDevice(serial);};
    };
    menu.Items().Append(MenuCommand(phone_?L"切回本机 WebView2":L"本机 WebView2（当前）",select(L""),phone_!=nullptr));
    if(phone_){
        menu.Items().Append(MenuCommand(L"重新连接 · "+state_.adbSerial,select(state_.adbSerial)));
        menu.Items().Append(MenuFlyoutSeparator());
        if(phoneSupportsDesktop_){
            ToggleMenuFlyoutItem desktop;
            desktop.Text(L"桌面网页模式");
            desktop.IsChecked(state_.adbDesktop);
            desktop.Click([weak=get_weak(),generation=deviceGeneration_](auto&&,auto&&){
                if(auto self=weak.get();self&&self->phone_&&self->deviceGeneration_==generation){
                    self->state_.adbDesktop=!self->state_.adbDesktop;
                    self->phone_->Command(self->state_.adbDesktop?L"desktop":L"mobile");
                    self->coordinator_->FlushSettings();
                }
            });
            menu.Items().Append(desktop);
            menu.Items().Append(MenuCommand(L"清除手机端 Cookie…",[weak=get_weak(),generation=deviceGeneration_]{
                if(auto self=weak.get();self&&self->phone_&&self->deviceGeneration_==generation)
                    self->phone_->Command(L"confirmClearCookies");
            }));
        }else if(phoneReady_)menu.Items().Append(MenuCommand(L"桌面模式需手机端 1.1 或更高版本",[]{},false));
    }
    menu.Items().Append(MenuFlyoutSeparator());
    if(!list.message.empty())menu.Items().Append(MenuCommand(list.message,[]{},false));
    for(const auto& serial:list.devices)if(serial!=state_.adbSerial)
        menu.Items().Append(MenuCommand(L"ADB · "+serial,select(serial)));
    menu.Items().Append(MenuCommand(L"刷新设备列表",[weak=get_weak()]{if(auto self=weak.get())self->ShowDevices();}));
    menu.ShowAt(DeviceButton());
}

void MainWindow::SelectDevice(std::wstring serial){
    if(closed_)return;
    input_->CancelGesture();
    if(immersionPanel_)immersionPanel_->ClosePanel();
    if(windowService_->Immersive()){
        auto result=windowService_->RestoreNormal();SyncWindowState();
        if(!result.ok){ShowError(result.message);return;}
    }
    if(phone_){
        phoneReady_=false;
        SyncPreview();
        if(serial.empty()&&!phoneExpanded_)SetPhoneExpanded(true);
    }
    const auto generation=++deviceGeneration_;
    browserPort_.host=nullptr;
    phone_.reset();
    phoneBack_=false;
    phoneSupportsDesktop_=false;
    auto previous=std::move(liveTabs_);
    liveTabs_.clear();browser_.reset();activeTabId_=0;
    for(auto& [id,tab]:previous)tab->host->Close();
    webFullscreen_=webFocused_=false;
    windowService_->OnWebFullscreen(false);
    input_->SetImmersiveWebFullscreen(false);
    bool changed=serial!=state_.adbSerial;
    state_.adbSerial=serial;
    const bool local=serial.empty();
    tray_->SetPhoneMode(!local);
    PhonePanel().Visibility(Visibility::Collapsed);
    WebSlot().Visibility(local?Visibility::Visible:Visibility::Collapsed);
    ToolTipService::SetToolTip(ImmersionButton(),box_value(local?L"进入 / 退出沉浸":L"隐藏电脑窗口，手机继续播放"));
    input_->ReloadBindings();
    coordinator_->OnBrowserState(false,false,L"");
    if(local){
        phoneExpanded_=false;
        ToolTipService::SetToolTip(DeviceButton(),box_value(L"控制模式 · 本机 / ADB 手机"));
        StartBrowser();
    }
    else{
        PhoneStatus().Text(L"正在连接 · "+serial);
        phone_=std::make_unique<miniwindow::AdbBrowser>(directory_,serial,
            [weak=get_weak(),queue=DispatcherQueue(),generation](miniwindow::PhoneEvent event){
                queue.TryEnqueue([weak,generation,event=std::move(event)]{
                    if(auto self=weak.get();self&&!self->closed_&&self->deviceGeneration_==generation)
                        self->PhoneUpdate(event);
                });
            });
        browserPort_.host=phone_.get();
        phone_->Command(state_.adbDesktop?L"desktop":L"mobile");
        SetPhoneExpanded(!changed&&phoneExpanded_);
        SyncBrowserTabs();
    }
    if(changed)coordinator_->FlushSettings();
}
void MainWindow::PhoneUpdate(miniwindow::PhoneEvent event){
    if(!event.status.empty()){
        phoneReady_=event.connected;
        PhoneStatus().Text(event.status);
        if(!phoneReady_)ToolTipService::SetToolTip(DeviceButton(),box_value(event.status+L" · 右键选择设备"));
        else ToolTipService::SetToolTip(DeviceButton(),box_value(event.status+L" · 点击展开或收起，右键切换设备"));
        SyncPreview();
    }
    if(event.tab)phoneSupportsDesktop_=event.supportsDesktop;
    if(event.tab && !event.url.empty())coordinator_->OnDocument(event.url,event.title.empty()?event.url:event.title,event.tab);
    if(!event.tab||event.tab==activeTabId_){
        phoneBack_=event.back;
        coordinator_->OnBrowserState(event.connected,event.loading,event.error);
    }
}

void MainWindow::InitializeChrome(){
    previewTimer_=DispatcherTimer();
    previewTimer_.Interval(std::chrono::milliseconds(1200));
    previewTimer_.Tick([weak=get_weak()](auto&&,auto&&){if(auto self=weak.get();self&&self->previewActive_&&!self->previewBusy_)self->ReadPhoneScreen();});
    DeviceButton().Click([weak=get_weak()](auto&&,auto&&){
        if(auto self=weak.get()){
            if(self->phone_)self->SetPhoneExpanded(!self->phoneExpanded_);
            else self->ShowDevices();
        }
    });
    DeviceButton().RightTapped([weak=get_weak()](auto&&,auto const& args){if(auto self=weak.get()){args.Handled(true);self->ShowDevices();}});
    DevicesButton().Click([weak=get_weak()](auto&&,auto&&){if(auto self=weak.get())self->ShowDevices();});
    CaptureButton().Click([weak=get_weak()](auto&&,auto&&){if(auto self=weak.get();self&&self->previewActive_&&!self->previewBusy_)self->ReadPhoneScreen();});
    PhoneHideButton().Click([weak=get_weak()](auto&&,auto&&){if(auto self=weak.get())self->ImmersionClick(nullptr,nullptr);});
    auto fit=[weak=get_weak()](auto&&,auto&&){if(auto self=weak.get())self->FitPhoneToolbar();};
    Chrome().SizeChanged(fit);
    ErrorPanel().SizeChanged(fit);
    ForwardButton().Click([weak=get_weak()](auto&&,auto&&){if(auto self=weak.get();self&&self->phone_)self->phone_->Command(L"forward");});
    auto media=[weak=get_weak()](miniwindow::MediaCommand cmd){
        return [weak,cmd](auto&&,auto&&){if(auto self=weak.get();self&&self->phone_)self->phone_->ExecuteMedia(cmd,self->state_.settings.holdPlaybackRate);};
    };
    PreviousButton().Click(media(miniwindow::MediaCommand::Previous));
    RewindButton().Click(media(miniwindow::MediaCommand::SeekBackward));
    PlayButton().Click(media(miniwindow::MediaCommand::TogglePlay));
    SeekButton().Click(media(miniwindow::MediaCommand::SeekForward));
    NextButton().Click(media(miniwindow::MediaCommand::Next));
    TouchPad().Tapped([weak=get_weak()](auto&&,auto const& args){
        if(auto self=weak.get();self&&self->phone_){
            auto pad=self->TouchPad();auto pos=args.GetPosition(pad);
            auto bitmap=self->PhoneImage().Source().try_as<Media::Imaging::BitmapImage>();
            if(!bitmap||!self->previewActive_)return;
            auto pixel=miniwindow::PhonePixel(pos.X,pos.Y,pad.ActualWidth(),pad.ActualHeight(),bitmap.PixelWidth(),bitmap.PixelHeight());
            if(pixel)self->ReadPhoneScreen(pixel);
        }
    });
    TouchPad().PointerWheelChanged([weak=get_weak()](auto&&,auto const& args){
        if(auto self=weak.get();self&&self->phone_){
            self->phone_->Scroll(args.GetCurrentPoint(self->TouchPad()).Properties().MouseWheelDelta());
            args.Handled(true);
        }
    });
    Tabs().AddTabButtonClick([weak=get_weak()](auto&&,auto&&){if(auto self=weak.get())self->coordinator_->AddTab(self->state_.settings.homeUrl);});
    Tabs().SelectionChanged([weak=get_weak()](auto&&,auto&&){if(auto self=weak.get();self&&!self->syncingTabs_&&self->Tabs().SelectedIndex()>=0)self->coordinator_->SelectTab(static_cast<size_t>(self->Tabs().SelectedIndex()));});
    Tabs().TabCloseRequested([weak=get_weak()](auto&&,auto const& args){if(auto self=weak.get()){uint32_t index=0;if(self->Tabs().TabItems().IndexOf(args.Tab(),index))self->coordinator_->CloseTab(index);}});
    BackButton().Click([weak=get_weak()](auto&&,auto&&){if(auto self=weak.get()){if(self->phone_)self->phone_->Command(L"back");else if(self->browser_)self->browser_->GoBack();}});
    RefreshButton().Click([weak=get_weak()](auto&&,auto&&){if(auto self=weak.get()){if(self->phone_)self->phone_->Command(L"refresh");else if(self->browser_)self->browser_->RefreshOrStop();}});
    StarButton().Click([weak=get_weak()](auto&&,auto&&){if(auto self=weak.get())self->ToggleBookmarkAsync();});
    BookmarksButton().Click([weak=get_weak()](auto&&,auto&&){if(auto self=weak.get())self->ShowBookmarks(self->BookmarksButton());});
    PresetsButton().Click([weak=get_weak()](auto&&,auto&&){if(auto self=weak.get())self->ShowPresets(self->PresetsButton());});
    auto settings=[weak=get_weak()](auto&&,auto&&){if(auto self=weak.get())self->OpenManagement(miniwindow::ManagementPage::Settings);};
    SettingsButton().Click(settings);ErrorSettingsButton().Click(settings);
    TabMenuButton().Click([weak=get_weak()](auto&&,auto&&){if(auto self=weak.get())self->ShowTabMenu();});
    Root().SizeChanged([weak=get_weak()](auto&&,auto&&){if(auto self=weak.get()){self->UpdateChromeLayout();self->LayoutBrowser();}});
    RenderSnapshot(coordinator_->Snapshot());
}
void MainWindow::RenderSnapshot(const miniwindow::AppSnapshot& snapshot){
    if(closed_)return;
    ShowError(snapshot.error);FitPhoneToolbar();const auto& state=snapshot.state;
    if(phone_)UpdatePhoneLabels();
    const auto& active=state.tabs[static_cast<size_t>(state.currentTabIndex)];
    if(renderedTab_!=state.currentTabIndex||(renderedUrl_!=active.url&&!miniwindow::HasOwnedTextFocus(Root().XamlRoot())))Address().Text(active.url);
    renderedTab_=state.currentTabIndex;renderedUrl_=active.url;
    Title(active.title.empty()?L"小窗浏览器":active.title);CaptionTitle().Text(Title());ActiveTabTitle().Text(active.title.empty()?L"网页":active.title);
    std::wstring identity;for(const auto& tab:state.tabs)identity+=std::to_wstring(tab.title.size())+L":"+tab.title+L"|"+std::to_wstring(tab.url.size())+L":"+tab.url+L";";
    syncingTabs_=true;
    if(identity!=renderedTabs_){renderedTabs_=std::move(identity);Tabs().TabItems().Clear();for(size_t i=0;i<state.tabs.size();++i){
        Microsoft::UI::Xaml::Controls::TabViewItem item;item.Header(box_value(state.tabs[i].title));item.IsClosable(true);
        Microsoft::UI::Xaml::Controls::ToolTipService::SetToolTip(item,box_value(state.tabs[i].title+L"\n"+state.tabs[i].url));
        Microsoft::UI::Xaml::Controls::MenuFlyout menu;
        menu.Items().Append(MenuCommand(L"关闭当前标签",[weak=get_weak(),i]{if(auto self=weak.get())self->coordinator_->CloseTab(i);}));
        menu.Items().Append(MenuCommand(L"关闭其他标签",[weak=get_weak(),i]{if(auto self=weak.get())self->coordinator_->CloseOtherTabs(i);}));
        menu.Items().Append(MenuCommand(L"关闭全部标签",[weak=get_weak()]{if(auto self=weak.get())self->coordinator_->CloseAllTabs();}));
        item.ContextFlyout(menu);Tabs().TabItems().Append(item);
    }}
    Tabs().SelectedIndex(state.currentTabIndex);syncingTabs_=false;
    BackButton().IsEnabled(phone_?phoneBack_:browser_&&browser_->CanGoBack());RefreshButton().Content(box_value(snapshot.loading?L"\xE71A":L"\xE72C"));
    const bool bookmarked=std::any_of(state.bookmarks.begin(),state.bookmarks.end(),[&](const auto& item){return item.url==active.url;});StarButton().Content(box_value(bookmarked?L"\xE735":L"\xE734"));
    if(management_)management_->Refresh();if(immersionPanel_)immersionPanel_->Refresh();UpdateChromeLayout();
}
void MainWindow::UpdateChromeLayout(){
    using namespace Microsoft::UI::Xaml;using Controls::Grid;
    UpdateCaptionLayout();
    const double width=Root().ActualWidth();
    if(phoneExpanded_){
        auto actions=PhoneActions();
        auto columns=actions.ColumnDefinitions();
        const int count=miniwindow::PhoneActionColumns(width-12);
        if(static_cast<int>(columns.Size())!=count){
            columns.Clear();
            for(int i=0;i<count;++i){
                Controls::ColumnDefinition column;
                column.Width({1,GridUnitType::Star});
                columns.Append(column);
            }
            int index=0,cell=0;
            for(const auto& child:actions.Children()){
                auto button=child.as<FrameworkElement>();
                const int span=miniwindow::PhoneActionSpan(count,index++);
                Grid::SetRow(button,cell/count);
                Grid::SetColumn(button,cell%count);
                Grid::SetColumnSpan(button,span);
                cell+=span;
            }
        }
    }
    const bool stacked=width<448,tiny=width<248;
    // The address gets the remaining width. Small windows wrap the same
    // controls to additional rows instead of hiding them in an overflow menu.
    Grid::SetRow(AddressField(),0);Grid::SetColumn(AddressField(),stacked?0:1);Grid::SetColumnSpan(AddressField(),stacked?3:1);
    Grid::SetRow(NavigationButtons(),stacked?1:0);Grid::SetColumn(NavigationButtons(),0);
    Grid::SetRow(ActionButtons(),tiny?2:stacked?1:0);Grid::SetColumn(ActionButtons(),tiny?0:2);Grid::SetColumnSpan(ActionButtons(),tiny?3:1);
    ActionButtons().HorizontalAlignment(tiny?HorizontalAlignment::Left:HorizontalAlignment::Right);
    const bool tabs=width>=260;
    Tabs().Visibility(tabs?Visibility::Visible:Visibility::Collapsed);TabMenuButton().Visibility(tabs?Visibility::Collapsed:Visibility::Visible);
}
void MainWindow::FillBookmarkMenu(Windows::Foundation::Collections::IVector<Microsoft::UI::Xaml::Controls::MenuFlyoutItemBase> const& items){
    const auto& bookmarks=coordinator_->Snapshot().state.bookmarks;
    if(bookmarks.empty())items.Append(MenuCommand(L"暂无书签，点击星标收藏",[]{},false));
    for(size_t i=0;i<bookmarks.size();++i){auto item=MenuCommand(bookmarks[i].title,[weak=get_weak(),i]{if(auto self=weak.get())self->coordinator_->OpenBookmark(i);});Microsoft::UI::Xaml::Controls::ToolTipService::SetToolTip(item,box_value(bookmarks[i].title+L"\n"+bookmarks[i].url));items.Append(item);}
    items.Append(Microsoft::UI::Xaml::Controls::MenuFlyoutSeparator());items.Append(MenuCommand(L"管理书签…",[weak=get_weak()]{if(auto self=weak.get())self->OpenManagement(miniwindow::ManagementPage::Bookmarks);}));
}
void MainWindow::ShowBookmarks(Microsoft::UI::Xaml::FrameworkElement const& anchor){Microsoft::UI::Xaml::Controls::MenuFlyout flyout;FillBookmarkMenu(flyout.Items());flyout.ShowAt(anchor);}
void MainWindow::FillPresetMenu(Windows::Foundation::Collections::IVector<Microsoft::UI::Xaml::Controls::MenuFlyoutItemBase> const& items){
    const auto& presets=coordinator_->Snapshot().state.presets;
    if(presets.empty())items.Append(MenuCommand(L"暂无预设，可在管理页保存当前场景",[]{},false));
    for(const auto& preset:presets){
        auto item=MenuCommand(preset.name,[weak=get_weak(),name=preset.name]{if(auto self=weak.get())self->ApplyPresetAsync(name);});
        Microsoft::UI::Xaml::Controls::ToolTipService::SetToolTip(item,box_value(std::to_wstring(preset.tabs.size())+L" 个标签 · "+std::to_wstring(preset.normalRect.right-preset.normalRect.left)+L" × "+std::to_wstring(preset.normalRect.bottom-preset.normalRect.top)));
        items.Append(item);
    }
    items.Append(Microsoft::UI::Xaml::Controls::MenuFlyoutSeparator());
    items.Append(MenuCommand(L"管理预设…",[weak=get_weak()]{if(auto self=weak.get())self->OpenManagement(miniwindow::ManagementPage::Presets);}));
}
void MainWindow::ShowPresets(Microsoft::UI::Xaml::FrameworkElement const& anchor){Microsoft::UI::Xaml::Controls::MenuFlyout flyout;FillPresetMenu(flyout.Items());flyout.ShowAt(anchor);}
Windows::Foundation::IAsyncAction MainWindow::ApplyPresetAsync(std::wstring name){
    auto lifetime=get_strong();
    if(dialogDepth_>0)co_return;
    try {
        if(management_&&!co_await management_->CanLeaveAsync())co_return;
        SetDialogActive(true);auto occlusion=wil::scope_exit([this]{SetDialogActive(false);});
        if(!co_await miniwindow::ui::Confirm(Root().XamlRoot(),L"应用“"+name+L"”？",L"将恢复保存的标签和窗口设置，当前网页输入可能丢失。",L"应用预设"))co_return;
        const auto& presets=coordinator_->Snapshot().state.presets;
        auto found=std::find_if(presets.begin(),presets.end(),[&](const auto& preset){return preset.name==name;});
        if(found==presets.end()){ShowError(L"该预设已被修改或删除，请重新打开列表。");co_return;}
        auto result=coordinator_->ApplyPreset(static_cast<size_t>(found-presets.begin()));SyncWindowState();if(!result.ok)ShowError(result.message);
    }catch(const hresult_error& error){ShowError(std::wstring(error.message()));}
}
void MainWindow::ShowTabMenu(){Microsoft::UI::Xaml::Controls::MenuFlyout flyout;for(size_t i=0;i<state_.tabs.size();++i)flyout.Items().Append(MenuCommand((static_cast<int>(i)==state_.currentTabIndex?L"● ":L"")+state_.tabs[i].title,[weak=get_weak(),i]{if(auto self=weak.get())self->coordinator_->SelectTab(i);}));flyout.Items().Append(Microsoft::UI::Xaml::Controls::MenuFlyoutSeparator());flyout.Items().Append(MenuCommand(L"新建标签",[weak=get_weak()]{if(auto self=weak.get())self->coordinator_->AddTab(self->state_.settings.homeUrl);}));flyout.Items().Append(MenuCommand(L"关闭当前标签",[weak=get_weak()]{if(auto self=weak.get())self->coordinator_->CloseTab(static_cast<size_t>(self->state_.currentTabIndex));}));flyout.Items().Append(MenuCommand(L"关闭其他标签",[weak=get_weak()]{if(auto self=weak.get())self->coordinator_->CloseOtherTabs(static_cast<size_t>(self->state_.currentTabIndex));}));flyout.Items().Append(MenuCommand(L"关闭全部标签",[weak=get_weak()]{if(auto self=weak.get())self->coordinator_->CloseAllTabs();}));flyout.ShowAt(TabMenuButton());}

void MainWindow::OpenManagement(miniwindow::ManagementPage page){
    com_ptr<ManagementWindow> candidate;
    const char* stage="create management window";
    try {
        if(!management_){
            candidate=make_self<ManagementWindow>();
            stage="bind management pages";
            candidate->Bind(hwnd_,*coordinator_,[weak=get_weak()]{if(auto self=weak.get();self&&!self->closed_)self->RefreshOwnedFocus();},[weak=get_weak()](UINT key,UINT modifiers){if(auto self=weak.get();self&&!self->closed_)return self->input_->CaptureKey(key,modifiers);return false;},[weak=get_weak()](auto action){if(auto self=weak.get();self&&!self->closed_)self->input_->BeginCapture(action);},[weak=get_weak()]{if(auto self=weak.get();self&&!self->closed_&&self->input_)self->input_->CancelCapture();});
            // Binding can publish input status. Expose the window only once every page is ready.
            management_=std::move(candidate);
        }
        stage="open management page";
        input_->CancelGesture();management_->Open(page);
    }catch(const hresult_error& error){
        if(candidate){try{candidate->Shutdown();}catch(const hresult_error&){}}
        std::ofstream log(directory_/L"management-error.log",std::ios::app);
        log<<stage<<" HRESULT=0x"<<std::hex<<static_cast<uint32_t>(error.code().value)
           <<" "<<winrt::to_string(error.message())<<"\n";
        ShowError(L"设置与管理窗口打开失败："+std::wstring(error.message()));
    }
}
void MainWindow::OpenImmersionPanel(){
 if(phone_)return;
 if(!immersionPanel_){immersionPanel_=make_self<ImmersionPanel>();immersionPanel_->Bind(hwnd_,*coordinator_,[weak=get_weak()]{if(auto self=weak.get();self&&!self->closed_)self->RefreshOwnedFocus();},[weak=get_weak()](UINT key,UINT modifiers){if(auto self=weak.get();self&&!self->closed_)return self->input_->CaptureKey(key,modifiers);return false;});windowService_->SetCursorExclusion([weak=get_weak()](POINT point){if(auto self=weak.get();self&&self->immersionPanel_)return self->immersionPanel_->ContainsScreenPoint(point);return false;});}
 input_->CancelGesture();immersionPanel_->Open();
}
Windows::Foundation::IAsyncAction MainWindow::ToggleBookmarkAsync(){auto lifetime=get_strong();SetDialogActive(true);auto occlusion=wil::scope_exit([this]{SetDialogActive(false);});const auto tab=state_.tabs[static_cast<size_t>(state_.currentTabIndex)];for(size_t i=0;i<state_.bookmarks.size();++i)if(state_.bookmarks[i].url==tab.url){if(co_await miniwindow::ui::Confirm(Root().XamlRoot(),L"取消收藏？",state_.bookmarks[i].title,L"取消收藏"))coordinator_->DeleteBookmark(i);co_return;}coordinator_->SaveBookmark({}, {tab.title.empty()?tab.url:tab.title,tab.url});}
Windows::Foundation::IAsyncAction MainWindow::RequestCloseAsync(){auto lifetime=get_strong();try{if(management_&&!co_await management_->CanLeaveAsync()){closePending_=false;co_return;}state_.session.normalRect=windowService_->NormalRect();state_.session.maximized=windowService_->VisibleMode()==miniwindow::WindowMode::Maximized;const auto result=settings_->Save(state_);if(result.ok){closeApproved_=true;Close();}else{windowService_->RestoreNormal();SyncWindowState();co_await ConfirmCloseAsync(result.message);}}catch(const hresult_error& error){ShowError(std::wstring(error.message()));}closePending_=false;}
}
