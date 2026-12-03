#pragma once

constexpr unsigned int desktop_note_capacity = 2048;

struct DesktopState {
    char note[desktop_note_capacity];
    bool alternate_wallpaper;
};

bool desktop_state_load(DesktopState& state);
bool desktop_state_save(const DesktopState& state);
