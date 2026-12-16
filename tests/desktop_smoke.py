"""Exercise the Abyss desktop in QEMU using a fresh disposable disk."""

from pathlib import Path
import os
import subprocess
import sys
import tempfile
import time


class Screen:
    def __init__(self, path):
        magic, size, depth, self.data = path.read_bytes().split(b"\n", 3)
        assert magic == b"P6" and size == b"1024 768" and depth == b"255"

    def pixel(self, x, y):
        start = (y * 1024 + x) * 3
        return tuple(self.data[start:start + 3])

    def region(self, left, top, right, bottom):
        return tuple(
            self.data[(y * 1024 + left) * 3:(y * 1024 + right) * 3]
            for y in range(top, bottom)
        )


class Desktop:
    def __init__(self, iso, disk):
        self.screen_path = disk.with_suffix(".ppm")
        self.x, self.y = 512, 384
        self.process = subprocess.Popen(
            ["qemu-system-i386", "-drive", f"file={disk},format=raw",
             "-cdrom", str(iso), "-boot", "d", "-vga", "std",
             "-display", "none", "-monitor", "stdio"],
            stdin=subprocess.PIPE, stdout=subprocess.DEVNULL,
        )

    def __enter__(self):
        try:
            for _ in range(25):
                if self.screen().pixel(36, 33) == (255, 227, 152):
                    return self
                time.sleep(0.2)
            raise AssertionError("Abyss desktop did not appear")
        except BaseException:
            self.__exit__()
            raise

    def __exit__(self, *_):
        if self.process.poll() is None:
            try:
                self.command("quit")
                self.process.wait(timeout=3)
            except (BrokenPipeError, subprocess.TimeoutExpired):
                self.process.kill()
                self.process.wait()
        self.process.stdin.close()

    def command(self, line):
        self.process.stdin.write((line + "\n").encode())
        self.process.stdin.flush()
        time.sleep(0.14)

    def screen(self):
        self.screen_path.unlink(missing_ok=True)
        self.command(f"screendump {self.screen_path}")
        for _ in range(10):
            if self.screen_path.exists() and self.screen_path.stat().st_size >= 1024 * 768 * 3 + 16:
                return Screen(self.screen_path)
            time.sleep(0.05)
        # Firmware can use a smaller framebuffer before GRUB switches mode.
        return BlankScreen()

    def move(self, x, y):
        while (self.x, self.y) != (x, y):
            dx = max(-100, min(100, x - self.x))
            dy = max(-100, min(100, y - self.y))
            self.command(f"mouse_move {dx} {dy}")
            self.x += dx
            self.y += dy

    def click(self, x, y):
        self.move(x, y)
        self.command("mouse_button 1")
        self.command("mouse_button 0")

    def keys(self, *keys):
        for key in keys:
            self.command(f"sendkey {key}")


class BlankScreen:
    def pixel(self, _x, _y):
        return (0, 0, 0)


def exercise(iso, disk):
    paper = (312, 207, 390, 232)
    file_rows = (158, 130, 320, 368)
    with Desktop(iso, disk) as ui:
        initial = ui.screen()
        ui.click(44, 334)
        terminal = ui.screen()
        assert terminal.pixel(150, 150) == (16, 24, 39)
        ui.keys("l", "s", "ret")
        listing = ui.screen()
        assert listing.region(157, 164, 221, 172) != terminal.region(157, 164, 221, 172)
        ui.keys("c", "a", "t", "spc", "h", "e", "l", "l", "o", "dot", "t", "x", "t", "ret")
        assert ui.screen().region(450, 200, 590, 208) != listing.region(450, 200, 590, 208)
        ui.keys("c", "l", "e", "a", "r", "ret")
        assert ui.screen().region(157, 152, 780, 300) == terminal.region(157, 152, 780, 300)
        ui.click(790, 131)
        ui.click(44, 48)
        empty = ui.screen()
        ui.keys("a", "c", "left", "b")
        inserted = ui.screen()
        # Move to the end, remove that character and retype it. Keep the
        # final caret at the end for an exact comparison after reboot.
        ui.keys("end", "backspace", "c")
        typed = ui.screen()
        assert typed.region(312, 207, 336, 215) == inserted.region(312, 207, 336, 215)
        assert typed.region(*paper) != empty.region(*paper)
        ui.keys("home", "delete", "a", "end", "ctrl-s")
        assert ui.screen().region(312, 506, 620, 523) != typed.region(312, 506, 620, 523)

        ui.keys("alt-x")
        assert ui.screen().pixel(120, 40) == (255, 251, 234)
        ui.keys("alt-x", "alt-m")
        assert ui.screen().pixel(310, 205) != (255, 251, 234)
        ui.click(70, 749)
        assert ui.screen().region(*paper) == typed.region(*paper)
        ui.click(704, 186)

        ui.click(44, 116)
        root = ui.screen()
        ui.click(340, 386)
        assert ui.screen().region(*file_rows) != root.region(*file_rows)
        ui.click(265, 386)
        assert ui.screen().region(*file_rows) == root.region(*file_rows)
        ui.click(180, 236)
        listing = ui.screen()
        assert any(channel != 255 for row in listing.region(285, 160, 385, 168) for channel in row)
        ui.click(180, 166)
        assert ui.screen().pixel(765, 275) == (255, 255, 255)
        ui.click(770, 216)
        ui.click(179, 386)
        assert ui.screen().region(*file_rows) == root.region(*file_rows)
        ui.click(180, 211)
        assert ui.screen().pixel(765, 275) == (255, 255, 255)
        ui.click(770, 216)

        ui.click(44, 192)
        ui.click(187, 230)
        wallpaper = ui.screen().pixel(1000, 680)
        assert wallpaper != initial.pixel(1000, 680)
        ui.click(44, 260)
        monitor = ui.screen()
        time.sleep(1.2)
        assert ui.screen().region(554, 268, 690, 296) != monitor.region(554, 268, 690, 296)
        ui.keys("alt-tab")
        assert ui.screen().pixel(480, 250) == (255, 255, 255)
        ui.click(44, 260)
        ui.move(585, 220)
        ui.command("mouse_button 1")
        ui.move(644, 260)
        ui.command("mouse_button 0")
        assert ui.screen().pixel(605, 306) == (204, 204, 204)

        ui.click(44, 116)
        ui.click(180, 236)
        ui.click(424, 386)
        ui.keys("s", "a", "m", "p", "l", "e")
        ui.click(520, 419)
        ui.click(424, 386)
        ui.keys("s", "a", "m", "p", "l", "e", "ret")
        ui.click(424, 386)
        ui.keys("e", "m", "p", "t", "y", "ret")
        ui.click(180, 189)
        ui.keys("end", "d", "ctrl-s")
        edited_file = ui.screen().region(357, 237, 397, 245)
        ui.click(770, 216)

    assert subprocess.check_output(["mtype", "-i", str(disk), "::/DOCS/EMPTY.TXT"]) == b""
    assert subprocess.check_output(["mtype", "-i", str(disk), "::/DOCS/SAMPLE.TXT"]) == b"abcd"

    with Desktop(iso, disk) as ui:
        assert ui.screen().pixel(1000, 680) == wallpaper
        ui.click(44, 48)
        assert ui.screen().region(*paper) == typed.region(*paper)


        ui.click(955, 749)
        ui.click(925, 637)
        assert ui.screen().pixel(360, 315) == (32, 40, 67)
        ui.keys("z")
        assert ui.screen().pixel(360, 315) == (32, 40, 67)
        ui.click(510, 420)
        assert ui.screen().region(*paper) == typed.region(*paper)

        ui.click(955, 749)
        ui.click(925, 662)
        assert ui.screen().pixel(1000, 680) == (0, 0, 0)
        ui.keys("ret")
        assert ui.screen().region(*paper) == typed.region(*paper)

        ui.keys("z")
        ui.click(955, 749)
        ui.click(925, 685)
        # Unsaved edits require pressing the same destructive action twice.
        assert ui.screen().pixel(775, 577) == (36, 46, 72)
        ui.click(925, 685)
        time.sleep(3)
        assert ui.screen().pixel(36, 33) == (255, 227, 152)
        assert ui.screen().region(*paper) != typed.region(*paper)
        ui.x, ui.y = 512, 384
        ui.click(44, 48)
        assert ui.screen().region(*paper) == typed.region(*paper)

        ui.click(44, 116)
        ui.click(180, 236)
        ui.click(180, 189)
        assert ui.screen().region(357, 237, 397, 245) == edited_file
        ui.click(770, 216)
        ui.click(180, 215)
        ui.keys("x")
        ui.click(742, 502)
        ui.click(770, 216)
        ui.click(476, 386)
        ui.click(180, 189)
        ui.click(662, 419)
        ui.click(476, 386)
        ui.click(180, 189)
        ui.click(380, 419)

        ui.click(955, 749)
        ui.move(925, 707)
        ui.command("mouse_button 1")
        assert ui.process.wait(timeout=5) == 0

    directory = subprocess.check_output(["mdir", "-i", str(disk), "::/DOCS"])
    assert b"SAMPLE" not in directory
    assert b"HELP" in directory and b"EMPTY" in directory
    assert subprocess.check_output(["mtype", "-i", str(disk), "::/DOCS/EMPTY.TXT"]) == b"x"


def main():
    root = Path(__file__).resolve().parents[1]
    with tempfile.TemporaryDirectory(prefix="abyss-smoke-") as directory:
        disk = Path(directory) / "desktop.img"
        # This independent Make invocation needs no inherited jobserver.
        env = os.environ.copy()
        env.pop("MAKEFLAGS", None)
        subprocess.run(
            [sys.argv[1], "-C", str(root), f"DEMO_IMAGE={disk}", str(disk)],
            env=env,
            check=True,
        )
        subprocess.run(
            ["mcopy", "-i", str(disk), str(root / "HELLO.TXT"),
             "::/DOCS/A very long test filename.txt"],
            check=True,
        )
        for i in range(12):
            subprocess.run(
                ["mcopy", "-o", "-i", str(disk), str(root / "HELLO.TXT"), f"::/TEST{i:02d}.TXT"],
                check=True,
            )
        exercise(root / "abyss.iso", disk)
    print("Abyss desktop smoke test passed.")


if __name__ == "__main__":
    main()
