#include "vga.h"
#include "gdt.h"
#include "idt.h"
#include "pic.h"
#include "paging.h"
#include "tss.h"
#include "memory.h"
#include "timer.h"
#include "task.h"
#include "multiboot.h"
#include "vfs.h"
#include "initrd.h"
#include "vesa.h"
#include "mouse.h"
#include "ui.h"
#include "ata.h"
#include "fat32.h"

extern "C" void jump_usermode();
extern "C" void test_user_function(){
    const char* str = "Hello from User Mode via System Call!\n";
    asm volatile(
        "mov %0, %%eax;"
        "mov %1, %%ebx;"
        "int $0x80;"
        : : "r"(1), "r"(str) : "eax", "ebx"
    );
    
    while(1){}
}
const char* message = "The Abyss is staring at you, mortal!!\n";
extern "C" void perform_task_switch();
void task_a(){
    while(1){
        vga_print("A ");
    }
}
void task_b(){
    while(1){
        vga_print("B ");
    }
}
extern "C" void kernel_main(multiboot_info* mbd){
    gdt_init();
    uint32_t esp;
    asm volatile("mov %%esp, %0" : "=r"(esp));
    tss_init(esp);
    idt_init();
    pic_remap(32, 40);
    init_paging();
    memory_init();
    timer_init(100);
    init_tasking();
    vesa_init((uint32_t)mbd->framebuffer_addr, mbd->framebuffer_width, mbd->framebuffer_height, mbd->framebuffer_pitch);
    // Poll the controller replies before enabling the input IRQ handlers.
    asm volatile ("cli" ::: "memory");
    mouse_init();
    asm volatile ("sti" ::: "memory");
    ata_init();
    vga_clear();
    fat32_init();
    if (mbd->mods_count > 0) {
        const auto* modules = reinterpret_cast<const multiboot_mod_list*>(mbd->mods_addr);
        initrd_init(modules[0].mod_start);
    }
    ui_start();
    while (1) {
        ui_render();
        asm volatile ("hlt");
    }
}
