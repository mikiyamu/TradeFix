#!/usr/bin/env python3
"""Permanently patch GameCore_XP2_FinalRelease.dll (build 26595377) for TradeFix.

Adds an RWX section `.tfix` holding the cave (self-resolving stub + harvest
trampoline + data slots), then redirects the two trade `call GeneratePath`
sites and the harvest site into it.  The patch lives in the file, so the
save-load `.text` remap restores it (self-healing) and no watchdog is needed.
All displacements are RVA-relative => base-independent => final at patch time.

Usage:  python filepatch.py <GameCore.dll> [--in-place | --restore | -o out.dll]
Always writes a .orig backup next to the target before modifying in place.
"""
import sys, os, struct, hashlib, argparse
from pathlib import Path
import tempfile

# --- build-pinned constants ------------------------------------------------
BUILD_SHA   = "4de40abf7c739f53c1f3f825863ace84dc220e5a42d87620e56fceaf3fbd4dc8"
PATCHED_SHA = "34dc3d22fe3cce198e0ceb9ad069bca6c5f343f059e17e8b1159c84122172068"
IMAGE_BASE  = 0x180000000
IAT_GMH_A   = 0x9B71C0      # GetModuleHandleA IAT slot RVA
IAT_GPA     = 0x9B71D0      # GetProcAddress  IAT slot RVA
SEARCH_FN   = 0x58000       # GeneratePath (fallback)
CALL_SINGLE = 0x39351A      # TestPath(B) -> call GeneratePath (E8 rel32)
CALL_BATCH  = 0x39345B      # TestPath(A) -> call GeneratePath (E8 rel32)
HARVEST_SITE= 0x589B9       # movzx eax,[r14+0x34]  (5 bytes, -> jmp tramp)
HARVEST_CONT= 0x589BE       # = HARVEST_SITE+5  (oracle off: continue)
HARVEST_SKIP= 0x58BC2       # LinkChild epilogue (oracle on: skip link)

CAVE_RVA    = 0xC60000      # new section VA (after .reloc, 0x1000-aligned)
SEC_NAME    = b".tfix\0\0\0"
SEC_VSIZE   = 0x1000

# cave layout (offsets from CAVE_RVA) -- MUST match hook.cpp constants
OFF_WRAPPER_PTR   = 0x000   # qword, default 0
OFF_ORACLE_MODE   = 0x008   # byte
OFF_HARVEST_COUNT = 0x00C   # dword
OFF_STR_MODULE    = 0x010   # "TradeFix.dll\0"
OFF_STR_PROC      = 0x020   # "wrapper_fn\0"
OFF_RESOLVER      = 0x040   # self-resolving stub (call sites jump here)
OFF_HARVEST_TRAMP = 0x100   # harvest trampoline
OFF_HARVEST_BUF   = 0x200   # HarvestEntry[16]  (16*16 = 0x100)

# known-good 78-byte harvest trampoline from hook.cpp (engine jumps zeroed),
# used only to prove the encoder below is byte-faithful.
HARVEST_TEMPLATE = bytes([
    0x80,0x3D,0xE9,0xFF,0xFF,0xFF,0x00, 0x0F,0x85,0x0A,0x00,0x00,0x00,
    0x41,0x0F,0xB7,0x46,0x34, 0xE9,0x00,0x00,0x00,0x00,
    0x8B,0x05,0xD7,0xFF,0xFF,0xFF, 0x83,0xF8,0x10, 0x73,0x27,
    0x48,0x8D,0x0D,0x37,0x00,0x00,0x00, 0x89,0xC2, 0x48,0xC1,0xE2,0x04,
    0x48,0x01,0xD1, 0x4C,0x89,0x31, 0x89,0x79,0x08, 0x8B,0x96,0xC8,0x01,0x00,0x00,
    0x89,0x51,0x0C, 0xFF,0xC0, 0x89,0x05,0xAB,0xFF,0xFF,0xFF, 0xE9,0x00,0x00,0x00,0x00,
])

# --- label-aware encoder (disp = target_rva - (insn_end_rva); tail = bytes
# after the disp32 still inside the insn, e.g. a trailing imm8) --------------
class Asm:
    def __init__(self, start_rva):
        self.start = start_rva; self.buf = bytearray()
        self.labels = {}; self.fix = []
    def here(self): return self.start + len(self.buf)
    def label(self, n): self.labels[n] = self.here()
    def raw(self, b): self.buf += bytes(b)
    def _d32(self, kind, tgt, tail):
        self.fix.append((len(self.buf), kind, tgt, tail)); self.buf += b"\x00\x00\x00\x00"
    def rip(self, off, tail=0): self._d32('rva', CAVE_RVA+off, tail)
    def rel_lbl(self, l): self._d32('lbl', l, 0)
    def rel_rva(self, r): self._d32('rva', r, 0)
    def rel8(self, l): self.fix.append((len(self.buf),'lbl8', l, 0)); self.buf += b"\x00"
    def finalize(self):
        for pos, kind, tgt, tail in self.fix:
            t = self.labels[tgt] if kind in ('lbl','lbl8') else tgt
            if kind == 'lbl8':
                d = t - (self.start + pos + 1)
                assert -128 <= d < 128, d; self.buf[pos] = d & 0xFF
            else:
                d = t - (self.start + pos + 4 + tail)
                assert -2**31 <= d < 2**31, (hex(t), d)
                self.buf[pos:pos+4] = struct.pack('<i', d)
        return bytes(self.buf)

def gen_resolver(stub_rva):
    a = Asm(stub_rva)
    a.raw([0x48,0x83,0x3D]); a.rip(OFF_WRAPPER_PTR, tail=1); a.raw([0x00])  # cmp qword[wptr],0
    a.raw([0x0F,0x85]); a.rel_lbl('fast')                                   # jne fast
    a.raw([0x51,0x52,0x41,0x50,0x41,0x51])                                  # push rcx/rdx/r8/r9
    a.raw([0x48,0x83,0xEC,0x28])                                            # sub rsp,0x28
    a.raw([0x48,0x8D,0x0D]); a.rip(OFF_STR_MODULE)                          # lea rcx,[mod]
    a.raw([0xFF,0x15]); a.rel_rva(IAT_GMH_A)                                # call [GMH]
    a.raw([0x48,0x85,0xC0]); a.raw([0x0F,0x84]); a.rel_lbl('fallback')      # test;jz fallback
    a.raw([0x48,0x89,0xC1])                                                 # mov rcx,rax
    a.raw([0x48,0x8D,0x15]); a.rip(OFF_STR_PROC)                            # lea rdx,[proc]
    a.raw([0xFF,0x15]); a.rel_rva(IAT_GPA)                                  # call [GPA]
    a.raw([0x48,0x85,0xC0]); a.raw([0x0F,0x84]); a.rel_lbl('fallback')      # test;jz fallback
    a.raw([0x48,0x89,0x05]); a.rip(OFF_WRAPPER_PTR)                         # mov [wptr],rax
    a.raw([0x48,0x83,0xC4,0x28,0x41,0x59,0x41,0x58,0x5A,0x59])              # add rsp,0x28;pop
    a.label('fast')
    a.raw([0xFF,0x25]); a.rip(OFF_WRAPPER_PTR)                              # jmp [wptr]
    a.label('fallback')
    a.raw([0x48,0x83,0xC4,0x28,0x41,0x59,0x41,0x58,0x5A,0x59])              # add rsp,0x28;pop
    a.raw([0xE9]); a.rel_rva(SEARCH_FN)                                     # jmp GeneratePath
    return a.finalize()

def gen_harvest(tramp_rva, off_oracle, off_count, off_buf, cont_rva, skip_rva):
    a = Asm(tramp_rva)
    a.raw([0x80,0x3D]); a.rip(off_oracle, tail=1); a.raw([0x00])            # cmp byte[oracle],0
    a.raw([0x0F,0x85]); a.rel_lbl('oracle')                                 # jne oracle
    a.raw([0x41,0x0F,0xB7,0x46,0x34])                                       # movzx eax,[r14+0x34]
    a.raw([0xE9]); a.rel_rva(cont_rva)                                      # jmp HARVEST_CONT
    a.label('oracle')
    a.raw([0x8B,0x05]); a.rip(off_count)                                    # mov eax,[count]
    a.raw([0x83,0xF8,0x10])                                                 # cmp eax,0x10
    a.raw([0x73]); a.rel8('skip')                                          # jae skip
    a.raw([0x48,0x8D,0x0D]); a.rip(off_buf)                                 # lea rcx,[buf]
    a.raw([0x89,0xC2, 0x48,0xC1,0xE2,0x04, 0x48,0x01,0xD1])                 # edx=eax;rdx<<4;rcx+=rdx
    a.raw([0x4C,0x89,0x31, 0x89,0x79,0x08])                                 # [rcx]=r14;[rcx+8]=edi
    a.raw([0x8B,0x96,0xC8,0x01,0x00,0x00, 0x89,0x51,0x0C])                  # edx=[rsi+0x1C8];[rcx+0xC]=edx
    a.raw([0xFF,0xC0])                                                      # inc eax
    a.raw([0x89,0x05]); a.rip(off_count)                                    # mov [count],eax
    a.label('skip')
    a.raw([0xE9]); a.rel_rva(skip_rva)                                      # jmp HARVEST_SKIP
    return a.finalize()

def verify_encoder():
    """Prove gen_harvest reproduces HARVEST_TEMPLATE byte-for-byte (engine
    jumps zeroed) at the ORIGINAL cave layout: tramp=0x20, oracle=0x10,
    count=0x14, buf=0x80.  cont/skip set so the two E9 disps come out 0."""
    tramp_rva = CAVE_RVA + 0x20
    cont = tramp_rva + 18 + 5          # disp field @18 -> end @23 -> target makes disp 0
    skip = tramp_rva + 73 + 5
    got = gen_harvest(tramp_rva, 0x10, 0x14, 0x80, cont, skip)
    assert got == HARVEST_TEMPLATE, f"encoder mismatch:\n got {got.hex()}\n exp {HARVEST_TEMPLATE.hex()}"
    print("[ok] harvest encoder reproduces HARVEST_TEMPLATE byte-for-byte")

# --- PE helpers (minimal, no pefile needed for writing) --------------------
def u16(b,o): return struct.unpack_from('<H',b,o)[0]
def u32(b,o): return struct.unpack_from('<I',b,o)[0]
def p16(b,o,v): struct.pack_into('<H',b,o,v)
def p32(b,o,v): struct.pack_into('<I',b,o,v)
def p64(b,o,v): struct.pack_into('<Q',b,o,v)

def build_cave():
    cave = bytearray(b"\x00" * SEC_VSIZE)
    cave[OFF_STR_MODULE:OFF_STR_MODULE+13] = b"TradeFix.dll\x00"
    cave[OFF_STR_PROC:OFF_STR_PROC+11]     = b"wrapper_fn\x00"
    stub = gen_resolver(CAVE_RVA + OFF_RESOLVER)
    assert len(stub) <= OFF_HARVEST_TRAMP - OFF_RESOLVER, "stub overflow"
    cave[OFF_RESOLVER:OFF_RESOLVER+len(stub)] = stub
    tramp = gen_harvest(CAVE_RVA+OFF_HARVEST_TRAMP, OFF_ORACLE_MODE, OFF_HARVEST_COUNT,
                        OFF_HARVEST_BUF, HARVEST_CONT, HARVEST_SKIP)
    assert len(tramp) <= OFF_HARVEST_BUF - OFF_HARVEST_TRAMP, "tramp overflow"
    cave[OFF_HARVEST_TRAMP:OFF_HARVEST_TRAMP+len(tramp)] = tramp
    return bytes(cave), len(stub), len(tramp)

def patch(data: bytearray, add_import=False):
    # PE headers
    e_lfanew = u32(data, 0x3C)
    assert data[e_lfanew:e_lfanew+4] == b"PE\x00\x00"
    coff = e_lfanew + 4
    num_sec = u16(data, coff + 2)
    opt = coff + 20
    opt_magic = u16(data, opt)
    assert opt_magic == 0x20B, "not PE32+"
    size_of_image_off = opt + 56
    sec_align = u32(data, opt + 32)
    file_align = u32(data, opt + 36)
    size_of_headers = u32(data, opt + 60)
    opt_size = u16(data, coff + 16)
    sec_table = opt + opt_size

    # verify we can place a new section header without colliding with the
    # first section's raw data (headers must stay within SizeOfHeaders).
    new_hdr = sec_table + num_sec * 40
    first_raw = min(u32(data, sec_table + i*40 + 20) for i in range(num_sec))
    assert new_hdr + 40 <= size_of_headers, "no room in header for a section entry"

    # last section end -> new section VA / raw ptr
    last_va_end = 0; last_raw_end = 0
    for i in range(num_sec):
        s = sec_table + i*40
        va = u32(data, s+12); vs = u32(data, s+8)
        rp = u32(data, s+20); rs = u32(data, s+16)
        last_va_end = max(last_va_end, va+vs)
        last_raw_end = max(last_raw_end, rp+rs)
    def align(x,a): return (x + a - 1) & ~(a-1)
    new_va = align(last_va_end, sec_align)
    assert new_va == CAVE_RVA, f"computed VA 0x{new_va:X} != CAVE_RVA 0x{CAVE_RVA:X}"
    raw_size = align(SEC_VSIZE, file_align)

    # GameCore is Authenticode-signed: the certificate is a trailing overlay at
    # DataDir[4] (a FILE offset, not an RVA), ending at EOF.  Patching the image
    # invalidates the signature and the PE checksum; appending a section AFTER
    # the cert also makes the file malformed (the cert must be last).  So strip
    # the signature outright -- the game loads unsigned DLLs fine (our own DLL
    # is unsigned) -- and reclaim its space for the new section.
    SEC_DIR = opt + 112 + 4*8              # IMAGE_DIRECTORY_ENTRY_SECURITY
    cert_off = u32(data, SEC_DIR); cert_size = u32(data, SEC_DIR + 4)
    if cert_off and cert_size:
        assert cert_off + cert_size == len(data), \
            f"cert not the trailing overlay (0x{cert_off:X}+0x{cert_size:X} != EOF 0x{len(data):X})"
        del data[cert_off:]                # drop the certificate blob
        p32(data, SEC_DIR, 0); p32(data, SEC_DIR + 4, 0)   # mark unsigned
        print(f"stripped Authenticode signature (0x{cert_size:X} bytes at 0x{cert_off:X})")

    new_raw = align(len(data), file_align)      # append at EOF, aligned

    cave, slen, tlen = build_cave()

    # write new section header
    CHAR = 0x60000020  # CODE | EXECUTE | READ
    CHAR |= 0x80000000 # WRITE (cave has runtime-written data slots)
    hdr = bytearray(40)
    hdr[0:8] = SEC_NAME
    p32(hdr, 8,  SEC_VSIZE)     # VirtualSize
    p32(hdr, 12, new_va)        # VirtualAddress
    p32(hdr, 16, raw_size)      # SizeOfRawData
    p32(hdr, 20, new_raw)       # PointerToRawData
    p32(hdr, 36, CHAR)
    data[new_hdr:new_hdr+40] = hdr
    p16(data, coff + 2, num_sec + 1)                 # NumberOfSections
    p32(data, size_of_image_off, align(new_va + SEC_VSIZE, sec_align))  # SizeOfImage

    # append cave raw bytes (pad file to new_raw first)
    if len(data) < new_raw: data += b"\x00" * (new_raw - len(data))
    data += cave
    if len(data) < new_raw + raw_size:
        data += b"\x00" * (new_raw + raw_size - len(data))

    # RVA->file-offset for patching the 3 sites (all in .text: rva-0x1000+0x400)
    def rva_to_off(rva):
        for i in range(num_sec):
            s = sec_table + i*40
            va = u32(data, s+12); vs = u32(data, s+8)
            rp = u32(data, s+20); rs = u32(data, s+16)
            if va <= rva < va + max(vs, rs):
                return rp + (rva - va)
        raise ValueError(f"rva 0x{rva:X} not mapped")

    def patch_e8_e9(site_rva, target_rva, expect0):
        off = rva_to_off(site_rva)
        assert data[off] == expect0, f"@0x{site_rva:X} op {data[off]:02X}!={expect0:02X}"
        disp = target_rva - (site_rva + 5)
        struct.pack_into('<i', data, off+1, disp)

    def patch_jmp5(site_rva, target_rva, expect5):
        off = rva_to_off(site_rva)
        assert bytes(data[off:off+5]) == expect5, f"@0x{site_rva:X} harvest bytes mismatch"
        data[off] = 0xE9
        disp = target_rva - (site_rva + 5)
        struct.pack_into('<i', data, off+1, disp)

    patch_e8_e9(CALL_SINGLE, CAVE_RVA+OFF_RESOLVER, 0xE8)
    patch_e8_e9(CALL_BATCH,  CAVE_RVA+OFF_RESOLVER, 0xE8)
    patch_jmp5(HARVEST_SITE, CAVE_RVA+OFF_HARVEST_TRAMP, bytes([0x41,0x0F,0xB7,0x46,0x34]))

    if add_import:
        # Make the loader auto-load TradeFix.dll by adding it to GameCore's
        # import table (one by-name import of wrapper_fn, just to force the
        # load -- GameCore never calls this IAT slot; the cave stub still finds
        # wrapper_fn itself).  All new structures live in .tfix after the cave
        # data (harvest_buf ends at 0x200).  RVAs are base-relative => final.
        IMP_STR = 0x300; IMP_IBN = 0x310; IMP_ILT = 0x320; IMP_IAT = 0x330; IMP_DESC = 0x340
        tfix = new_raw                                  # .tfix raw file offset
        def wtf(off, b): data[tfix+off:tfix+off+len(b)] = b
        wtf(IMP_STR, b"TradeFix.dll\x00")
        wtf(IMP_IBN, struct.pack('<H', 0) + b"wrapper_fn\x00")   # hint 0 + name
        wtf(IMP_ILT, struct.pack('<QQ', CAVE_RVA + IMP_IBN, 0))  # lookup table + null
        wtf(IMP_IAT, struct.pack('<QQ', CAVE_RVA + IMP_IBN, 0))  # address table + null
        imp_rva = u32(data, opt + 112 + 1*8)            # DataDir[1] (IMPORT) rva
        o = rva_to_off(imp_rva); descs = bytearray()
        while bytes(data[o:o+20]) != b"\x00"*20:        # copy existing descriptors
            descs += data[o:o+20]; o += 20
        new_desc = struct.pack('<IIIII',
            CAVE_RVA + IMP_ILT, 0, 0, CAVE_RVA + IMP_STR, CAVE_RVA + IMP_IAT)
        arr = bytes(descs) + new_desc + b"\x00"*20      # + TradeFix + null terminator
        assert IMP_DESC + len(arr) <= SEC_VSIZE, "import array overflows .tfix"
        wtf(IMP_DESC, arr)
        p32(data, opt + 112 + 1*8,     CAVE_RVA + IMP_DESC)      # repoint IMPORT rva
        p32(data, opt + 112 + 1*8 + 4, len(arr))                # ... and size
        print(f"auto-load: added import TradeFix.dll!wrapper_fn "
              f"({len(descs)//20} existing + 1; import dir -> 0x{CAVE_RVA+IMP_DESC:X} size 0x{len(arr):X})")

    return slen, tlen, new_va, new_raw

def _checksum_at(buf, ck_off):
    """The PE image checksum: 16-bit-word ones'-complement-style sum with the
    CheckSum field taken as 0, folded to 16 bits, plus the file length."""
    tmp = bytearray(buf)
    struct.pack_into('<I', tmp, ck_off, 0)           # field counts as zero
    n = len(tmp)
    words = n // 2
    s = sum(struct.unpack_from('<%dH' % words, tmp, 0))
    if n & 1:
        s += tmp[-1]
    while s >> 16:
        s = (s & 0xffff) + (s >> 16)
    return (s + n) & 0xffffffff

def fix_checksum(data: bytearray):
    """Recompute the PE checksum (stale after any edit) and write it in place."""
    e_lfanew = u32(data, 0x3C)
    ck_off = e_lfanew + 4 + 20 + 64                  # CheckSum @ optionalheader+0x40
    newck = _checksum_at(data, ck_off)
    struct.pack_into('<I', data, ck_off, newck)
    return newck

def replace_core(path, data):
    tmp = tempfile.NamedTemporaryFile(dir=Path(path).parent, delete=False)
    pending = Path(tmp.name)
    try:
        with tmp:
            tmp.write(data)
            tmp.flush()
            os.fsync(tmp.fileno())
        os.replace(pending, path)
    finally:
        pending.unlink(missing_ok=True)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("dll")
    ap.add_argument("-o","--out", help="write patched copy here (default <dll>.patched)")
    ap.add_argument("--in-place", action="store_true",
                    help="back up to <dll>.orig (once) then overwrite <dll>")
    ap.add_argument("--auto-load", action="store_true",
                    help="also add an import of TradeFix.dll so the loader auto-loads it "
                         "(no injector). Requires TradeFix.dll on the DLL search path, "
                         "e.g. next to GameCore; a missing DLL then blocks game launch.")
    ap.add_argument("--restore", action="store_true",
                    help="restore <dll> from its <dll>.orig backup and exit")
    a = ap.parse_args()

    if sum((bool(a.out),a.in_place,a.restore)) > 1:
        ap.error("Choose one of --in-place, --restore or --out")
    if a.restore:
        bak = a.dll + ".orig"
        if not os.path.exists(bak):
            print(f"no backup {bak}"); sys.exit(1)
        data = Path(bak).read_bytes()
        if hashlib.sha256(data).hexdigest() != BUILD_SHA:
            sys.exit("ERROR: wrong backup version. Verify game files in Steam.")
        current = hashlib.sha256(Path(a.dll).read_bytes()).hexdigest()
        if current == BUILD_SHA:
            print("Already original. No change.")
            return
        if current != PATCHED_SHA:
            sys.exit("ERROR: unrecognized installation. Verify game files in Steam.")
        replace_core(a.dll, data)
        print(f"restored {a.dll} from {bak} (sha {hashlib.sha256(data).hexdigest()[:16]}...)")
        return

    verify_encoder()
    raw = bytearray(open(a.dll,"rb").read())
    sha = hashlib.sha256(raw).hexdigest()
    print(f"input sha256 {sha}")
    if sha != BUILD_SHA:
        if b".tfix" in bytes(raw[:0x1000]):
            print("ERROR: this file already has a .tfix section (already patched). "
                  "Use --restore first, or patch the .orig backup.")
            sys.exit(1)
        sys.exit("ERROR: unsupported GameCore SHA-256. No change.")
    if a.in_place and a.auto_load:
        ap.error("The release installer only supports the Steam launcher in-place")
    if a.out and Path(a.out).resolve() in (Path(a.dll).resolve(),Path(a.dll+'.orig').resolve()):
        ap.error("Output must not replace the input or backup")
    slen, tlen, nva, nraw = patch(raw, add_import=a.auto_load)
    newck = fix_checksum(raw)
    print(f"stub={slen}B tramp={tlen}B  new section .tfix VA=0x{nva:X} rawptr=0x{nraw:X}")
    print(f"PE checksum fixed -> 0x{newck:X}; final size 0x{len(raw):X}")

    if a.in_place:
        if hashlib.sha256(raw).hexdigest() != PATCHED_SHA:
            sys.exit("ERROR: unexpected patched output. No change.")
        bak = a.dll + ".orig"
        if not os.path.exists(bak):
            import shutil; shutil.copy2(a.dll, bak)
            print(f"backed up original -> {bak}")
        if hashlib.sha256(Path(bak).read_bytes()).hexdigest() != BUILD_SHA:
            sys.exit("ERROR: existing .orig backup does not match the supported build. No change.")
        replace_core(a.dll, raw)
        print(f"patched in place: {a.dll} ({len(raw)} bytes)")
    else:
        out = a.out or (a.dll + ".patched")
        open(out,"wb").write(raw)
        print(f"wrote {out} ({len(raw)} bytes)")

if __name__ == "__main__":
    main()
