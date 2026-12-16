#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Construct the OEM Web upload file from the fresh rt-loader uImage and rootfs."""
import hashlib
from pathlib import Path
import struct
import sys
from zlib import crc32

VERSION='9.0.4.0'
SPLIT=4<<20
def require(x,msg):
    if not x:
        raise ValueError(msg)

def package(raw,fs):
    board=b'GS316EP'.ljust(16,b'\0')
    require(len(raw)>SPLIT and len(fs)>=48,'short input')
    magic,hcrc,_,size,load,entry,checksum=struct.unpack_from('>7I',raw)
    end=size+64
    require(magic==0x27051956 and raw[28:32]==bytes((5,5,2,0)), 'Linux MIPS image')
    require(load==entry==0x80100000 and raw[32:64]==board+bytes(16),'rt-loader target')
    require(1024<end<SPLIT and raw[SPLIT:SPLIT+4]==b'hsqs','base root offset')
    require(not raw[end:SPLIT].strip(b'\0'),'kernel padding')
    require(hcrc==crc32(raw[:4]+bytes(4)+raw[8:64]),'base header CRC')
    require(checksum==crc32(raw[64:end]),'base kernel CRC')
    require(fs[:4]==b'hsqs' and len(fs)==struct.unpack_from('<Q',fs,40)[0] and len(fs)<7<<20,'rootfs size')
    payload=raw[64:SPLIT]+fs
    header=bytearray(raw[:32]+bytes(32))
    for off,value in [(4,0),(12,len(payload)),(24,crc32(payload))]:
        struct.pack_into('>I',header,off,value)
    struct.pack_into('>I',header,4,crc32(header))
    outer=crc32(payload,crc32(header)) ^ 0xffffffff
    return bytes(header[:32])+board+struct.pack('>II8s',outer,len(payload)+64,VERSION.encode())+payload

if __name__=='__main__':
    data=package(Path(sys.argv[1]).read_bytes(), Path(sys.argv[2]).read_bytes())
    path=Path(f'GS316-DHCP-{VERSION}.image')
    path.write_bytes(data)
    print(hashlib.sha256(data).hexdigest(),path,sep='  ')
