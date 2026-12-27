"""Validate the exact ELF header, executable ranges and Multiboot2 header."""
from pathlib import Path
import struct, sys
b=Path(sys.argv[1]).read_bytes()
assert b[:6]==b'\x7fELF\x02\x01', 'ELF64 little-endian required'
assert struct.unpack_from('<HH',b,16)==(2,62), 'ET_EXEC AMD64 required'
entry,phoff,shoff=struct.unpack_from('<QQQ',b,24)
ehsize,phentsize,phnum=struct.unpack_from('<HHH',b,52)
assert phentsize==56 and phnum>0
loads=[]
for i in range(phnum):
    kind,flags,offset,vaddr,paddr,filesz,memsz,align=struct.unpack_from('<IIQQQQQQ',b,phoff+i*phentsize)
    if kind==1:
        assert paddr==vaddr and 0x100000<=paddr and paddr+memsz<=0x40000000
        assert filesz<=memsz and offset+filesz<=len(b)
        assert not (flags&2 and flags&1), 'RWX segment'
        loads.append((flags,offset,vaddr,filesz,memsz))
assert any(flags&1 and vaddr<=entry<vaddr+filesz for flags,off,vaddr,filesz,memsz in loads)
magic=struct.pack('<I',0xE85250D6)
offset=next(i for i in range(0,min(len(b),32768)-16,8) if b[i:i+4]==magic)
m,arch,length,checksum=struct.unpack_from('<4I',b,offset)
assert arch==0 and (m+arch+length+checksum)&0xffffffff==0
assert length>=24 and offset+length<=32768
assert any(o<=offset and offset+length<=o+f for _,o,_,f,_ in loads)
pos=offset+16;end=False
while pos<offset+length:
    kind,flags,size=struct.unpack_from('<HHI',b,pos)
    assert size>=8 and pos+size<=offset+length
    if kind==0:
        assert size==8 and pos+8==offset+length
        end=True;break
    pos+=(size+7)&~7
assert end,'multiboot2 terminator'
print(f'PASS: AMD64 ELF entry {entry:#x}, multiboot2 offset {offset:#x}, {len(loads)} load segments')
