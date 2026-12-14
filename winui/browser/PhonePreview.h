#pragma once
#include <windows.h>
#include <algorithm>
#include <optional>

namespace miniwindow {
// Six playback/window actions followed by three device and navigation actions.
inline int PhoneActionColumns(double width) {
    return width>=9*100+8*5 ? 9 : width>=6*100+5*5 ? 6 : 3;
}
inline int PhoneActionSpan(int columns,int index) {
    return columns==6&&index>=6 ? 2 : 1;
}
// Stretch=Uniform centers the screenshot. Reject clicks in the letterbox.
inline std::optional<POINT> PhonePixel(double x,double y,double width,double height,int px,int py) {
    if(width<=0||height<=0||px<=0||py<=0)return {};
    const double scale=std::min(width/px,height/py);
    x=(x-(width-px*scale)/2)/scale;
    y=(y-(height-py*scale)/2)/scale;
    if(x<0||x>=px||y<0||y>=py)return {};
    return POINT{static_cast<LONG>(x),static_cast<LONG>(y)};
}
}
