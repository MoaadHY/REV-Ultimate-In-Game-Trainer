#pragma once
#include "config.h"
void MenuInitStyle();
void MenuTick();                 // once per frame, also while closed
void MenuDraw(bool& open);
bool MenuIsBindingKey();
void MenuToast(const Toggle& t);
bool MenuHasToast();
void MenuDrawToast();
