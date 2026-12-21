"""Machine-version guard: fixed workloads must keep their recorded hashes.

    python testbench/test_machine_version.py <x16emu> <rom.bin> [--update] [--port N]

A save state names its layout version, the machine version that wrote it and
that build's toolchain (src/savestate.c). A build refuses another layout, and
loads another machine version but reports that the machine will not run on as
it did. Both are only true while the versions are bumped when they should be,
and this is what checks it: each workload starts from power-on, paused before
the first instruction, runs a fixed program for a fixed number of frames, and
its state's chunk list and the state hash at each checkpoint are compared with
testbench/machine_golden.json.

  * Same layout version, the chunks differ: the state layout changed. Bump
    SAVESTATE_LAYOUT_VERSION (or version the chunk), and regenerate.
  * Same machine version, a hash differs: the machine changed. Bump
    SAVESTATE_MACHINE_VERSION, and regenerate.
  * A version differs from the goldens': regenerate (--update) and commit.

It also checks what a state's build ID decides, by loading one state under
edited IDs: another layout or an unknown ID is refused; another machine version
or toolchain loads, is reported, and is the same machine.

Every workload runs twice, so a workload that is not deterministic says so
instead of looking like a machine change, and each checks that its program
really drove the chips it is meant to (counters it leaves in RAM).

The hash skips the build ID, so the goldens do not depend on which build or
toolchain recorded them, only on the machine and on the ROM, whose SHA-256 is
recorded too. CI fetches that ROM by release tag and checks the hash.
"""
import base64, hashlib, json, os, shutil, socket, subprocess, sys, tempfile, time

HERE   = os.path.dirname(os.path.abspath(__file__))
GOLDEN = os.path.join(HERE, "machine_golden.json")

args   = [a for a in sys.argv[1:] if not a.startswith("--")]
UPDATE = "--update" in sys.argv
PORT   = 9411
if "--port" in sys.argv:
    PORT = int(sys.argv[sys.argv.index("--port") + 1])
    args.remove(str(PORT))
if len(args) != 2:
    print(__doc__)
    sys.exit(2)
EXE, ROM = args

with open(ROM, "rb") as f:
    ROM_BYTES = f.read()
ROM_SHA = hashlib.sha256(ROM_BYTES).hexdigest()
RESET   = ROM_BYTES[0x3FFC] | ROM_BYTES[0x3FFD] << 8

WORK = tempfile.mkdtemp(prefix="x16mv_")
PATTERN = bytes((i * 37 + 11) & 0xFF for i in range(64))
with open(os.path.join(WORK, "F.PRG"), "wb") as f:
    f.write(bytes([0x01, 0x08]) + PATTERN)

passed = failed = 0

def case(name, ok):
    global passed, failed
    print("  %s %s" % ("PASS" if ok else "FAIL", name))
    if ok: passed += 1
    else:  failed += 1


# --- a two-pass assembler, just enough for the programs below -----------------
# Items: an int is a byte; ("L", name) defines a label; ("B", name) is a branch
# offset to it; ("W", name or int) is a little-endian word.
def asm(org, items):
    def emit(labels):
        out, pc = bytearray(), org
        for it in items:
            if isinstance(it, int):
                out.append(it); pc += 1
            elif it[0] == "L":
                labels[it[1]] = pc
            elif it[0] == "B":
                off = labels.get(it[1], pc + 1) - (pc + 1)
                if labels.get(it[1]) is not None and not -128 <= off <= 127:
                    raise ValueError("branch to %s out of range" % it[1])
                out.append(off & 0xFF); pc += 1
            elif it[0] == "W":
                v = it[1] if isinstance(it[1], int) else labels.get(it[1], 0)
                out += bytes([v & 0xFF, v >> 8]); pc += 2
        return out
    labels = {}
    emit(labels)
    return bytes(emit(labels))

LDA_I, LDX_I, LDY_I = 0xA9, 0xA2, 0xA0
STA, LDA, STX, LDX  = 0x8D, 0xAD, 0x8E, 0xAE
STA_Z, LDA_Z, INC_Z = 0x85, 0xA5, 0xE6
LDX_Z               = 0xA6
JSR, JMP, RTS       = 0x20, 0x4C, 0x60
BEQ, BNE, BMI, BPL  = 0xF0, 0xD0, 0x30, 0x10
BIT, AND_I, ORA_I   = 0x2C, 0x29, 0x09
CLC, ADC_I, ADC_Z   = 0x18, 0x69, 0x65
SEI, CLD, TAX, TXA  = 0x78, 0xD8, 0xAA, 0x8A
STA_X, NOP          = 0x9D, 0xEA

def w(a): return ("W", a)
def lda_sta(val, addr): return [LDA_I, val, STA, w(addr)]

def vera_addr(a, incr=1):
    # ADDR_H: increment index in bits 4-7, bit 16 of the address in bit 0.
    return (lda_sta(a & 0xFF, 0x9F20) + lda_sta((a >> 8) & 0xFF, 0x9F21)
            + lda_sta((incr << 4) | (a >> 16), 0x9F22))


# --- workload: hostfs LOAD, then the PCM FIFO, KERNAL interrupts running ------
# The same program as test_determinism.py: a LOAD from device 8, then keeps the
# PCM FIFO fed and counts how often it was full. Joysticks change every frame,
# and the KERNAL's interrupt handler, which scans them, keeps running.
HOSTFS = asm(0x0400, [
    LDA_I, 5, LDX_I, 0x40, LDY_I, 0x04, JSR, w(0xFFBD),       # SETNAM "F.PRG" at $0440
    LDA_I, 1, LDX_I, 8, LDY_I, 1, JSR, w(0xFFBA),             # SETLFS 1,8,1
    LDA_I, 0, JSR, w(0xFFD5),                                 # LOAD
    LDA, w(0x9F28), STA_Z, 0x22,                              # scanline it finished on
    JMP, w(0x0480),
])
HOSTFS_NAME = b"F.PRG"
HOSTFS_PCM = asm(0x0480, [
    LDA_I, 0x8F, STA, w(0x9F3B), LDA_I, 0x20, STA, w(0x9F3C),
    ("L", "loop"),
    BIT, w(0x9F3B), BMI, ("B", "full"),
    INC_Z, 0x20, LDA_Z, 0x20, STA, w(0x9F3D), JMP, w("loop"),
    ("L", "full"),
    INC_Z, 0x21, JMP, w("loop"),
])

BUTTONS = ["right", "left", "a", "b", "up", "down", "start", "select"]

def joysticks_for(k):
    held = [b for i, b in enumerate(BUTTONS) if (k >> (i % 4)) & 1 and (k // 7 + i) % 3 == 0]
    return [{"index": 0, "buttons": held}]


# --- workload: the YM2151 -----------------------------------------------------
# All eight channels get a voice. Timer A runs, and each time its flag comes up
# the program clears it, keys a channel on or off and changes its pitch. Between
# times it counts polls, so the count depends on exactly when the timer fires
# and how long the chip stays busy after each write.
def ym_setup():
    regs = []
    for ch in range(8):
        regs += [(0x20 + ch, 0xC7), (0x28 + ch, 0x4A + ch * 4), (0x30 + ch, ch << 2), (0x38 + ch, 0)]
    for slot in range(32):
        regs += [(0x40 + slot, 0x01 + (slot & 3)), (0x60 + slot, 0x10 + slot), (0x80 + slot, 0x1F),
                 (0xA0 + slot, 0x05), (0xC0 + slot, 0x03), (0xE0 + slot, 0x27)]
    regs += [(0x10, 0xC0), (0x11, 0x00), (0x14, 0x15)]           # timer A: load, flag on
    out = []
    for r, v in regs:
        out += [LDA_I, r, LDX_I, v, JSR, w("ym_write")]
    return out

YM = asm(0x1000, [SEI, CLD] + ym_setup() + [
    ("L", "loop"),
    LDA, w(0x9F41), AND_I, 0x01, BNE, ("B", "fired"),
    INC_Z, 0x41, BNE, ("B", "loop"), INC_Z, 0x43, JMP, w("loop"),  # polls, 16 bits
    ("L", "fired"),
    LDA_I, 0x14, LDX_I, 0x15, JSR, w("ym_write"),            # clear the flag, keep running
    INC_Z, 0x40,                                             # timer count
    LDA_Z, 0x40, AND_I, 0x07, STA_Z, 0x42,                   # channel
    LDA_Z, 0x40, AND_I, 0x08, BNE, ("B", "off"),
    LDA_Z, 0x42, ORA_I, 0x78, TAX, JMP, w("key"),
    ("L", "off"),
    LDX_Z, 0x42,
    ("L", "key"),
    LDA_I, 0x08, JSR, w("ym_write"),
    LDA_Z, 0x42, CLC, ADC_I, 0x28, LDX_Z, 0x40, JSR, w("ym_write"),
    JMP, w("loop"),
    ("L", "ym_write"),                                       # A = register, X = value
    BIT, w(0x9F41), BMI, ("B", "ym_write"),
    # The chip reads its one bus latch two cycles (about 9 CPU clocks) after a write.
    STA, w(0x9F40), NOP, NOP, STX, w(0x9F41), RTS,
])


# --- workload: VERA, the PSG, PCM and a VIA timer -----------------------------
# Sixteen PSG voices sound, 32 overlapping 64x64 sprites are on (so they
# collide), a line interrupt is set, and the PCM FIFO is kept fed. Polling VERA's
# ISR, the program moves the sprites and scrolls a layer at every VSYNC, changes
# the background colour at the line, and samples the VIA 1 timer and the scanline
# into RAM each frame. Interrupts are off, so the KERNAL takes no part.
def vera_setup():
    out = vera_addr(0x1F9C0)
    for v in range(16):
        freq = 0x0200 + v * 0x0123
        for b in (freq & 0xFF, freq >> 8, 0xC0 | (0x10 + v), ((v & 3) << 6) | 0x20):
            out += lda_sta(b, 0x9F23)
    out += vera_addr(0x1FC00)
    for s in range(32):
        x, y = 40 + s * 17, 30 + (s * 29) % 400
        # Pixels from the charset at $1F000, so they are not transparent; one
        # collision mask for all, so any two that overlap collide.
        for b in (0x80, 0x0F, x & 0xFF, x >> 8, y & 0xFF, y >> 8, 0xFC, 0xF0):
            out += lda_sta(b, 0x9F23)
    out += lda_sta(0x00, 0x9F25)                                # DCSEL 0
    out += [LDA, w(0x9F29), ORA_I, 0x40, STA, w(0x9F29)]        # sprites on
    out += lda_sta(100, 0x9F28) + lda_sta(0x06, 0x9F26)         # line 100; line and collision
    out += lda_sta(0x40, 0x9F0B)                                # VIA 1 T1 free-running
    out += lda_sta(0x34, 0x9F04) + lda_sta(0x12, 0x9F05)
    out += lda_sta(0x8F, 0x9F3B) + lda_sta(0x10, 0x9F3C)        # PCM reset, volume 15
    return out

def move_sprites():
    out = vera_addr(0x1FC02, incr=4)                            # incr 8: each sprite's X
    for s in range(32):
        out += [LDA_Z, 0x51, CLC, ADC_I, (s * 13) & 0xFF, STA, w(0x9F23)]
    return out

VERA = asm(0x1000, [SEI, CLD] + vera_setup() + [
    ("L", "loop"),
    LDA, w(0x9F27), STA_Z, 0x50,
    AND_I, 0x01, BNE, ("B", "vsync"), JMP, w("notv"),
    ("L", "vsync"),
    STA, w(0x9F27), INC_Z, 0x51,                                # frames
    LDX_Z, 0x51, LDA, w(0x9F04), STA_X, w(0x0600), LDA, w(0x9F28), STA_X, w(0x0700),
    LDA_Z, 0x51, STA, w(0x9F37),                                # layer 1 H scroll
    ] + move_sprites() + vera_addr(0x1FA00) + [
    LDA_I, 0x00, STA, w(0x9F23), STA, w(0x9F23),                # background black again
    ] + vera_addr(0x1F9C0) + [LDA_Z, 0x51, STA, w(0x9F23), # PSG voice 0 pitch
    ("L", "notv"),
    LDA_Z, 0x50, AND_I, 0x02, BEQ, ("B", "notl"),
    LDA_I, 0x02, STA, w(0x9F27), INC_Z, 0x53,
    ] + vera_addr(0x1FA00) + [LDA_Z, 0x51, STA, w(0x9F23),      # background colour at the line
    ("L", "notl"),
    LDA_Z, 0x50, AND_I, 0x04, BEQ, ("B", "nots"),
    LDA_I, 0x04, STA, w(0x9F27), INC_Z, 0x54, LDA_Z, 0x50, STA_Z, 0x55,
    ("L", "nots"),
    BIT, w(0x9F3B), BMI, ("B", "pcmfull"),
    LDA_Z, 0x51, STA, w(0x9F3D), INC_Z, 0x56,
    ("L", "pcmfull"),
    JMP, w("loop"),
])


# --- DAP ---------------------------------------------------------------------
class Dap:
    def __init__(self, port):
        end = time.time() + 30
        while True:
            try:
                self.s = socket.create_connection(("127.0.0.1", port), timeout=1)
                break
            except OSError:
                if time.time() > end:
                    raise
                time.sleep(0.05)
        self.buf, self.seq = b"", 0

    def read(self, timeout):
        self.s.settimeout(timeout)
        while True:
            if b"\r\n\r\n" in self.buf:
                h, rest = self.buf.split(b"\r\n\r\n", 1)
                n = int([l for l in h.decode().split("\r\n")
                         if l.startswith("Content-Length")][0].split(":")[1])
                if len(rest) >= n:
                    self.buf = rest[n:]
                    return json.loads(rest[:n])
            chunk = self.s.recv(65536)
            if not chunk:
                raise ConnectionError("emulator closed the connection")
            self.buf += chunk

    def req(self, cmd, a=None, timeout=120):
        self.seq += 1
        body = json.dumps({"seq": self.seq, "type": "request", "command": cmd,
                           "arguments": a or {}}).encode()
        self.s.sendall(b"Content-Length: %d\r\n\r\n" % len(body) + body)
        while True:
            m = self.read(timeout)
            if m.get("type") == "response" and m.get("request_seq") == self.seq:
                if not m.get("success", True):
                    e = RuntimeError("%s refused: %s" % (cmd, m.get("message")))
                    e.body = m.get("body", {})
                    raise e
                return m.get("body", {})

    def mem(self, addr, n):
        r = self.req("readMemory", {"memoryReference": "0x%04X" % addr, "count": n})
        return base64.b64decode(r.get("data", ""))

    def poke(self, addr, data):
        self.req("writeMemory", {"memoryReference": "0x%04X" % addr,
                                 "data": base64.b64encode(bytes(data)).decode()})


START = 1200                      # frames from power-on before a program is loaded
BOOT_CHECKPOINTS = [1, 2, 5, 10, 30, 60, 120, 240, 480, 900, 1200]

def launch():
    """A machine paused before its first instruction, and its debug session."""
    global PORT
    PORT += 1
    env = dict(os.environ, SDL_AUDIODRIVER="dummy")
    cmd = [EXE, "-rom", ROM, "-debugport", str(PORT), "-hidden", "-warp", "-sound", "none",
           "-deterministic", "-seed", "1", "-fsroot", WORK, "-bp", "%04X" % RESET]
    proc = subprocess.Popen(cmd, env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    d = Dap(PORT)
    d.req("initialize", {"adapterID": "x16", "clientID": "machine-version"})
    d.req("launch", {"stopOnEntry": False})                # -bp has already stopped it
    d.req("configurationDone")
    end = time.time() + 20
    while not d.req("x16/status").get("paused"):
        if time.time() > end:
            raise RuntimeError("never stopped at the reset vector")
        time.sleep(0.02)
    return proc, d

def step_to(d, frame, **kw):
    now = int(d.req("x16/status").get("frame", 0))
    if frame <= now:
        raise RuntimeError("at frame %d, past %d" % (now, frame))
    r = d.req("x16/step", dict(frames=frame - now, hash=True, **kw))
    if r.get("frame") != frame:
        raise RuntimeError("stepped to frame %s, not %d" % (r.get("frame"), frame))
    return r["hash"]

def run_program(d, pieces, pc, frames, joysticks=False):
    step_to(d, START)
    for addr, data in pieces:
        d.poke(addr, data)
    d.req("setVariable", {"variablesReference": 1, "name": "PC", "value": "$%04X" % pc})
    points, hashes = [], []
    for k in range(frames):
        a = {"frames": 1, "hash": (k + 1) % 10 == 0}
        if joysticks:
            a["joysticks"] = joysticks_for(k)
        r = d.req("x16/step", a)
        if a["hash"]:
            points.append(int(r["frame"])); hashes.append(r["hash"])
    return points, hashes

def counter(d, addr, n=1):
    return int.from_bytes(d.mem(addr, n), "little")

def w_boot(d):
    return BOOT_CHECKPOINTS, [step_to(d, f) for f in BOOT_CHECKPOINTS], {}

def w_hostfs(d):
    pts, hs = run_program(d, [(0x0400, HOSTFS), (0x0440, HOSTFS_NAME), (0x0480, HOSTFS_PCM)],
                          0x0400, 300, joysticks=True)
    return pts, hs, {"file loaded": int(d.mem(0x0801, len(PATTERN)) == PATTERN),
                     "PCM bytes fed": counter(d, 0x20), "FIFO seen full": counter(d, 0x21)}

def w_ym(d):
    pts, hs = run_program(d, [(0x1000, YM)], 0x1000, 300)
    return pts, hs, {"timer A overflows": counter(d, 0x40), "polls": counter(d, 0x41)}

def w_vera(d):
    pts, hs = run_program(d, [(0x1000, VERA)], 0x1000, 300)
    return pts, hs, {"VSYNCs": counter(d, 0x51), "line interrupts": counter(d, 0x53),
                     "sprite collisions": counter(d, 0x54), "PCM bytes fed": counter(d, 0x56)}

WORKLOADS = [("boot", w_boot), ("hostfs-pcm", w_hostfs), ("ym2151", w_ym), ("vera-psg-via", w_vera)]

def chunks_of(path):
    """A state file's chunk list: [tag, version, length] for each."""
    with open(path, "rb") as f:
        data = f.read()
    out, pos = [], 0
    while pos + 12 <= len(data):
        tag = data[pos:pos + 4].decode("latin-1")
        ver = int.from_bytes(data[pos + 4:pos + 6], "little")
        n   = int.from_bytes(data[pos + 8:pos + 12], "little")
        out.append([tag, ver, n])
        pos += 12 + n
    return out

def run(fn):
    proc, d = launch()
    try:
        pts, hs, checks = fn(d)
        path = os.path.join(WORK, "end.x16s")
        size = d.req("x16/saveState", {"path": path, "hash": False}).get("size")
        st = d.req("x16/status")
        d.req("disconnect", {"terminateDebuggee": True})
        return ({"frames": pts, "hashes": hs, "stateSize": size, "chunks": chunks_of(path)}, checks,
                (st.get("layout"), st.get("machine")))
    finally:
        try:
            proc.wait(timeout=10)
        except subprocess.TimeoutExpired:
            proc.kill()


def check_ids():
    """What a state's build ID decides: another layout is refused; another
    machine version is refused unless the load allows it, and then loads and
    says so; another toolchain loads and says so. Every load is the same
    machine, and a refusal still says who saved the state."""
    proc, d = launch()
    try:
        step_to(d, 60)
        base = os.path.join(WORK, "id.x16s")
        d.req("x16/saveState", {"path": base, "hash": False})
        want = d.req("x16/status", {"hash": True})["hash"]
        st = d.req("x16/status")
        layout, machine, tc = st["layout"], st["machine"], st["toolchain"]
        with open(base, "rb") as f:
            data = bytearray(f.read())

        def load_as(build, allow):
            data[12:76] = build.encode().ljust(64, b"\0")
            p = os.path.join(WORK, "id-variant.x16s")
            with open(p, "wb") as f:
                f.write(data)
            a = {"path": p, "hash": True}
            if allow:
                a["allowBehaviourChange"] = True
            try:
                return d.req("x16/loadState", a), None, None
            except RuntimeError as e:
                return None, str(e), getattr(e, "body", {})

        def loads(build, behaviour, toolchain, allow=False):
            r, err, _ = load_as(build, allow)
            m = (r or {}).get("machine") or {}
            case("ID %r%s loads (%s), behaviourChanged %s, toolchainChanged %s, the same machine"
                 % (build, " with allowBehaviourChange" if allow else "", err or "ok", behaviour, toolchain),
                 r is not None and m.get("behaviourChanged") == behaviour
                 and m.get("toolchainChanged") == toolchain and r.get("hash") == want)

        def refused(build, why, saved=None):
            r, err, body = load_as(build, False)
            m = (body or {}).get("machine") or {}
            case("ID %r is refused (%s)%s" % (build, err, "" if saved is None else
                 ", and the refusal says machine %s saved it" % m.get("saved")),
                 r is None and err and why in err and (saved is None or m.get("saved") == saved))

        other = machine + 1000
        loads("x16emu layout %d machine %d toolchain %s" % (layout, machine, tc), False, False)
        refused("x16emu layout %d machine %d toolchain %s" % (layout, other, tc), "allowBehaviourChange", other)
        loads("x16emu layout %d machine %d toolchain %s" % (layout, other, tc), True, False, allow=True)
        loads("x16emu layout %d machine %d toolchain 00000000" % (layout, machine), False, True)
        refused("x16emu layout %d machine %d toolchain %s" % (layout + 1, machine, tc), "layout")
        refused("x16emu r50 0123456789abcdef-%s" % tc, "cannot read")
        if layout == 1:
            # Earlier IDs, read as layout 1 while that is this build's.
            loads("x16emu machine %d-%s" % (machine, tc), False, False)
            loads("x16emu r50 4666e4fd3e96ba94-fafd4819", machine != 1, tc != "fafd4819", allow=machine != 1)

        # An older chunk version of another length (savestate_io.h ss_layout_unreadable).
        with open(base, "rb") as f:
            orig = f.read()
        def chunk(tag):
            pos = 0
            while orig[pos:pos + 4] != tag:
                pos += 12 + int.from_bytes(orig[pos + 8:pos + 12], "little")
            return pos, int.from_bytes(orig[pos + 4:pos + 6], "little"), int.from_bytes(orig[pos + 8:pos + 12], "little")

        def chunk_as(tag, version, drop, body=None):
            """The state with chunk `tag` relabelled `version` and its last `drop` bytes cut,
            or its body made by `body` from the current one."""
            pos, _, n = chunk(tag)
            new = orig[pos + 12:pos + 12 + n]
            new = body(new) if body else new[:n - drop]
            head = orig[pos:pos + 4] + version.to_bytes(2, "little") + orig[pos + 6:pos + 8] + len(new).to_bytes(4, "little")
            p = os.path.join(WORK, "chunk-variant.x16s")
            with open(p, "wb") as f:
                f.write(orig[:pos] + head + new + orig[pos + 12 + n:])
            try:
                return d.req("x16/loadState", {"path": p, "hash": True}), None
            except RuntimeError as e:
                return None, str(e)

        def psg_as(version, drop):
            return chunk_as(b"PSG ", version, drop)

        _, ver, _ = chunk(b"PSG ")

        if ver == 3:
            # vera_psg.c psg_state_load: version 2 lacks the 145 bytes held for
            # the scan, version 1 the 4-byte DAC sum as well.
            r, err = psg_as(1, 145 + 2)
            after = d.req("x16/status", {"hash": True})["hash"]
            case("PSG chunk v1 of the wrong length is refused (%s), the machine unchanged" % err,
                 r is None and err and "unchanged" in err and after == want)
            r, err = psg_as(3, 4)
            case("PSG chunk v3 4 bytes short is refused (%s)" % err, r is None and err and "PSG" in err)
            r, err = psg_as(2, 145)
            case("PSG chunk v2, 145 bytes shorter, loads (%s)" % (err or "ok"), r is not None)
            r, err = psg_as(1, 145 + 4)
            case("PSG chunk v1, 4 bytes shorter again, loads (%s)" % (err or "ok"), r is not None)
        else:
            case("PSG chunk is v3 for the older-chunk cases (it is v%d)" % ver, False)
        _, ver, _ = chunk(b"PCM ")
        if ver == 2:
            # vera_pcm.c pcm_state_load: version 1 lacks the 13 bytes of the
            # fetch in progress and the rate held for the next render.
            r, err = chunk_as(b"PCM ", 2, 1)
            case("PCM chunk v2 1 byte short is refused (%s)" % err, r is None and err and "PCM" in err)
            r, err = chunk_as(b"PCM ", 1, 12)
            case("PCM chunk v1 of the wrong length is refused (%s)" % err, r is None and err and "unchanged" in err)
            r, err = chunk_as(b"PCM ", 1, 13)
            case("PCM chunk v1, 13 bytes shorter, loads (%s)" % (err or "ok"), r is not None)
        else:
            case("PCM chunk is v2 for the older-chunk cases (it is v%d)" % ver, False)
        _, ver, _ = chunk(b"YM  ")
        if ver == 11:
            # ymglue.cpp state_load: the body ends with the 22-byte bus image,
            # the 12-byte LFO image, the 80-byte noise image, the 16-byte
            # channel image, the 482-byte image of writes waiting, the 10-byte
            # key image, the 544-byte operator image, the 48-byte depth image,
            # the 20-byte noise bits and the 32-byte PMS image. Version 10 has
            # no PMS image, versions 8 and 9 no noise bits either,
            # version 9 its depths a sample nearer and version 8 its engine too.
            # Version 7 has no depth image, version 6 none of the three before
            # it either, and version 5 no channel image. Versions 3 and 4 hold a
            # 512-byte noise table before the bus image and no noise image;
            # version 3 has no LFO image either.
            def v10(b):
                return b[:-32]
            def v9(b):
                return v10(b)[:-20]
            def v7(b):
                return v9(b)[:-48]
            def v6(b):
                return v7(b)[:-1036]
            def v5(b):
                return v6(b)[:-16]
            def v4(b):
                b = v5(b)
                return b[:-114] + bytes(512) + b[-114:-80]
            r, err = chunk_as(b"YM  ", 10, 0, v10)
            case("YM chunk v10, without the PMS image, loads (%s)" % (err or "ok"), r is not None)
            r, err = chunk_as(b"YM  ", 9, 0, v9)
            case("YM chunk v9, without the noise bits, loads (%s)" % (err or "ok"), r is not None)
            r, err = chunk_as(b"YM  ", 8, 0, v9)
            case("YM chunk v8, its engine a sample nearer, loads (%s)" % (err or "ok"), r is not None)
            r, err = chunk_as(b"YM  ", 7, 0, v7)
            case("YM chunk v7, without the depth image, loads (%s)" % (err or "ok"), r is not None)
            r, err = chunk_as(b"YM  ", 6, 0, v6)
            case("YM chunk v6, without the waiting writes, keys and operators, loads (%s)" % (err or "ok"), r is not None)
            r, err = chunk_as(b"YM  ", 5, 0, v5)
            case("YM chunk v5, without the channel image, loads (%s)" % (err or "ok"), r is not None)
            r, err = chunk_as(b"YM  ", 4, 0, v4)
            case("YM chunk v4, with its table and no noise image, loads (%s)" % (err or "ok"), r is not None)
            r, err = chunk_as(b"YM  ", 3, 0, lambda b: v4(b)[:-12])
            case("YM chunk v3, also without the LFO image, loads (%s)" % (err or "ok"), r is not None)
            r, err = chunk_as(b"YM  ", 11, 16)
            case("YM chunk v11 16 bytes short is refused (%s)" % err, r is None and err and "YM" in err)
        else:
            case("YM chunk is v11 for the older-chunk cases (it is v%d)" % ver, False)
        _, ver, _ = chunk(b"VIA ")
        if ver == 6:
            # via.c via_unit_io: each unit's 33 bytes, from version 3 its 12
            # bytes of pins, from version 4 its 6 bytes of shift register,
            # from version 5 its 3 bytes of PB6 in place of a 4-byte count,
            # from version 6 its byte of the IRQ flag the next poll may need.
            def via_v5(b):
                return b[:50] + b[51:101]
            def via_unit_v4(u):
                return u[:8] + bytes(4) + u[8:47]
            def via_v4(b):
                b = via_v5(b)
                return via_unit_v4(b[:50]) + via_unit_v4(b[50:100])
            def via_v3(b):
                v4 = via_v4(b)
                return v4[:45] + v4[51:96]
            def via_v2(b):
                v4 = via_v4(b)
                return v4[:33] + v4[51:84]
            r, err = chunk_as(b"VIA ", 5, 0, via_v5)
            case("VIA chunk v5, without the poll's flag, loads (%s)" % (err or "ok"), r is not None)
            r, err = chunk_as(b"VIA ", 4, 0, via_v4)
            case("VIA chunk v4, without PB6, loads (%s)" % (err or "ok"), r is not None)
            r, err = chunk_as(b"VIA ", 3, 0, via_v3)
            case("VIA chunk v3, without the shift register, loads (%s)" % (err or "ok"), r is not None)
            r, err = chunk_as(b"VIA ", 2, 0, via_v2)
            case("VIA chunk v2, without the pins, loads (%s)" % (err or "ok"), r is not None)
            r, err = chunk_as(b"VIA ", 6, 3)
            case("VIA chunk v6 3 bytes short is refused (%s)" % err, r is None and err and "VIA" in err)
        else:
            case("VIA chunk is v6 for the older-chunk cases (it is v%d)" % ver, False)
        _, ver, _ = chunk(b"MEM ")
        if ver == 2:
            # memory.c memory_state_load: version 1 has no data-bus byte.
            r, err = chunk_as(b"MEM ", 1, 1)
            case("MEM chunk v1, 1 byte shorter, loads (%s)" % (err or "ok"), r is not None)
        else:
            case("MEM chunk is v2 for the older-chunk cases (it is v%d)" % ver, False)
        _, ver, _ = chunk(b"SPI ")
        if ver == 2:
            # vera_spi.c vera_spi_state_load: version 1 has no slow-clock flag.
            r, err = chunk_as(b"SPI ", 1, 1)
            case("SPI chunk v1, 1 byte shorter, loads (%s)" % (err or "ok"), r is not None)
        else:
            case("SPI chunk is v2 for the older-chunk cases (it is v%d)" % ver, False)
        _, ver, _ = chunk(b"VERA")
        if ver == 7:
            # video.c video_state_io: version 7 takes the poll's IRQ byte from
            # the pad, so version 6 has the same length.
            r, err = chunk_as(b"VERA", 6, 0)
            case("VERA chunk v6, without the poll's IRQ line, loads (%s)" % (err or "ok"), r is not None)
            r, err = chunk_as(b"VERA", 7, 1)
            case("VERA chunk v7 1 byte short is refused (%s)" % err, r is None and err and "VERA" in err)
        else:
            case("VERA chunk is v7 for the older-chunk cases (it is v%d)" % ver, False)
        _, ver, _ = chunk(b"I2C ")
        if ver == 3:
            # i2c.c i2c_state_load: version 2 has no SMC USI state, 8 bytes.
            r, err = chunk_as(b"I2C ", 2, 8)
            case("I2C chunk v2, without the SMC's SCL hold, loads (%s)" % (err or "ok"), r is not None)
            r, err = chunk_as(b"I2C ", 3, 1)
            case("I2C chunk v3 1 byte short is refused (%s)" % err, r is None and err and "I2C" in err)
        else:
            case("I2C chunk is v3 for the older-chunk cases (it is v%d)" % ver, False)
        _, ver, _ = chunk(b"SD  ")
        if ver == 3:
            # sdcard.c sdcard_state_save: version 2 adds a byte of write state,
            # version 3 a byte of Ncr.
            r, err = chunk_as(b"SD  ", 2, 1)
            case("SD chunk v2, without Ncr, loads (%s)" % (err or "ok"), r is not None)
            r, err = chunk_as(b"SD  ", 1, 2)
            case("SD chunk v1, without the write state, loads (%s)" % (err or "ok"), r is not None)
            r, err = chunk_as(b"SD  ", 3, 1)
            case("SD chunk v3 1 byte short is refused (%s)" % err, r is None and err and "SD" in err)
        else:
            case("SD chunk is v3 for the older-chunk cases (it is v%d)" % ver, False)
        _, ver, _ = chunk(b"JOY ")
        if ver == 2:
            # joystick.c joystick_state_save: version 2 adds the clock level.
            r, err = chunk_as(b"JOY ", 1, 1)
            case("JOY chunk v1, without the clock level, loads (%s)" % (err or "ok"), r is not None)
            r, err = chunk_as(b"JOY ", 2, 1)
            case("JOY chunk v2 1 byte short is refused (%s)" % err, r is None and err and "JOY" in err)
        else:
            case("JOY chunk is v2 for the older-chunk cases (it is v%d)" % ver, False)
        d.req("disconnect", {"terminateDebuggee": True})
    finally:
        try:
            proc.wait(timeout=10)
        except subprocess.TimeoutExpired:
            proc.kill()


print("Machine version: %d workloads from power-on, ROM %s" % (len(WORKLOADS), ROM_SHA[:16]))
results, versions = {}, (None, None)
for name, fn in WORKLOADS:
    a, checks, versions = run(fn)
    b, _, _ = run(fn)
    case("%s: runs the same twice (last hash %s)" % (name, a["hashes"][-1]), a == b)
    for what, n in checks.items():
        case("%s: %s (%d)" % (name, what, n), n > 0)
    results[name] = a
layout, machine = versions

print("Save-state build IDs")
check_ids()

current = {"layout": layout, "machine": machine, "rom_sha256": ROM_SHA, "workloads": results}
try:
    with open(GOLDEN) as f:
        golden = json.load(f)
except (OSError, ValueError):
    golden = None

REGEN = "regenerate with --update and commit testbench/machine_golden.json"
print("Goldens")
if UPDATE:
    with open(GOLDEN, "w", newline="\n") as f:
        json.dump(current, f, indent=1)
        f.write("\n")
    print("  wrote %s" % GOLDEN)
elif golden is None:
    case("goldens exist (%s); record them with --update" % GOLDEN, False)
elif golden.get("rom_sha256") != ROM_SHA:
    case("the ROM is the one the goldens were recorded with (%s, not %s)"
         % (golden.get("rom_sha256"), ROM_SHA), False)
elif golden.get("layout") != layout:
    case("SAVESTATE_LAYOUT_VERSION is %s and the goldens are for %s: %s"
         % (layout, golden.get("layout"), REGEN), False)
else:
    # The layout first: chunks that changed under the same layout version mean
    # states of that version would be misread. A new layout changes every hash
    # too, so the hashes are only judged once the chunks agree.
    layout_moved = False
    for name, now in results.items():
        was = golden["workloads"].get(name)
        if was is None:
            case("%s: has goldens (%s)" % (name, REGEN), False)
            continue
        same = was.get("chunks") == now["chunks"]
        diff = next((("%s v%d %d bytes, was v%d %d bytes" % (n[0], n[1], n[2], o[1], o[2]))
                     for n, o in zip(now["chunks"], was.get("chunks", [])) if n != o),
                    "%d chunks, was %d" % (len(now["chunks"]), len(was.get("chunks", []))))
        case("%s: the state's chunks are as recorded for layout %s%s" % (
             name, layout, "" if same else " (%s). The state layout has changed: bump "
             "SAVESTATE_LAYOUT_VERSION in src/savestate.c, or give the chunk a new version "
             "whose loader still reads the old one; then %s" % (diff, REGEN)), same)
        layout_moved |= not same
    if layout_moved:
        print("  (hashes not compared: the layout has changed, and with it every hash)")
    elif golden.get("machine") != machine:
        case("SAVESTATE_MACHINE_VERSION is %s and the goldens are for %s: %s"
             % (machine, golden.get("machine"), REGEN), False)
    else:
        for name, now in results.items():
            was = golden["workloads"].get(name)
            if was is None:
                continue
            first = next((f for f, x, y in zip(now["frames"], now["hashes"], was["hashes"]) if x != y), None)
            same = first is None and now["frames"] == was["frames"]
            case("%s: hashes as recorded for machine %s%s" % (
                 name, machine, "" if same else " (first differs at frame %s). The machine has "
                 "changed: bump SAVESTATE_MACHINE_VERSION in src/savestate.c, then %s" % (first, REGEN)),
                 same)

if failed and not UPDATE:
    print("\nWhat this build gives, for testbench/machine_golden.json:")
    print(json.dumps(current, indent=1))

shutil.rmtree(WORK, ignore_errors=True)
print("\n%d passed, %d failed" % (passed, failed))
sys.exit(0 if failed == 0 else 1)
