#pragma once
#include <cstdint>
// MENU1 (native): the menus by keyboard. The arrows move the game's cursor from control to control, Enter clicks, Esc goes back; lists,
// open drop-downs and sliders take the arrows themselves. The controls are read from the game's own objects as the browser version does
// (web/src/focus-page.ts, input.ts). Driving, text fields and a control waiting for its new key get every key untouched.
bool Menu_Key(int vk, bool down, bool repeat);      // true: the game must not see it
void Menu_Tick();                                   // once per pump: clicks in progress
void Menu_MouseMoved(int x, int y);                 // the player's own mouse, game pixels
// thrash_dx11.cpp
extern "C" void Host_MenuMouse(uint32_t message, uint32_t buttons, int x, int y);
extern "C" void Host_MenuKey(unsigned dik, int vk, bool down);
