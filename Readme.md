# Abyss OS 1.0

Abyss is a 32-bit x86 hobby operating system with a monolithic kernel and a
graphical desktop. It boots through GRUB and runs in QEMU.

## Build and run

On Linux, put the `i686-elf` versions of `gcc`, `g++`, and `objcopy` on
your PATH. Install NASM, GNU Make, QEMU (`qemu-system-i386`), GRUB's PC
rescue-image tools (`grub-mkrescue` and `grub-pc-bin`), xorriso, dosfstools,
and mtools.

```sh
make demo
make run
```

The build generates `abyss.iso` and `desktop-disk.img` from the checkout.
`make` builds just the ISO. To use your own raw FAT32 disk image, run
`make run DISK=disk.img`.

## Desktop walkthrough

1. Open **Notes** and type. Enter starts a line, Backspace deletes, and long
   lines wrap. Use Left, Right, Home, End, and Delete to edit. Click **Save**
   or press **Ctrl+S** to keep the note across reboots.
2. Open **Files** and select `HELLO.TXT` to open it in Notepad. On the generated
   desktop disk, type to edit a writable text file, then click **Save** or
   press **Ctrl+S**. Press **Esc** to discard unsaved edits.
3. Select `HELLO.BIN` to run the bundled program and see its message in Notepad.
4. Open the **DOCS** folder. Click **Up** to return and use **Previous** and
   **Next** in folders with more than ten entries. On the generated desktop
   disk, click **New** and enter up to eight letters, digits, hyphens, or
   underscores. Abyss adds the `.TXT` extension. Choose **Create empty** or
   **Copy Notes**. To delete a writable short-name text file, click **Delete**,
   select the file, and confirm.
5. Open **Settings** to change the wallpaper and **Monitor** to see system
   uptime. Drag windows by their title bars. Use **+** to maximize or restore,
   **-** to minimize, and **X** to close. Click a launcher to restore a
   minimized window. **Alt+Tab** cycles visible windows, **Alt+M** minimizes,
   and **Alt+X** toggles maximization. The bottom taskbar also restores
   minimized windows.
6. Open **Power** on the taskbar to lock the screen, blank it with **Sleep**,
   restart, or shut down the QEMU guest. Click **Unlock** or press Enter to
   leave the lock screen. Click or press Enter to wake from Sleep.

7. Open **Terminal** to use the built-in command prompt. Type `help` for
   commands, `ls` to list boot ramdisk files, or `cat hello.txt` to read one.
   The terminal keeps its output when you close or minimize the window.

The generated desktop disk stores your saved note and wallpaper. The build and
`make clean` preserve the disk image. Keep a copy of that image to back up your
desktop state. With a custom disk that lacks the Abyss state area, Notes and
wallpaper changes last for the session. File Explorer shows FAT32 long names and uses
a question mark for characters the bundled font cannot display. Custom disks
without the Abyss state area support read-only browsing. Notes stores one
saved draft, and Notepad opens text files up to 2,047 bytes.
The flat-binary loader executes demo programs with kernel privileges. Use trusted disks and binaries.

Sleep is display blanking, and Lock is a password-free screen lock. Restart
and Shut Down ask for a second click if the note has unsaved changes.

## Verify the desktop

Run `make check` with Python 3 installed. The check builds a fresh test disk
and runs QEMU headlessly. It exercises editing, saving, window controls,
folder navigation, paging, program launch, restoring state after reboot,
the taskbar power actions, and creating, editing, and deleting text files.

## Architecture guide

The [phase-by-phase PDF](docs/Abyss_OS_Theory.pdf) covers the boot process,
interrupts, paging, graphics, input, storage, and desktop through Phase 37.
Its [LaTeX source](docs/Abyss_OS_Theory.tex) can be rebuilt with
`tectonic docs/Abyss_OS_Theory.tex`.
