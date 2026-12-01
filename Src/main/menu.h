// Home screen: 2-column grid of app icons under a status bar (title, time, Wi-Fi, battery).
#pragma once
#define MENU_ITEM_COUNT 8
#define MENU_HEADER_H   40
void menu_draw(void);
int  menu_selected(void);
void menu_select(int index);   // redraws only the old and new tiles
void menu_tick(void);          // call while the menu is shown: refreshes the status bar each second
