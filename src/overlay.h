#pragma once
bool OverlayInstall();   // hooks Direct3D 9 and input; call once from the init thread
void OverlaySetOpen(bool open);
