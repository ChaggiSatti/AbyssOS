#include "terminal.h"
#include "ui.h"
#include "vesa.h"
#include "mouse.h"
#include "fat32.h"
#include "loader.h"
#include "timer.h"
#include "desktop_state.h"
#include "io.h"

static bool needs_redraw = true;

void ui_request_redraw() {
    __atomic_store_n(&needs_redraw, true, __ATOMIC_RELAXED);
}

static Window windows[] = {
    {155, 120, 370, 200, "Settings", false, false, 0, 0, App::Settings},
    {540, 210, 350, 190, "System Monitor", false, false, 0, 0, App::Monitor},
    {145, 100, 370, 322, "File Explorer", false, false, 0, 0, App::Files},
    {345, 205, 440, 310, "Notepad", false, false, 0, 0, App::Notepad},
    {300, 175, 420, 350, "Notes", false, false, 0, 0, App::Notes},
    {145, 120, 660, 380, "Terminal", false, false, 0, 0, App::Terminal}
};
static const int num_windows = sizeof(windows) / sizeof(windows[0]);

struct Launcher {
    App app;
    const char* label;
    uint32_t color;
};
static constexpr Launcher launchers[] = {
    {App::Notes, "Notes", 0xFFE398},
    {App::Files, "Files", 0x80D5FA},
    {App::Settings, "Settings", 0xBBA9FF},
    {App::Monitor, "Monitor", 0x98E7B8},
    {App::Terminal, "Terminal", 0x95DCC6}
};
static constexpr int launcher_x = 12;
static constexpr int launcher_y = 24;
static constexpr int launcher_width = 76;
static constexpr int launcher_pitch = 72;
static constexpr int taskbar_y = 732;
static constexpr int power_x = 908;
static constexpr int menu_y = taskbar_y - 132;
static constexpr int menu_width = 152;
static constexpr int menu_x = 1024 - menu_width - 8;

enum class Session { Desktop, Locked, Sleeping };
enum class PowerAction { Lock, Sleep, Restart, Shutdown };
struct PowerItem {
    PowerAction action;
    const char* label;
};
static constexpr PowerItem power_items[] = {
    {PowerAction::Lock, "Lock"},
    {PowerAction::Sleep, "Sleep"},
    {PowerAction::Restart, "Restart"},
    {PowerAction::Shutdown, "Shut Down"},
};
static constexpr App taskbar_apps[] = {
    App::Notes, App::Files, App::Settings, App::Monitor, App::Notepad, App::Terminal,
};
static Session session = Session::Desktop;
static bool power_menu_open = false;
static bool confirm_power = false;
static PowerAction pending_power = PowerAction::Shutdown;
static const char* power_status = "";
static bool notes_dirty = false;

static DesktopState desktop_state{};
static char notes_text[desktop_note_capacity];
static auto& alternate_wallpaper = desktop_state.alternate_wallpaper;
static bool storage_available = false;
static const char* notes_status = "Session only";
static const char* settings_status = "";
static constexpr int file_rows = 10;
static FAT32_DirectoryItem files[file_rows + 1];
static int file_count = -1;
static uint32_t folder_clusters[16];
static uint32_t folder_pages[16];
static unsigned int folder_depth = 0;
static const char* file_status = "Select a file or folder";
static uint32_t uptime = 0;
static char notepad_text[2048];
static unsigned int notepad_length = 0;
static unsigned int notepad_cursor = 0;
static bool notepad_writable = false;
static bool notepad_dirty = false;
static uint32_t notepad_folder = 0;
static FAT32_DirectoryEntry notepad_file{};
static const char* notepad_status = "Read only";
static unsigned int notes_length = 0;
static unsigned int notes_cursor = 0;

enum class FileDialog { None, Create, ChooseDelete, ConfirmDelete };
static FileDialog file_dialog = FileDialog::None;
static FAT32_DirectoryEntry delete_target{};
static char new_name[9];
static unsigned int new_name_length = 0;

static void report_file_edit(FAT32_Edit result, bool creating) {
    file_dialog = FileDialog::None;
    file_count = -1;
    switch (result) {
    case FAT32_Edit::Ok:
        file_status = creating ? "Text file created" : "Text file deleted";
        break;
    case FAT32_Edit::Invalid:
        file_status = creating ? "Enter a valid short name" : "Select a writable short-name TXT file";
        break;
    case FAT32_Edit::Exists: file_status = "That filename already exists"; break;
    case FAT32_Edit::Full: file_status = "No room for this file"; break;
    case FAT32_Edit::IoError: file_status = "Disk error. Reopen to check the result"; break;
    }
    ui_request_redraw();
}

static void create_text_file(bool use_notes) {
    report_file_edit(fat32_create_text(folder_clusters[folder_depth], new_name,
                                      use_notes ? notes_text : ""), true);
}

// The keyboard interrupt produces bytes and the UI loop consumes them.
static uint8_t key_queue[64];
static unsigned int key_read = 0;
static unsigned int key_write = 0;

static bool desktop_active = false;

void ui_start() {
    storage_available = desktop_state_load(desktop_state);
    while (desktop_state.note[notes_length]) {
        notes_text[notes_length] = desktop_state.note[notes_length];
        ++notes_length;
    }
    notes_cursor = notes_length;
    notes_status = storage_available ? "Ready to save" : "Session only";
    folder_clusters[0] = fat32_root_cluster();
    __atomic_store_n(&desktop_active, true, __ATOMIC_RELAXED);
}

bool ui_queue_key(uint8_t key) {
    if (!__atomic_load_n(&desktop_active, __ATOMIC_RELAXED)) return false;
    const unsigned int write = __atomic_load_n(&key_write, __ATOMIC_RELAXED);
    const unsigned int next = (write + 1) % sizeof(key_queue);
    if (next != __atomic_load_n(&key_read, __ATOMIC_ACQUIRE)) {
        key_queue[write] = key;
        __atomic_store_n(&key_write, next, __ATOMIC_RELEASE);
    }
    return true;
}

static Window& raise_window(int index) {
    const Window selected = windows[index];
    for (int i = index; i < num_windows - 1; ++i) {
        windows[i] = windows[i + 1];
    }
    windows[num_windows - 1] = selected;
    return windows[num_windows - 1];
}

static Window& open_app(App app) {
    int i = 0;
    while (windows[i].app != app) ++i;
    Window& window = raise_window(i);
    window.visible = true;
    window.minimized = false;
    ui_request_redraw();
    return window;
}

static void save_notes() {
    if (!storage_available) return;
    DesktopState updated = desktop_state;
    for (unsigned int i = 0; i <= notes_length; ++i) updated.note[i] = notes_text[i];
    if (desktop_state_save(updated)) {
        desktop_state = updated;
        notes_status = "Note saved";
        notes_dirty = false;
    } else {
        notes_status = "Unable to save note";
    }
    ui_request_redraw();
}

static void save_notepad() {
    if (!notepad_writable || !notepad_dirty) return;
    switch (fat32_save_text(notepad_folder, notepad_file, notepad_text)) {
    case FAT32_Edit::Ok:
        notepad_dirty = false;
        notepad_status = "File saved";
        break;
    case FAT32_Edit::Full: notepad_status = "Not enough free disk space"; break;
    case FAT32_Edit::Invalid: notepad_status = "File changed on disk"; break;
    default: notepad_status = "Disk error. Check the saved file"; break;
    }
    file_count = -1;
    ui_request_redraw();
}

static void toggle_maximize(Window& w) {
    if (w.maximized) {
        w.x = w.restore_x;
        w.y = w.restore_y;
        w.width = w.restore_width;
        w.height = w.restore_height;
    } else {
        w.restore_x = w.x;
        w.restore_y = w.y;
        w.restore_width = w.width;
        w.restore_height = w.height;
        w.x = 96;
        w.y = 8;
        w.width = 920;
        w.height = taskbar_y - w.y - 8;
    }
    w.maximized = !w.maximized;
    ui_request_redraw();
}

static void resume_desktop() {
    session = Session::Desktop;
    ui_request_redraw();
}

static void handle_key(uint8_t key) {
    if (session == Session::Sleeping || (session == Session::Locked && key == '\n')) {
        resume_desktop();
        return;
    }
    if (session == Session::Locked) return;
    if (power_menu_open && key == 27) {
        power_menu_open = false;
        confirm_power = false;
        ui_request_redraw();
        return;
    }
    if (file_dialog != FileDialog::None && key == 27) {
        file_dialog = FileDialog::None;
        file_status = "Select a file or folder";
        ui_request_redraw();
        return;
    }
    if (file_dialog == FileDialog::Create) {
        if (key == '\n') {
            create_text_file(false);
        } else if (key == '\b' && new_name_length) {
            new_name[--new_name_length] = '\0';
        } else if (new_name_length < 8 &&
                   ((key >= 'A' && key <= 'Z') || (key >= 'a' && key <= 'z') ||
                    (key >= '0' && key <= '9') || key == '-' || key == '_')) {
            new_name[new_name_length++] = key;
            new_name[new_name_length] = '\0';
        }
        ui_request_redraw();
        return;
    }
    if (file_dialog == FileDialog::ConfirmDelete || file_dialog == FileDialog::ChooseDelete) return;
    int top = num_windows - 1;
    while (top >= 0 && !windows[top].visible) --top;
    if (top < 0) return;

    if (key == static_cast<uint8_t>(UiKey::NextApp)) {
        for (int i = 0; i < top; ++i) {
            if (windows[i].visible) {
                raise_window(i);
                ui_request_redraw();
                break;
            }
        }
        return;
    }
    if (key == static_cast<uint8_t>(UiKey::Maximize)) {
        toggle_maximize(windows[top]);
        return;
    }
    if (key == static_cast<uint8_t>(UiKey::Minimize)) {
        windows[top].visible = false;
        windows[top].minimized = true;
        ui_request_redraw();
        return;
    }
    if (windows[top].app == App::Terminal) {
        terminal_key(key);
        ui_request_redraw();
        return;
    }
    const bool notes = windows[top].app == App::Notes;
    if (!notes && (windows[top].app != App::Notepad || !notepad_writable)) return;
    char (&text)[2048] = notes ? notes_text : notepad_text;
    auto& length = notes ? notes_length : notepad_length;
    auto& cursor = notes ? notes_cursor : notepad_cursor;

    if (!notes && key == 27 && notepad_dirty) {
        uint8_t saved[sizeof(notepad_text)];
        if (!fat32_read_file(notepad_file, saved, sizeof(saved) - 1)) return;
        saved[notepad_file.size] = 0;
        notepad_dirty = false;
        sys_open_notepad(reinterpret_cast<const char*>(saved));
        notepad_writable = true;
        notepad_status = "Changes discarded";
        return;
    }

    bool edited = false;
    switch (static_cast<UiKey>(key)) {
        case UiKey::Left:
            if (cursor) --cursor;
            break;
        case UiKey::Right:
            if (cursor < length) ++cursor;
            break;
        case UiKey::Home:
            while (cursor && text[cursor - 1] != '\n') --cursor;
            break;
        case UiKey::End:
            while (cursor < length && text[cursor] != '\n') ++cursor;
            break;
        case UiKey::Save:
            if (notes) save_notes();
            else save_notepad();
            return;
        default:
            if (key == '\b' && cursor > 0) {
                --cursor;
            } else if (key != static_cast<uint8_t>(UiKey::Delete)) {
                if ((key != '\n' && (key < ' ' || key > '~')) ||
                    length == sizeof(text) - 1) return;
                for (unsigned int i = length + 1; i > cursor; --i) {
                    text[i] = text[i - 1];
                }
                text[cursor++] = key;
                ++length;
                edited = true;
                break;
            }
            if (cursor == length) return;
            for (unsigned int i = cursor; i < length; ++i) {
                text[i] = text[i + 1];
            }
            --length;
            edited = true;
            break;
    }
    if (edited) {
        if (notes) {
            notes_dirty = true;
            notes_status = storage_available ? "Unsaved changes" : "Session only";
        } else {
            notepad_dirty = true;
            notepad_status = "Unsaved changes";
        }
    }
    ui_request_redraw();
}

static void update_keyboard() {
    unsigned int read = __atomic_load_n(&key_read, __ATOMIC_RELAXED);
    const unsigned int write = __atomic_load_n(&key_write, __ATOMIC_ACQUIRE);
    while (read != write) {
        handle_key(key_queue[read]);
        read = (read + 1) % sizeof(key_queue);
    }
    __atomic_store_n(&key_read, read, __ATOMIC_RELEASE);
}

static void draw_editor(const Window& w, const char* text, unsigned int length,
                        unsigned int cursor, const char* status, bool save_button, uint32_t paper) {
    const int columns = (w.width - 24) / 8;
    const int rows = (w.height - 58) / 12;
    int line = 0;
    int column = 0;
    for (unsigned int i = 0; i < cursor; ++i) {
        if (text[i] == '\n' || ++column == columns) {
            ++line;
            column = 0;
        }
    }

    const int first_line = line >= rows ? line - rows + 1 : 0;
    const int cursor_line = line;
    const int cursor_column = column;
    draw_rect(w.x + 8, w.y + 28, w.width - 16, w.height - 54, paper);
    line = 0;
    column = 0;
    for (unsigned int i = 0; i < length; ++i) {
        const char key = text[i];
        if (key != '\n' && line >= first_line && line < first_line + rows) {
            draw_char(key, w.x + 12 + column * 8, w.y + 32 + (line - first_line) * 12,
                      0x222222, paper, 1);
        }
        if (key == '\n' || ++column == columns) {
            ++line;
            column = 0;
        }
    }
    draw_rect(w.x + 12 + cursor_column * 8, w.y + 41 + (cursor_line - first_line) * 12, 6, 1, 0x222222);
    draw_string(status, w.x + 12, w.y + w.height - 17, 0x333333, 0xCCCCCC, 1);
    if (save_button) {
        draw_rect(w.x + w.width - 68, w.y + w.height - 23, 56, 18, 0x202843);
        draw_string("Save", w.x + w.width - 56, w.y + w.height - 18, 0xFFFFFF, 0x202843, 1);
    }
}

static void draw_launchers() {
    int y = launcher_y;
    for (const Launcher& launcher : launchers) {
        const int x = launcher_x + 22;
        draw_rect(launcher_x, y, launcher_width, 62, 0x202843);
        draw_rect(x, y + 6, 32, 32, launcher.color);
        switch (launcher.app) {
            case App::Notes:
                for (int line = 14; line <= 30; line += 8) {
                    draw_rect(x + 6, y + line, 20, 2, 0x816535);
                }
                break;
            case App::Files:
                draw_rect(x + 5, y + 14, 22, 16, 0x235B80);
                draw_rect(x + 5, y + 11, 10, 4, 0x235B80);
                break;
            case App::Settings:
                draw_char('*', x + 8, y + 14, 0x473476, launcher.color, 2);
                break;
            case App::Monitor:
                draw_rect(x + 5, y + 11, 22, 20, 0x215747);
                draw_line(x + 8, y + 26, x + 23, y + 17, launcher.color);
                break;
            case App::Terminal:
                draw_rect(x + 3, y + 11, 26, 22, 0x202843);
                draw_string(">_", x + 8, y + 18, launcher.color, 0x202843, 1);
                break;
            case App::Notepad:
                break;
        }
        int length = 0;
        while (launcher.label[length]) ++length;
        draw_string(launcher.label, launcher_x + (launcher_width - length * 8) / 2,
                    y + 45, 0xFFFFFF, 0x202843, 1);
        for (const Window& w : windows) {
            if (w.app == launcher.app && (w.visible || w.minimized)) {
                draw_rect(launcher_x + 28, y + 57, 20, 2, w.visible ? launcher.color : 0x8C96AA);
                break;
            }
        }
        y += launcher_pitch;
    }
}

static void draw_settings(const Window& w) {
    draw_string("Display", w.x + 14, w.y + 37, 0x202843, 0xCCCCCC, 2);
    draw_string("1024 x 768  |  32-bit color", w.x + 14, w.y + 65, 0x202843, 0xCCCCCC, 1);
    draw_rect(w.x + 14, w.y + 95, 162, 28, 0x202843);
    draw_string("Change wallpaper", w.x + 27, w.y + 105, 0xFFFFFF, 0x202843, 1);
    draw_string(settings_status, w.x + 14, w.y + 137, 0x202843, 0xCCCCCC, 1);
}

static void draw_monitor(const Window& w) {
    char seconds[11];
    unsigned int value = uptime;
    int digit = sizeof(seconds) - 1;
    seconds[digit] = '\0';
    do {
        seconds[--digit] = '0' + value % 10;
        value /= 10;
    } while (value);
    draw_string("Uptime (seconds)", w.x + 14, w.y + 38, 0x202843, 0xCCCCCC, 1);
    draw_string(seconds + digit, w.x + 14, w.y + 58, 0x202843, 0xCCCCCC, 3);
    draw_string("PIT timer: 100 Hz", w.x + 14, w.y + 113, 0x202843, 0xCCCCCC, 1);
}

void sys_open_notepad(const char* text) {
    if (notepad_dirty) {
        notepad_status = "Save the current file first";
        open_app(App::Notepad);
        return;
    }
    notepad_length = 0;
    while (*text && notepad_length < sizeof(notepad_text) - 1) {
        if (*text != '\r') notepad_text[notepad_length++] = *text;
        ++text;
    }
    notepad_text[notepad_length] = '\0';
    notepad_cursor = 0;
    notepad_writable = false;
    notepad_status = "Read only";
    open_app(App::Notepad);
}

static void draw_window(const Window& window, bool focused) {
    const uint32_t x = window.x, y = window.y, width = window.width, height = window.height;
    const char* title = window.title;
    // Window Body
    draw_rect(x, y, width, height, 0xCCCCCC); // Light gray
    
    // Window Borders (Creates a slight 90s 3D pop-out effect)
    draw_rect(x, y, width, 1, 0xFFFFFF); // Top
    draw_rect(x, y, 1, height, 0xFFFFFF); // Left
    draw_rect(x + width - 1, y, 1, height, 0x555555); // Right
    draw_rect(x, y + height - 1, width, 1, 0x555555); // Bottom
    
    // Title Bar
    const uint32_t title_color = focused ? 0x0000AA : 0x46506B;
    draw_rect(x + 2, y + 2, width - 4, 20, title_color);
    draw_string(title, x + 8, y + 6, 0xFFFFFF, title_color, 1);
    draw_rect(x + width - 23, y + 4, 17, 16, 0xCEDAF8);
    draw_char('X', x + width - 18, y + 8, 0x142650, 0xCEDAF8, 1);
    draw_rect(x + width - 44, y + 4, 17, 16, 0xCEDAF8);
    draw_char(window.maximized ? 'o' : '+', x + width - 39, y + 8, 0x142650, 0xCEDAF8, 1);
    draw_rect(x + width - 65, y + 4, 17, 16, 0xCEDAF8);
    draw_char('-', x + width - 60, y + 8, 0x142650, 0xCEDAF8, 1);
}

bool is_any_window_dragged = false;
bool prev_mouse_left_pressed = false; 

static bool mouse_in(int x, int y, int width, int height) {
    return mouse_x >= x && mouse_x < x + width && mouse_y >= y && mouse_y < y + height;
}

static void choose_power_action(PowerAction action) {
    if (action == PowerAction::Lock || action == PowerAction::Sleep) {
        power_menu_open = false;
        confirm_power = false;
        session = action == PowerAction::Lock ? Session::Locked : Session::Sleeping;
        ui_request_redraw();
        return;
    }
    if ((notes_dirty || notepad_dirty) && (!confirm_power || pending_power != action)) {
        confirm_power = true;
        pending_power = action;
        power_status = "Unsaved text. Click again.";
        ui_request_redraw();
        return;
    }

    confirm_power = false;
    power_status = "Power request failed";
    if (action == PowerAction::Shutdown) {
        // QEMU's default PC machine exposes the ACPI PM control register here.
        outw(0x604, 0x2000);
    } else {
        for (unsigned int attempt = 0; attempt < 100000; ++attempt) {
            if (!(inb(0x64) & 2)) {
                outb(0x64, 0xFE);
                break;
            }
        }
    }
    ui_request_redraw();
}

static bool handle_file_dialog_click() {
    if (file_dialog != FileDialog::Create && file_dialog != FileDialog::ConfirmDelete) return false;
    if (mouse_in(622, 407, 80, 24)) {
        file_dialog = FileDialog::None;
        file_status = "Select a file or folder";
    } else if (mouse_in(322, 407, 138, 24)) {
        if (file_dialog == FileDialog::Create) {
            create_text_file(false);
        } else {
            report_file_edit(fat32_delete_text(folder_clusters[folder_depth], delete_target), false);
        }
    } else if (file_dialog == FileDialog::Create && mouse_in(470, 407, 138, 24)) {
        create_text_file(true);
    }
    ui_request_redraw();
    return true;
}

static void draw_file_dialog() {
    if (file_dialog != FileDialog::Create && file_dialog != FileDialog::ConfirmDelete) return;
    const bool creating = file_dialog == FileDialog::Create;
    const uint32_t panel = 0x202843;
    const uint32_t button = 0x405A91;
    draw_rect(310, 315, 404, 128, panel);
    draw_string(creating ? "New text file" : "Permanently delete this TXT file?",
                322, 329, 0xFFFFFF, panel, 1);
    draw_string(creating ? "Name (up to 8 characters)" : "This removes the file from the disk.",
                322, 349, 0xCEDAF8, panel, 1);
    if (!creating) {
        char label[13];
        unsigned int length = 0;
        for (char c : delete_target.name) if (c != ' ') label[length++] = c;
        for (char c : ".TXT") label[length++] = c;
        draw_string(label, 322, 376, 0xFFE398, panel, 1);
    } else {
        draw_rect(322, 368, 380, 24, 0xFFFFFF);
        draw_string(new_name, 330, 376, 0x202843, 0xFFFFFF, 1);
        draw_string(".TXT", 330 + new_name_length * 8, 376, 0x525B70, 0xFFFFFF, 1);
        draw_rect(470, 407, 138, 24, button);
        draw_string("Copy Notes", 482, 415, 0xFFFFFF, button, 1);
    }
    draw_rect(322, 407, 138, 24, button);
    draw_string(creating ? "Create empty" : "Delete", 334, 415, 0xFFFFFF, button, 1);
    draw_rect(622, 407, 80, 24, button);
    draw_string("Cancel", 636, 415, 0xFFFFFF, button, 1);
}

static bool handle_shell_click() {
    if (session == Session::Sleeping) {
        resume_desktop();
        return true;
    }
    if (session == Session::Locked) {
        if (mouse_in(455, 407, 114, 30)) resume_desktop();
        return true;
    }
    if (mouse_in(power_x, taskbar_y + 5, 104, 26)) {
        power_menu_open = !power_menu_open;
        confirm_power = false;
        power_status = "";
        ui_request_redraw();
        return true;
    }
    if (power_menu_open) {
        int y = menu_y + 26;
        for (const PowerItem& item : power_items) {
            if (mouse_in(menu_x + 6, y, menu_width - 12, 23)) {
                choose_power_action(item.action);
                return true;
            }
            y += 24;
        }
        power_menu_open = false;
        confirm_power = false;
        ui_request_redraw();
        return true;
    }
    if (mouse_y < taskbar_y) return false;

    int x = 12;
    for (App app : taskbar_apps) {
        if (mouse_in(x, taskbar_y + 5, 144, 26)) {
            for (const Window& w : windows) {
                if (w.app == app && (w.visible || w.minimized)) {
                    open_app(app);
                    break;
                }
            }
            break;
        }
        x += 150;
    }
    return true;
}

static void draw_taskbar(const Window* focused) {
    constexpr uint32_t bar = 0x151D33;
    draw_rect(0, taskbar_y, 1024, 768 - taskbar_y, bar);
    draw_rect(0, taskbar_y, 1024, 1, 0x465575);
    int x = 12;
    for (App app : taskbar_apps) {
        for (const Window& w : windows) {
            if (w.app != app || (!w.visible && !w.minimized)) continue;
            const uint32_t fill = &w == focused ? 0x405A91 : 0x272F47;
            draw_rect(x, taskbar_y + 5, 144, 26, fill);
            draw_string(w.title, x + 8, taskbar_y + 14, 0xFFFFFF, fill, 1);
            if (w.minimized) draw_rect(x + 8, taskbar_y + 27, 18, 1, 0xAFB8CE);
            break;
        }
        x += 150;
    }

    const uint32_t power_fill = power_menu_open ? 0x405A91 : 0x272F47;
    draw_rect(power_x, taskbar_y + 5, 104, 26, power_fill);
    draw_string("Power", power_x + 32, taskbar_y + 14, 0xFFFFFF, power_fill, 1);
    if (!power_menu_open) return;

    constexpr uint32_t menu_fill = 0x242E48;
    draw_rect(menu_x, menu_y, menu_width, taskbar_y - menu_y, menu_fill);
    draw_rect(menu_x, menu_y, menu_width, 1, 0x465575);
    draw_string("Power options", menu_x + 12, menu_y + 9, 0xAFBFE3, menu_fill, 1);
    int y = menu_y + 26;
    for (const PowerItem& item : power_items) {
        const uint32_t fill = mouse_in(menu_x + 6, y, menu_width - 12, 23) ? 0x405A91 : menu_fill;
        draw_rect(menu_x + 6, y, menu_width - 12, 23, fill);
        draw_string(item.label, menu_x + 12, y + 7, 0xFFFFFF, fill, 1);
        y += 24;
    }
    if (*power_status) {
        draw_rect(menu_x - 92, menu_y - 26, menu_width + 92, 24, menu_fill);
        draw_string(power_status, menu_x - 82, menu_y - 18, 0xFFE398, menu_fill, 1);
    }
}

static void draw_inactive_session() {
    if (session == Session::Sleeping) {
        draw_rect(0, 0, 1024, 768, 0);
    } else {
        draw_gradient_rect(0, 0, 1024, 768, 0x11162A, 0x253C60);
        draw_rect(352, 298, 320, 164, 0x202843);
        draw_string("Abyss OS", 416, 323, 0xFFFFFF, 0x202843, 3);
        draw_string("Screen locked", 460, 370, 0xCEDAF8, 0x202843, 1);
        draw_rect(455, 407, 114, 30, 0x405A91);
        draw_string("Unlock", 488, 418, 0xFFFFFF, 0x405A91, 1);
        mouse_draw();
    }
    vesa_swap_buffers();
}

static bool ui_update() {
    // 1. If the mouse is released, drop everything
    if (!mouse_left_pressed) {
        for (int i = 0; i < num_windows; i++) {
            windows[i].is_dragged = false;
        }
        is_any_window_dragged = false;
        return false;
    }

    // 2. If we are currently dragging a window, ONLY update that specific window
    if (is_any_window_dragged) {
        for (int i = 0; i < num_windows; i++) {
            Window* w = &windows[i];
            if(!w->visible) continue;
            if (w->is_dragged) {
                int new_x = mouse_x - w->drag_offset_x;
                int new_y = mouse_y - w->drag_offset_y;

                if (new_x < 0) new_x = 0;
                if (new_y < 0) new_y = 0;
                if (new_x + w->width > 1024) new_x = 1024 - w->width;
                if (new_y + w->height > taskbar_y) new_y = taskbar_y - w->height;

                w->x = new_x;
                w->y = new_y;

                ui_request_redraw();
                return false; // Exit early so we don't grab other windows!
            }
        }
    }

    // 3. If we aren't dragging anything yet, check for a NEW click!
    if(mouse_left_pressed and !prev_mouse_left_pressed){
        if (handle_file_dialog_click() || handle_shell_click()) return false;
        if (file_dialog == FileDialog::ChooseDelete) {
            for (const Window& w : windows) {
                if (w.app == App::Files && w.visible && mouse_in(w.x, w.y + 24, w.width, w.height - 24)) {
                    return true;
                }
            }
            file_dialog = FileDialog::None;
            file_status = "Select a file or folder";
        }
        for (int i = num_windows - 1; i >= 0; i--) {
            Window* w = &windows[i];
        
            if (!w->visible) continue;

            // Check collision with the ENTIRE WINDOW (so clicking the body brings it to front)
            if (mouse_x >= w->x && mouse_x <= w->x + w->width &&
                mouse_y >= w->y && mouse_y <= w->y + w->height) {
            
                w = &raise_window(i);
                if (mouse_x >= w->x + w->width - 23 &&
                    mouse_x < w->x + w->width - 6 && mouse_y >= w->y + 4 &&
                    mouse_y < w->y + 20) {
                    if (w->app == App::Notepad && notepad_dirty) {
                        notepad_status = "Save first or press Esc to discard changes";
                        ui_request_redraw();
                        return false;
                    }
                    w->visible = false;
                    w->minimized = false;
                    ui_request_redraw();
                    return false;
                }

                // Check if they specifically clicked the Title Bar to start dragging
                if (mouse_y >= w->y + 4 && mouse_y < w->y + 20) {
                    if (mouse_x >= w->x + w->width - 44 && mouse_x < w->x + w->width - 27) {
                        toggle_maximize(*w);
                        return false;
                    }
                    if (mouse_x >= w->x + w->width - 65 &&
                        mouse_x < w->x + w->width - 48) {
                        w->visible = false;
                        w->minimized = true;
                        ui_request_redraw();
                        return false;
                    }
                }
                if (!w->maximized && mouse_y <= w->y + 24) {
                    w->is_dragged = true;
                    w->drag_offset_x = mouse_x - w->x;
                    w->drag_offset_y = mouse_y - w->y;
                    is_any_window_dragged = true;
                }
            
                ui_request_redraw(); // Force redraw to show it popped to the front!
                if (w->app == App::Settings && mouse_x >= w->x + 14 &&
                    mouse_x < w->x + 176 && mouse_y >= w->y + 95 && mouse_y < w->y + 123) {
                    alternate_wallpaper = !alternate_wallpaper;
                    settings_status = !storage_available ? "Session only" :
                        desktop_state_save(desktop_state) ? "Wallpaper saved" : "Unable to save wallpaper";
                }
                if ((w->app == App::Notes || w->app == App::Notepad) &&
                    mouse_x >= w->x + w->width - 68 && mouse_x < w->x + w->width - 12 &&
                    mouse_y >= w->y + w->height - 23 && mouse_y < w->y + w->height - 5) {
                    if (w->app == App::Notes) save_notes();
                    else save_notepad();
                }
                return w->app == App::Files;
            }
        }
        int y = launcher_y;
        for (const Launcher& launcher : launchers) {
            if (mouse_x >= launcher_x && mouse_x < launcher_x + launcher_width &&
                mouse_y >= y && mouse_y < y + 62) {
                open_app(launcher.app);
                break;
            }
            y += launcher_pitch;
        }
    }
    return false;
}



void ui_render() {
    const bool explorer_clicked = ui_update();
    prev_mouse_left_pressed = mouse_left_pressed;
    update_keyboard();

    const uint32_t seconds = timer_get_ticks() / 100;
    if (seconds != uptime) {
        uptime = seconds;
        for (const Window& w : windows) {
            if (w.visible && w.app == App::Monitor) ui_request_redraw();
        }
    }
    if (!__atomic_exchange_n(&needs_redraw, false, __ATOMIC_RELAXED)) return;

    if (session != Session::Desktop) {
        draw_inactive_session();
        return;
    }

    draw_gradient_rect(0, 0, 1024, 768, alternate_wallpaper ? 0x321B31 : 0x11162A,
                       alternate_wallpaper ? 0x8B5035 : 0x004554);
    draw_launchers();

    const FAT32_DirectoryEntry* selected = nullptr;
    int top = num_windows - 1;
    while (top >= 0 && !windows[top].visible) --top;
    for (const Window& w : windows) {
        if (!w.visible) continue;
        draw_window(w, &w == &windows[top]);

        switch (w.app) {
        case App::Terminal:
            terminal_draw(w);
            break;
        case App::Notes:
            draw_editor(w, notes_text, notes_length, notes_cursor, notes_status, storage_available, 0xFFFBEA);
            break;
        case App::Settings:
            draw_settings(w);
            break;
        case App::Monitor:
            draw_monitor(w);
            break;
        case App::Notepad:
            draw_editor(w, notepad_text, notepad_length, notepad_cursor, notepad_status,
                        notepad_writable, 0xFFFFFF);
            break;
        case App::Files: {
            const uint32_t page = folder_pages[folder_depth];
            if (file_count < 0) {
                file_count = fat32_get_entries(folder_clusters[folder_depth], page * file_rows,
                                               files, file_rows + 1);
            }
            draw_rect(w.x + 2, w.y + 24, w.width - 4, w.height - 26, 0xFFFFFF);
            for (int i = 0; i < file_count && i < file_rows; ++i) {
                const FAT32_DirectoryEntry& file = files[i].entry;
                const int y = w.y + 30 + i * 24;
                const bool folder = file.attributes & 0x10;
                const bool binary = file.ext[0] == 'B' && file.ext[1] == 'I' && file.ext[2] == 'N';
                const uint32_t icon = folder ? 0xB88726 : binary ? 0x268464 : 0x356A9A;
                draw_rect(w.x + 12, y + 4, 14, 14, icon);
                if (folder) draw_rect(w.x + 12, y + 2, 7, 2, icon);
                const unsigned int columns = (w.width - 46) / 8;
                const char* label = files[i].label;
                unsigned int length = 0;
                while (length < columns && label[length]) ++length;
                const bool truncated = length == columns && label[length];
                for (unsigned int column = 0; column < length; ++column) {
                    const char glyph = truncated && column + 3 >= columns ? '.' : label[column];
                    draw_char(glyph, w.x + 36 + column * 8, y + 6, 0x202843, 0xFFFFFF, 1);
                }
                if (explorer_clicked && mouse_y >= y && mouse_y < y + 24) selected = &file;
            }

            const int toolbar_y = w.y + w.height - 43;
            const char* labels[] = {"Up", "Previous", "Next"};
            const bool enabled[] = {folder_depth > 0, page > 0, file_count > file_rows};
            for (int i = 0; i < 3; ++i) {
                const int x = w.x + 12 + i * 84;
                const uint32_t fill = enabled[i] ? 0x202843 : 0xDDE1E9;
                draw_rect(x, toolbar_y, 76, 19, fill);
                draw_string(labels[i], x + 6, toolbar_y + 6, enabled[i] ? 0xFFFFFF : 0x525B70, fill, 1);
                if (enabled[i] && explorer_clicked && mouse_x >= x && mouse_x < x + 76 &&
                    mouse_y >= toolbar_y && mouse_y < toolbar_y + 19) {
                    if (i == 0) --folder_depth;
                    if (i == 1) --folder_pages[folder_depth];
                    if (i == 2) ++folder_pages[folder_depth];
                    file_count = -1;
                    file_status = "Select a file or folder";
                    ui_request_redraw();
                }
            }
            if (storage_available) {
                const char* actions[] = {"New", "Delete"};
                for (int i = 0; i < 2; ++i) {
                    const int x = w.x + 258 + i * 49;
                    draw_rect(x, toolbar_y, 48, 19, 0x202843);
                    draw_string(actions[i], x, toolbar_y + 6, 0xFFFFFF, 0x202843, 1);
                    if (explorer_clicked && mouse_in(x, toolbar_y, 48, 19)) {
                        file_dialog = i == 0 ? FileDialog::Create : FileDialog::ChooseDelete;
                        new_name[0] = '\0';
                        new_name_length = 0;
                        file_status = i == 0 ? "Select a file or folder" : "Click the TXT file to delete";
                        ui_request_redraw();
                    }
                }
            }
            draw_string(file_count == 0 ? "No entries in this folder" : file_status,
                        w.x + 12, w.y + w.height - 16, 0x202843, 0xFFFFFF, 1);
            break;
        }
        }
    }

    draw_taskbar(top < 0 ? nullptr : &windows[top]);
    draw_file_dialog();
    mouse_draw();
    vesa_swap_buffers();

    if (selected && file_dialog == FileDialog::ChooseDelete) {
        if (!(selected->attributes & 0x1F) && selected->ext[0] == 'T' &&
            selected->ext[1] == 'X' && selected->ext[2] == 'T') {
            delete_target = *selected;
            file_dialog = FileDialog::ConfirmDelete;
        } else {
            report_file_edit(FAT32_Edit::Invalid, false);
        }
        ui_request_redraw();
        return;
    }

    if (selected && (selected->attributes & 0x10)) {
        if (folder_depth + 1 == sizeof(folder_clusters) / sizeof(folder_clusters[0])) {
            file_status = "Folder nesting limit reached";
        } else {
            ++folder_depth;
            folder_clusters[folder_depth] = fat32_entry_cluster(*selected);
            folder_pages[folder_depth] = 0;
            file_count = -1;
            file_status = "Select a file or folder";
        }
        ui_request_redraw();
        return;
    }
    if (selected) {
        if (notepad_dirty) {
            notepad_status = "Save first or press Esc to discard changes";
            open_app(App::Notepad);
            return;
        }
        const bool binary = selected->ext[0] == 'B' && selected->ext[1] == 'I' &&
                            selected->ext[2] == 'N';
        static uint8_t file_buffer[65536];
        const uint32_t capacity = binary ? sizeof(file_buffer) : sizeof(notepad_text) - 1;
        if ((binary && !selected->size) || !fat32_read_file(*selected, file_buffer, capacity)) {
            file_status = "Unable to open file";
        } else if (binary) {
            file_status = "Program opened";
            load_and_run(file_buffer, selected->size);
        } else {
            file_status = "Text file opened";
            file_buffer[selected->size] = 0;
            sys_open_notepad(reinterpret_cast<const char*>(file_buffer));
            notepad_writable = storage_available && !(selected->attributes & 0x1F) &&
                selected->ext[0] == 'T' && selected->ext[1] == 'X' && selected->ext[2] == 'T';
            if (notepad_writable) {
                notepad_file = *selected;
                notepad_folder = folder_clusters[folder_depth];
                notepad_status = "Edit text and save";
            }
        }
        ui_request_redraw();
    }
}
