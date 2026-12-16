CC = i686-elf-g++
ASM = nasm
LD = i686-elf-ld

CFLAGS = -ffreestanding -O2 -Wall -Wextra -fno-exceptions -fno-rtti -MMD -MP
LDFLAGS = -T linker.ld -ffreestanding -O2 -nostdlib

PROGRAM_CC = i686-elf-gcc
OBJCOPY = i686-elf-objcopy
DEMO_IMAGE = desktop-disk.img
DISK = $(DEMO_IMAGE)
DEMO_FILES = HELLO.TXT SECRET.TXT NAN.TXT programs/HELLO.BIN

.DELETE_ON_ERROR:
.PHONY: all run clean demo check
all: abyss.iso
demo: abyss.iso $(DEMO_IMAGE)

check: abyss.iso programs/HELLO.BIN
	+python3 tests/desktop_smoke.py "$(MAKE)"

boot/boot.o: boot/boot.asm
	$(ASM) -f elf32 boot/boot.asm -o boot/boot.o

boot/gdt_flush.o: boot/gdt_flush.asm
	$(ASM) -f elf32 boot/gdt_flush.asm -o boot/gdt_flush.o

boot/idt_flush.o: boot/idt_flush.asm
	$(ASM) -f elf32 boot/idt_flush.asm -o boot/idt_flush.o

boot/interrupts.o: boot/interrupts.asm
	$(ASM) -f elf32 boot/interrupts.asm -o boot/interrupts.o

boot/paging.o: boot/paging.asm
	$(ASM) -f elf32 boot/paging.asm -o boot/paging.o

boot/usermode.o: boot/usermode.asm
	$(ASM) -f elf32 boot/usermode.asm -o boot/usermode.o

boot/task.o: boot/task.asm
	$(ASM) -f elf32 boot/task.asm -o boot/task.o

kernel/kernel.o: kernel/kernel.cpp
	$(CC) $(CFLAGS) -c kernel/kernel.cpp -o kernel/kernel.o

kernel/gdt.o: kernel/gdt.cpp
	$(CC) $(CFLAGS) -c kernel/gdt.cpp -o kernel/gdt.o

kernel/idt.o: kernel/idt.cpp
	$(CC) $(CFLAGS) -c kernel/idt.cpp -o kernel/idt.o

kernel/vga.o: kernel/vga.cpp
	$(CC) $(CFLAGS) -c kernel/vga.cpp -o kernel/vga.o

kernel/terminal.o: kernel/terminal.cpp
	$(CC) $(CFLAGS) -c $< -o $@

kernel/isr.o: kernel/isr.cpp
	$(CC) $(CFLAGS) -c kernel/isr.cpp -o kernel/isr.o

kernel/pic.o: kernel/pic.cpp
	$(CC) $(CFLAGS) -c kernel/pic.cpp -o kernel/pic.o

kernel/paging.o: kernel/paging.cpp	
	$(CC) $(CFLAGS) -c kernel/paging.cpp -o kernel/paging.o

kernel/string.o: kernel/string.cpp
	$(CC) $(CFLAGS) -c kernel/string.cpp -o kernel/string.o

kernel/tss.o: kernel/tss.cpp
	$(CC) $(CFLAGS) -c kernel/tss.cpp -o kernel/tss.o

kernel/memory.o: kernel/memory.cpp
	$(CC) $(CFLAGS) -c kernel/memory.cpp -o kernel/memory.o

kernel/timer.o: kernel/timer.cpp
	$(CC) $(CFLAGS) -c kernel/timer.cpp -o kernel/timer.o 

kernel/task.o: kernel/task.cpp
	$(CC) $(CFLAGS) -c kernel/task.cpp -o kernel/task.o

kernel/vfs.o: kernel/vfs.cpp
	$(CC) $(CFLAGS) -c kernel/vfs.cpp -o kernel/vfs.o 

kernel/initrd.o: kernel/initrd.cpp
	$(CC) $(CFLAGS) -c kernel/initrd.cpp -o kernel/initrd.o 

kernel/vesa.o: kernel/vesa.cpp
	$(CC) $(CFLAGS) -c kernel/vesa.cpp -o kernel/vesa.o

kernel/mouse.o: kernel/mouse.cpp
	$(CC) $(CFLAGS) -c kernel/mouse.cpp -o kernel/mouse.o 

kernel/ui.o: kernel/ui.cpp
	$(CC) $(CFLAGS) -c kernel/ui.cpp -o kernel/ui.o

kernel/ata.o: kernel/ata.cpp
	$(CC) $(CFLAGS) -c kernel/ata.cpp -o kernel/ata.o

kernel/fat32.o: kernel/fat32.cpp
	$(CC) $(CFLAGS) -c kernel/fat32.cpp -o kernel/fat32.o 

kernel/loader.o: kernel/loader.cpp
	$(CC) $(CFLAGS) -c kernel/loader.cpp -o kernel/loader.o

kernel/desktop_state.o: kernel/desktop_state.cpp
	$(CC) $(CFLAGS) -c $< -o $@

abyss.bin: boot/boot.o kernel/kernel.o boot/gdt_flush.o boot/idt_flush.o boot/interrupts.o boot/paging.o kernel/gdt.o kernel/idt.o kernel/vga.o kernel/isr.o kernel/terminal.o kernel/pic.o kernel/paging.o kernel/string.o boot/usermode.o kernel/tss.o kernel/memory.o kernel/timer.o kernel/task.o boot/task.o kernel/vfs.o kernel/initrd.o kernel/vesa.o kernel/mouse.o kernel/ui.o kernel/ata.o kernel/fat32.o kernel/loader.o kernel/desktop_state.o linker.ld
	$(CC) $(LDFLAGS) -o abyss.bin boot/boot.o kernel/kernel.o boot/gdt_flush.o boot/idt_flush.o boot/interrupts.o boot/paging.o kernel/gdt.o kernel/idt.o kernel/vga.o kernel/isr.o kernel/terminal.o kernel/pic.o kernel/paging.o kernel/string.o boot/usermode.o kernel/tss.o kernel/memory.o kernel/timer.o kernel/task.o boot/task.o kernel/vfs.o kernel/initrd.o kernel/vesa.o kernel/mouse.o kernel/ui.o kernel/ata.o kernel/fat32.o kernel/loader.o kernel/desktop_state.o

abyss.iso: abyss.bin iso/boot/grub/grub.cfg $(wildcard initrd/*)
	cp abyss.bin iso/boot/abyss.bin
	cd initrd && tar --format=ustar -cvf ../iso/boot/initrd.tar *
	grub-mkrescue -o abyss.iso iso

programs/hello.elf: programs/hello.c
	$(PROGRAM_CC) -ffreestanding -Os -fno-pie -nostdlib \
		-Wl,-Ttext=0x400000,-e,main -o $@ $<

programs/HELLO.BIN: programs/hello.elf
	$(OBJCOPY) -O binary $< $@

$(DEMO_IMAGE): | $(DEMO_FILES) initrd/help.txt
	truncate -s 64M $@.tmp
	mkfs.fat -F 32 $@.tmp
	mcopy -i $@.tmp $(DEMO_FILES) ::
	mmd -i $@.tmp ::/DOCS
	mcopy -i $@.tmp initrd/help.txt ::/DOCS/HELP.TXT
	truncate -s +5632 $@.tmp
	printf 'ABYSS-DESKTOP-1' | dd of=$@.tmp bs=512 seek=131072 conv=notrunc status=none
	mv $@.tmp $@

run: abyss.iso $(DISK)
	qemu-system-i386 -drive file=$(DISK),format=raw -cdrom abyss.iso -boot d -vga std

clean:
	rm -f boot/boot.o kernel/kernel.o abyss.bin abyss.iso iso/boot/abyss.bin boot/gdt_flush.o boot/idt_flush.o boot/interrupts.o boot/paging.o kernel/gdt.o kernel/idt.o kernel/vga.o kernel/isr.o kernel/terminal.o kernel/pic.o kernel/paging.o kernel/string.o boot/usermode.o kernel/tss.o kernel/memory.o kernel/timer.o kernel/task.o boot/task.o kernel/vfs.o kernel/initrd.o kernel/vesa.o kernel/mouse.o kernel/ui.o kernel/ata.o kernel/fat32.o kernel/loader.o kernel/desktop_state.o
	rm -f kernel/*.d programs/hello.elf programs/HELLO.BIN desktop-disk.img.tmp

-include $(wildcard kernel/*.d)
