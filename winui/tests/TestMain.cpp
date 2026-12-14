#include "Test.h"
#include <winrt/base.h>
void BookmarkTests();void PresetTests();void LayoutPolicyTests();
void SettingsValidationTests();void SettingsDependencyTests();
void ImmersionPolicyTests();void ImmersionPanelStateTests();
void SessionTests();
void CoordinatorTests();
void WebLifecycleTests();
void PageSignalsTests();
void AtomicFileTests();
void ConfigMigrationTests();
void WindowAdapterTests();
void ThemeStateTests();
void InputRoutingTests();
void HoldCancelTests();
#ifdef TEST_ADB
void AdbTests();
int FakeAdb(int,char**);
#endif
int main(int argc,char** argv) {
#ifdef TEST_ADB
    if(argc>1)return FakeAdb(argc,argv);
#endif
    try {
        winrt::init_apartment();
#ifdef TEST_ADB
        AdbTests();
#endif
        BookmarkTests();PresetTests();LayoutPolicyTests(); SettingsValidationTests();SettingsDependencyTests();ImmersionPolicyTests();ImmersionPanelStateTests();SessionTests(); CoordinatorTests(); WebLifecycleTests(); PageSignalsTests(); AtomicFileTests(); ConfigMigrationTests(); WindowAdapterTests(); ThemeStateTests(); InputRoutingTests(); HoldCancelTests();
        std::cout << "PASS " << tests::checks << " WinUI core checks\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n'; return 1;
    }
}
