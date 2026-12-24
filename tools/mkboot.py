"""Make a bootable PlayStation disc image: mkboot.py player.exe LICENSE.TXT out licence.dat  ->  out.bin, out.cue
The console boots from Mode 2 (XA) sectors, so wrap a normal ISO 9660 image in those, with their checksums."""
import functools, os, struct, subprocess, sys, tempfile

exe, texts, out, licence = sys.argv[1:]
with tempfile.TemporaryDirectory() as d:
    root = d + '/root'; os.mkdir(root)
    open(root + '/SYSTEM.CNF', 'wb').write(b'BOOT = cdrom:\\DISCTWO.EXE;1\r\nTCB = 4\r\nEVENT = 10\r\nSTACK = 801FFFF0\r\n')
    open(root + '/DISCTWO.EXE', 'wb').write(open(exe, 'rb').read())
    open(root + '/LICENSE.TXT', 'wb').write(open(texts, 'rb').read())
    subprocess.run(['xorriso', '-as', 'mkisofs', '-quiet', '-iso-level', '1', '-sysid', 'PLAYSTATION', '-V', 'DISCTWO', '-o', d + '/iso', root], check=True)
    iso = bytearray(open(d + '/iso', 'rb').read())
iso[16 * 2048 + 1024:16 * 2048 + 1032] = b'CD-XA001'

edc_table = []
for i in range(256):
    for _ in range(8): i = i >> 1 ^ (0xd8018001 if i & 1 else 0)
    edc_table.append(i)
gf2 = [(i << 1 ^ (0x11d if i & 128 else 0)) & 255 for i in range(256)]              # times 2 in GF(256)
gf_div3 = [0] * 256
for i in range(256): gf_div3[i ^ gf2[i]] = i

def parity(s, majors, minors, major_step, minor_step, at):
    size = majors * minors
    for major in range(majors):
        i, a, b = (major >> 1) * major_step + (major & 1), 0, 0
        for _ in range(minors):
            v = s[12 + i]; i = (i + minor_step) % size
            a = gf2[a ^ v]; b ^= v
        a = gf_div3[gf2[a] ^ b]
        s[at + major], s[at + major + majors] = a, a ^ b

@functools.lru_cache                    # nearly all of them are the same empty one
def body(data):
    s = bytearray(b'\0' + b'\xff' * 10 + b'\0' + b'\0\0\0\0' + b'\0\0\x08\0' * 2 + data)      # the address counts as 0 in the checksums
    edc = 0
    for v in s[16:]: edc = edc >> 8 ^ edc_table[(edc ^ v) & 255]
    s += struct.pack('<I', edc) + bytes(276)
    parity(s, 86, 24, 2, 86, 2076)
    parity(s, 52, 43, 86, 88, 2248)
    return bytes(s)

def sector(n, data):
    s = bytearray(body(data)); n += 150
    s[12:16] = bytes(int(str(v), 16) for v in (n // 4500, n // 75 % 60, n % 75)) + b'\2'
    return s

lic = open(licence, 'rb').read()        # the start of the disc: 12 sectors of 2336 bytes, the data after 8 bytes each
assert len(lic) == 12 * 2336 and lic[4 * 2336 + 8:].startswith(b'          Licensed  by'), 'not a licence file'
for i in range(12): iso[i * 2048:(i + 1) * 2048] = lic[i * 2336 + 8:i * 2336 + 2056]
iso += bytes(8192 * 2048)               # on a very short disc the laser can run past the end
with open(out + '.bin', 'wb') as f:
    for i in range(0, len(iso), 2048): f.write(sector(i // 2048, bytes(iso[i:i + 2048])))
open(out + '.cue', 'w').write('FILE "%s.bin" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n' % os.path.basename(out))
