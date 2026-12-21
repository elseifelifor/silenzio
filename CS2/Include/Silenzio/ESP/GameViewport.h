#pragma once
#include <algorithm>

namespace Silenzio {
struct ViewRect { float x=0, y=0, width=0, height=0; };
struct GameViewport {
    ViewRect client;
    ViewRect overlay;
    ViewRect clip;
    bool visible=false;
};
inline ViewRect IntersectRects(const ViewRect& a, const ViewRect& b) {
    const float x0=std::max(a.x,b.x), y0=std::max(a.y,b.y);
    const float x1=std::min(a.x+a.width,b.x+b.width), y1=std::min(a.y+a.height,b.y+b.height);
    return {x0,y0,std::max(0.f,x1-x0),std::max(0.f,y1-y0)};
}
inline GameViewport MakeGameViewport(const ViewRect& clientScreen, const ViewRect& overlayScreen, bool active) {
    GameViewport v; v.client=clientScreen; v.overlay=overlayScreen;
    v.clip=IntersectRects(clientScreen,overlayScreen);
    v.visible=active && clientScreen.width>0 && clientScreen.height>0 && v.clip.width>0 && v.clip.height>0;
    return v;
}
inline ViewRect ViewportLocalClip(const GameViewport& v) {
    return {v.clip.x-v.overlay.x,v.clip.y-v.overlay.y,v.clip.width,v.clip.height};
}
inline float ViewportCenterX(const GameViewport& v) { return v.client.x+v.client.width*0.5f; }
inline float ViewportCenterY(const GameViewport& v) { return v.client.y+v.client.height*0.5f; }
}
