#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""mkboard2.py IMAGE_DIR OUT : pack Xiaomi's bdwlan files into an ath10k board-2.bin for chip 0x140.
Board id 0xff gets bdf_ipa.bin (this phone, see below), .bXX is id 0xXX, .XXX is id 0xXXX."""
import struct,sys,pathlib,re
src=pathlib.Path(sys.argv[1]); pad=lambda b:b+b'm'*(-len(b)%4)
ie=lambda t,d:struct.pack('<II',t,len(d))+pad(d)
out=pad(b'QCA-ATH10K-BOARD\0'); names=[]
for f in sorted(src.glob('bdwlan.*')):
    e=f.suffix[1:]
    if e=='bin':
        # Xiaomi's cnss-daemon: hardware 3.19.0 (androidboot.hwversion) is an "IPA board" and gets
        # bdf_ipa.bin. bdwlan.bin is for other hardware and makes the PMIC cut the power.
        i=0xff; f=src/'bdf_ipa.bin'
    elif re.fullmatch(r'b[0-9a-f]{2}',e): i=int(e[1:],16)
    elif re.fullmatch(r'[0-9a-f]{3}',e): i=int(e,16)
    else: print('skip',f.name); continue
    n=f'bus=snoc,qmi-board-id={i:x},qmi-chip-id=140'; names.append(n)
    out+=ie(0,ie(0,n.encode())+ie(1,f.read_bytes()))
assert len(names)==len(set(names)); pathlib.Path(sys.argv[2]).write_bytes(out); print(len(names),'boards',len(out),'bytes')
