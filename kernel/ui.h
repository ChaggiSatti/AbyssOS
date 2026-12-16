#pragma once
#include <stdint.h>

enum class App { Notes, Files, Settings, Monitor, Notepad, Terminal };

struct Window {
    int x, y;
    int width, height;
    const char* title;
    bool visible;
    
    // State for dragging
    bool is_dragged;
    int drag_offset_x;
    int drag_offset_y;
    App app;
    bool minimized = false;
    bool maximized = false;
    int restore_x = 0, restore_y = 0;
    int restore_width = 0, restore_height = 0;
};

void ui_request_redraw();
void ui_render();
void sys_open_notepad(const char* text);
void ui_start();
enum class UiKey : uint8_t {
    Left = 128, Right, Home, End, Delete, Save, Minimize, Maximize, NextApp
};
bool ui_queue_key(uint8_t key);
