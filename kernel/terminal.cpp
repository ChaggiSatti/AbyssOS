#include "terminal.h"
#include "initrd.h"
#include "memory.h"
#include "string.h"
#include "timer.h"
#include "ui.h"
#include "vesa.h"

namespace {
constexpr unsigned int columns = 76;
constexpr unsigned int history_rows = 64;
constexpr char prompt[] = "Abyss >> ";
char history[history_rows][columns + 1];
unsigned int output_row = 0;
unsigned int output_column = 0;
unsigned int history_size = 1;
char command[columns - sizeof(prompt) + 2];
unsigned int command_length = 0;

void put(char c) {
    if (c == '\r') return;
    if (c == '\n' || output_column == columns) {
        output_row = (output_row + 1) % history_rows;
        if (history_size < history_rows) ++history_size;
        output_column = 0;
        history[output_row][0] = '\0';
        if (c == '\n') return;
    }
    history[output_row][output_column++] = c >= ' ' && c <= '~' ? c : '?';
    history[output_row][output_column] = '\0';
}

void print(const char* text) {
    while (*text) put(*text++);
}

void execute() {
    if (strcmp(command, "clear")) {
        history_size = 1;
        output_column = 0;
        history[output_row][0] = '\0';
        return;
    }
    if (strcmp(command, "help")) {
        print("Commands: help, clear, hail, uptime, alloc, malloc, ls, cat <filename>\n");
        print("ls and cat read the boot ramdisk.\n");
    } else if (strcmp(command, "hail")) {
        print("THE OLDEST DARKNESS\n");
    } else if (strcmp(command, "uptime")) {
        char ticks[16];
        itoa(timer_get_ticks(), ticks);
        print(ticks);
        print(" ticks\n");
    } else if (strcmp(command, "alloc") || strcmp(command, "malloc")) {
        // Reuse the demonstration allocation because the kernel heap cannot free it.
        static char* sample = nullptr;
        if (!sample) {
            sample = static_cast<char*>(malloc(20));
            constexpr char message[] = "Corrode";
            for (unsigned int i = 0; i < sizeof(message); ++i) sample[i] = message[i];
        }
        print("The Abyss gave you some space and stated:\n");
        print(sample);
        put('\n');
    } else if (strcmp(command, "ls")) {
        for (unsigned int i = 0; const fs_node* file = initrd_file_at(i); ++i) {
            print(file->name);
            put('\n');
        }
    } else if (command_length >= 4 && command[0] == 'c' && command[1] == 'a' &&
               command[2] == 't' && command[3] == ' ') {
        fs_node* file = initrd_findfile(command + 4);
        if (!file) {
            print("File not found: ");
            print(command + 4);
            put('\n');
            return;
        }
        char chunk[128];
        for (uint32_t offset = 0; offset < file->length;) {
            const uint32_t read = vfs_read(file, offset, sizeof(chunk), chunk);
            if (!read) break;
            for (uint32_t i = 0; i < read; ++i) put(chunk[i]);
            offset += read;
        }
        if (output_column) put('\n');
    } else if (command_length) {
        print("Unknown command. Type help.\n");
    }
}
}

void terminal_key(uint8_t key) {
    if (key == '\n') {
        print(prompt);
        print(command);
        put('\n');
        execute();
        command_length = 0;
    } else if (key == '\b' && command_length) {
        --command_length;
    } else if (key >= ' ' && key <= '~' && command_length < sizeof(command) - 1) {
        command[command_length++] = key;
    }
    command[command_length] = '\0';
}

void terminal_draw(const Window& window) {
    constexpr uint32_t background = 0x101827;
    constexpr uint32_t foreground = 0xB9E9D7;
    const unsigned int rows = (window.height - 42) / 12;
    const unsigned int visible = history_size < rows ? history_size : rows;
    unsigned int row = (output_row + history_rows + 1 - visible) % history_rows;
    int y = window.y + 32;
    const int x = window.x + 12;
    draw_rect(window.x + 2, window.y + 24, window.width - 4, window.height - 26, background);
    while (row != output_row) {
        draw_string(history[row], x, y, foreground, background, 1);
        y += 12;
        row = (row + 1) % history_rows;
    }
    draw_string(prompt, x, y, foreground, background, 1);
    const int input_x = x + (sizeof(prompt) - 1) * 8;
    draw_string(command, input_x, y, foreground, background, 1);
    draw_rect(input_x + command_length * 8, y + 9, 6, 1, foreground);
}
