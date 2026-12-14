#include "Test.h"
#include "../input/InputService.h"
void InputRoutingTests() {
    using namespace xiaochuang;
    miniwindow::AppState state;int triggers=0;
    miniwindow::InputService service(nullptr,state,[&](auto,auto){++triggers;});
    service.BeginCapture(HotkeyAction::PlayPause);CHECK(service.Suppressed());service.CancelCapture();CHECK(!service.Suppressed());
    state.hotkeys[0].enabled=false;service.Dispatch(HotkeyAction::Immersion,HotkeyGesture::Trigger);CHECK(triggers==0);
    state.hotkeys[0].enabled=true;service.Dispatch(HotkeyAction::Immersion,HotkeyGesture::Trigger);CHECK(triggers==1);
    state.adbSerial=L"D";
    CHECK(service.ReloadBindings().ok);
    for(auto action:{HotkeyAction::SizeDown,HotkeyAction::SizeUp,HotkeyAction::OpacityUp,HotkeyAction::OpacityDown}){
        state.hotkeys[HotkeyIndex(action)].enabled=true;
        service.Dispatch(action,HotkeyGesture::Trigger);
    }
    CHECK(triggers==1);
    state.hotkeys[HotkeyIndex(HotkeyAction::PlayPause)].enabled=true;
    service.Dispatch(HotkeyAction::PlayPause,HotkeyGesture::Trigger);CHECK(triggers==2);
    service.Dispatch(HotkeyAction::Immersion,HotkeyGesture::Trigger);CHECK(triggers==3);
    state.adbSerial.clear();CHECK(service.ReloadBindings().ok);
    service.Dispatch(HotkeyAction::Immersion,HotkeyGesture::Trigger);CHECK(triggers==4);
}
