#include "loader.h"
#include "ui.h"

#define USER_LOAD_ADDRESS 0x400000

void load_and_run(uint8_t* binary, uint32_t size) {
    uint8_t* dest = (uint8_t*)USER_LOAD_ADDRESS;
    for (uint32_t i = 0; i < size; i++) {
        dest[i] = binary[i];
    }

    // Call the program passing the Notepad callback
    typedef void (*program_t)(void (*print_fn)(const char*));
    program_t program = (program_t)USER_LOAD_ADDRESS;
    program(sys_open_notepad);
}
