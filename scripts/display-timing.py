#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Finds out which of two display timings looks better on your screen, and keeps it.

  python3 display-timing.py             compare both timings, then choose
  python3 display-timing.py png FILE    write the test picture to a PNG file instead
  python3 display-timing.py check       find the display and the saved timing, nothing changes

For the NavBridge boards with the 400 x 240 BMW display. Which timing is sharper depends on the
screen, so look at it in the car. A test picture shows both in turn, 10 seconds each, as TIMING A
and TIMING B. Which is which changes from run to run and is told at the end, so that you judge
the picture only. Your choice is saved in config.txt (the previous file is kept as a backup) and
applies after a restart. Run it again at any time to choose the other one.

NavBridge's display program is stopped while the picture shows, and started again after.
"""
import ctypes, fcntl, glob, mmap, os, random, re, select, shutil, signal, socket, struct, subprocess, sys, time, zlib

W, H = 400, 240
CLOCKS = (7985, 8000)  # pixel clocks in kHz, as the display driver counts them
CONFIG = "/boot/firmware/config.txt"
EVERY = 10  # seconds
UI = "navbridge-ui.service"

# --- The picture ------------------------------------------------------------

FONT = {  # 5 x 7, one number per line
    "A": "0E11111F111111", "B": "1E11111E11111E", "C": "0E11101010110E", "D": "1E11111111111E", "E": "1F10101E10101F",
    "F": "1F10101E101010", "G": "0E11101711110F", "H": "1111111F111111", "I": "0E04040404040E", "J": "0702020202120C",
    "K": "11121418141211", "L": "1010101010101F", "M": "111B1515111111", "N": "11191513111111", "O": "0E11111111110E",
    "P": "1E11111E101010", "Q": "0E11111115120D", "R": "1E11111E141211", "S": "0F10100E01011E", "T": "1F040404040404",
    "U": "1111111111110E", "V": "11111111110A04", "W": "11111115151B11", "X": "11110A040A1111", "Y": "11110A04040404",
    "Z": "1F01020408101F", "0": "0E11131519110E", "1": "040C040404040E", "2": "0E11010204081F", "3": "1F02040201110E",
    "4": "02060A121F0202", "5": "1F101E0101110E", "6": "0608101E11110E", "7": "1F010204080808", "8": "0E11110E11110E",
    "9": "0E11110F01020C", "-": "0000001F000000", ".": "00000000000C0C", "%": "18190204081303", " ": "00000000000000",
}


class Picture:
    def __init__(self):
        self.rows = [[(0, 0, 0)] * W for _ in range(H)]

    def box(self, x, y, w, h, color):
        for row in self.rows[y:y + h]:
            row[x:x + w] = [color] * w

    def text(self, x, y, words, color, size=1):
        for letter in words.upper():
            for j, line in enumerate(bytes.fromhex(FONT.get(letter, FONT["-"]))):
                for i in range(5):
                    if line >> (4 - i) & 1:
                        self.box(x + i * size, y + j * size, size, size, color)
            x += 6 * size


def draw(name, timing):
    white, black, half = (255,) * 3, (0,) * 3, (128,) * 3
    p = Picture()
    p.box(0, 0, W, H, white)            # the outermost pixels: all four sides must be visible
    p.box(1, 1, W - 2, H - 2, black)
    # Eight color bars, at full level
    for i, c in enumerate("111 110 011 010 101 100 001 000".split()):
        p.box(8 + i * 48, 8, 48, 40, tuple(255 * int(v) for v in c))
    # Steps from 0 to 100 %, in grey, red, green and blue
    for row, (y, h, on) in enumerate(((52, 32, (1, 1, 1)), (86, 16, (1, 0, 0)), (104, 16, (0, 1, 0)), (122, 16, (0, 0, 1)))):
        for i in range(11):
            level = round(255 * i / 10)
            x = 8 + i * 384 // 11
            p.box(x, y, 8 + (i + 1) * 384 // 11 - x, h, tuple(level * v for v in on))
    # A plain white and a plain grey area, to compare the tint
    p.box(8, 144, 88, 88, white)
    p.box(100, 144, 60, 88, half)
    # Fine detail: columns, lines and squares of 1 pixel, columns of 2 pixels
    for n, inside in enumerate((lambda i, j: i % 2, lambda i, j: j % 2, lambda i, j: (i + j) % 2, lambda i, j: i // 2 % 2)):
        x, y = 164 + n % 2 * 42, 144 + n // 2 * 46
        for j in range(42):
            for i in range(38):
                p.rows[y + j][x + i] = white if inside(i, j) else black
    # Text and single lines, black on white and white on black: ghosts show beside them
    for y, back, ink, words in ((144, white, black, name[:11]), (190, black, white, "TIMING " + timing)):
        p.box(248, y, 144, 42, back)
        p.text(254, y + 5, words, ink, 2)
        p.text(254, y + 24, "NAVBRIDGE 0123", ink)
        for i, wide in enumerate((1, 2, 3)):
            p.box(348 + i * 12, y + 22, wide, 16, ink)
        p.box(254, y + 35, 84, 1, ink)
    return p


def png(p, path):
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    lines = b"".join(b"\0" + bytes(v for c in row for v in c) for row in p.rows)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", W, H, 8, 2, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(lines, 9)) + chunk(b"IEND", b""))


# --- The display, through the kernel's DRM (linux/drm_mode.h) ----------------

class Display:
    def __init__(self):
        for path in sorted(glob.glob("/dev/dri/card*")):
            self.fd = os.open(path, os.O_RDWR | os.O_CLOEXEC)
            if self.find():
                self.path = path
                return
            os.close(self.fd)
        raise SystemExit("no connected %d x %d DPI display on this board" % (W, H))

    def call(self, number, layout, *values):
        data = bytearray(struct.pack(layout, *values))
        fcntl.ioctl(self.fd, 0xC0000000 | len(data) << 16 | 0x6400 | number, data)
        return struct.unpack(layout, data)

    def find(self):
        layout = "=4Q8I"
        try:
            found = self.call(0xA0, layout, *[0] * 12)  # GETRESOURCES
        except OSError:
            return False  # a card without a display output
        lists = [(ctypes.c_uint32 * max(n, 1))() for n in found[4:8]]
        self.call(0xA0, layout, *[ctypes.addressof(a) for a in lists], *found[4:8], 0, 0, 0, 0)
        crtcs, connectors = list(lists[1]), list(lists[2])
        for connector in connectors[:found[6]]:
            layout = "=4Q12I"
            first = self.call(0xA7, layout, 0, 0, 0, 0, 0, 0, 0, 0, connector, 0, 0, 0, 0, 0, 0, 0)  # GETCONNECTOR
            modes, props, encoders = first[4:7]
            if first[9] != 17 or not modes:  # 17: DPI
                continue
            mode = ctypes.create_string_buffer(68 * modes)
            arrays = [(ctypes.c_uint32 * max(encoders, 1))(), mode, (ctypes.c_uint32 * max(props, 1))(), (ctypes.c_uint64 * max(props, 1))()]
            again = self.call(0xA7, layout, *[ctypes.addressof(a) for a in arrays], modes, props, encoders, 0, connector, 0, 0, 0, 0, 0, 0, 0)
            if again[11] != 1:  # connected
                continue
            for i in range(modes):
                one = mode.raw[68 * i:68 * (i + 1)]
                width, height = struct.unpack_from("=H", one, 4)[0], struct.unpack_from("=H", one, 14)[0]
                if (width, height) == (W, H):
                    encoder = self.call(0xA6, "=5I", again[7] or arrays[0][0], 0, 0, 0, 0)  # GETENCODER
                    self.crtc = encoder[2] or next(c for k, c in enumerate(crtcs) if encoder[3] >> k & 1)
                    self.pipe = crtcs.index(self.crtc)
                    self.connector, self.mode = connector, one
                    self.clock = struct.unpack_from("=I", one)[0]
                    return True
        return False

    def load(self, p):
        """The picture in the display's memory, 8 bits per color. It does not show yet."""
        _, _, _, _, handle, pitch, size = self.call(0xB2, "=6IQ", H, W, 32, 0, 0, 0, 0)  # CREATE_DUMB
        buffer = self.call(0xAE, "=7I", 0, W, H, pitch, 32, 24, handle)[0]  # ADDFB
        offset = self.call(0xB3, "=2IQ", handle, 0, 0)[2]  # MAP_DUMB
        with mmap.mmap(self.fd, size, offset=offset) as memory:
            for y, row in enumerate(p.rows):
                memory[y * pitch:y * pitch + 4 * W] = b"".join(bytes((b, g, r, 0)) for r, g, b in row)
        return buffer

    def take(self):
        fcntl.ioctl(self.fd, 0x641E)  # SET_MASTER

    def show(self, buffer, clock):
        """Shows a loaded picture, with the board's own timings at another pixel clock."""
        one = ctypes.c_uint32(self.connector)
        mode = struct.pack("=I", clock) + self.mode[4:]
        self.call(0xA2, "=Q7I68s", ctypes.addressof(one), 1, self.crtc, buffer, 0, 0, 0, 1, mode)  # SETCRTC

    def frame(self):
        """The next frame's number, and when it starts, as the display hardware counts them."""
        _, number, seconds, micros = self.call(0x3A, "=IIqq", 1 | self.pipe << 1, 1, 0, 0)  # WAIT_VBLANK
        return number, seconds + micros / 1e6


def systemctl(*words):
    return subprocess.run(["systemctl", *words]).returncode


def saved(text):
    """The place of the display's clock in config.txt, as a match. The number is group 2."""
    found, display = [], False
    for line in re.finditer(r"[^\r\n]+", text):
        words = line.group().partition("#")[0].strip()
        if words.startswith("dtoverlay="):
            display = words[10:].split(",")[0] == "vc4-kms-dpi-generic"
        if display and words.startswith(("dtoverlay=", "dtparam=")):
            clock = re.compile(r"([=,]clock-frequency=)(\d+)(?=[,\s]|$)").search(text, line.start(), line.end())
            if clock:
                found.append(clock)
    if len(found) != 1:
        raise ValueError("%d display clocks in %s, 1 expected" % (len(found), CONFIG))
    return found[0]


def read_config():
    with open(CONFIG, encoding="latin-1", newline="") as f:  # latin-1: every byte stays as it is
        return f.read()


def keep(clock, running):
    """Saves the chosen clock for the next starts."""
    megahertz = "%.3f MHz" % (clock / 1000)
    try:
        text = read_config()
        place = saved(text)
        if int(place.group(2)) // 1000 != clock:
            backup = CONFIG + time.strftime(".%Y%m%d_%H%M%S.bak")
            shutil.copyfile(CONFIG, backup)
            with open(CONFIG + ".new", "w", encoding="latin-1", newline="") as f:
                f.write(text[:place.start(2)] + str(clock * 1000) + text[place.end(2):])
                f.flush()
                os.fsync(f.fileno())
            os.replace(CONFIG + ".new", CONFIG)  # in one step: never half a file
            os.sync()
            print("%s is saved in %s. Backup: %s" % (megahertz, CONFIG, backup))
        elif clock == running:
            print("Your board already uses %s. Nothing to change." % megahertz)
            return
        else:
            print("%s is already saved, but not in use yet." % megahertz)
    except (OSError, ValueError) as error:
        print("The timing was NOT saved: %s." % error)
        print("To set it yourself, use clock-frequency=%d below dtoverlay=vc4-kms-dpi-generic." % (clock * 1000))
        return
    print("It applies after a restart. Restart the board now? Type y and Enter; only Enter: later. ", end="", flush=True)
    if sys.stdin.readline().strip().lower() in ("y", "yes"):
        systemctl("reboot")


def alternate(display, name):
    """Both timings in turn until an answer. Returns the chosen clock, or None."""
    clocks = random.sample(sorted(CLOCKS), 2)
    turns = [(letter, clock, display.load(draw(name, letter))) for letter, clock in zip("AB", clocks)]
    rates = {clock: [] for clock in clocks}
    answers = {"A": clocks[0], "B": clocks[1], "": None}
    answer = None
    display.take()
    print("The display now changes between TIMING A and TIMING B every %d seconds." % EVERY)
    print("Compare the small text and the thin lines. Keep your head at the same height: it changes the picture too.")
    print("Which is better? Type A or B, then Enter. Only Enter: change nothing.", flush=True)
    try:
        for turn in range(10 ** 9):
            letter, clock, buffer = turns[turn % 2]
            display.show(buffer, clock)
            end = time.monotonic() + EVERY
            time.sleep(0.5)  # until the frames come regularly
            first = last = display.frame()
            while answer not in answers and time.monotonic() < end:  # every frame: the kernel stops counting when nobody looks
                if select.select([sys.stdin], [], [], 0)[0]:
                    answer = os.read(sys.stdin.fileno(), 1000).decode(errors="replace").strip().upper()
                    if answer not in answers:
                        print("Please type A or B, then Enter. Only Enter: change nothing.", flush=True)
                last = display.frame()
            if last[0] - first[0] > 60:
                rates[clock].append((last[0] - first[0]) / (last[1] - first[1]))
            if answer in answers:
                break
    except KeyboardInterrupt:
        print()
    finally:
        for letter, clock, _ in turns:
            seen = rates[clock]
            print("  TIMING %s was %.3f MHz%s%s" % (letter, clock / 1000,
                  ", %.2f frames per second" % (sum(seen) / len(seen)) if seen else "",
                  ", in use until now" if clock == display.clock else ""))
        display.show(next(b for _, c, b in turns if c == min(CLOCKS, key=lambda c: abs(c - display.clock))), display.clock)
    return answers.get(answer)


def show(name):
    if os.geteuid():
        os.execvp("sudo", ["sudo", "--", sys.executable, os.path.abspath(__file__), *sys.argv[1:]])
    for s in (signal.SIGHUP, signal.SIGTERM):  # a lost SSH connection also brings NavBridge back
        signal.signal(s, lambda *_: sys.exit(1))
    display = Display()
    running = systemctl("is-active", "--quiet", UI) == 0
    try:
        if running:
            systemctl("stop", UI)
        chosen = alternate(display, name)
    finally:
        if running:
            systemctl("start", UI)
            print("NavBridge's display program is running again.")
    if chosen:
        keep(chosen, display.clock)
    else:
        print("Nothing was changed.")


if __name__ == "__main__":
    name = socket.gethostname()
    words = sys.argv[1:]
    if not words:
        show(name)
    elif words[0] == "png" and len(words) == 2:
        png(draw("NAVBRIDGE", "A"), words[1])
    elif words == ["check"]:
        display = Display()
        display.load(draw(name, "A"))
        print("%s: %d x %d on %s, pixel clock %d kHz, picture loaded in 24-bit color, not shown" % (name, W, H, display.path, display.clock))
        print("%s: clock-frequency=%s" % (CONFIG, saved(read_config()).group(2)))
    else:
        raise SystemExit(__doc__)
