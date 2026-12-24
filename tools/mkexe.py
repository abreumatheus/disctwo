"""ELF (already objcopy'd to raw binary) -> PS-EXE."""
import struct,sys
raw=open(sys.argv[1],'rb').read(); raw+=b'\0'*(-len(raw)%2048); entry=int(sys.argv[3],16)&0xffffffff
h=bytearray(2048); h[0:8]=b'PS-X EXE'; struct.pack_into('<II',h,0x10,entry,0); struct.pack_into('<II',h,0x18,0x80010000,len(raw)); struct.pack_into('<II',h,0x30,0x801ffff0,0)
h[0x4c:0x4c+20]=b'decode benchmark ps1'
open(sys.argv[2],'wb').write(h+raw)
