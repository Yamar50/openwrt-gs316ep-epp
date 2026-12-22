/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Yamar50/a.b.c.
 * Read the current root iss.conf only. No mounting, recovery or writes.
 * Strict subset of the big-endian JFFS2 files seen on GS316EP.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#define SECTOR 65536u
#define AREA (16u*SECTOR)
#define MAXCFG (4u*SECTOR)
#define CHECK(c) do { if (!(c)) return 0; } while (0)

typedef unsigned char byte;
static byte flash[AREA], cfg[MAXCFG + 1];
static size_t length;

static uint32_t be(const byte *p)
{
    return ((uint32_t)p[0]<<24) | ((uint32_t)p[1]<<16) | (p[2]<<8) | p[3];
}

static uint32_t crc(const byte *p, size_t n)
{
    return (uint32_t)crc32(0xffffffffu,p,(uInt)n)^0xffffffffu;
}

static int order(const void *a, const void *b)
{
    uint32_t x=be(*(const byte *const *)a+16), y=be(*(const byte *const *)b+16);
    return (x>y)-(x<y);
}

static int config(void)
{
    const byte *parts[256];
    uint32_t ino=0, latest=0;
    unsigned used=0;
    for (unsigned pass=0;pass<2;pass++) {
        for (unsigned base=0;base<AREA;base+=SECTOR) {
            unsigned stop=base+SECTOR;
            for (unsigned i=base;i+12<=stop;) {
                const byte *p=flash+i;
                uint32_t tag=be(p);
                if (tag==0 || tag==0xffffffffu) { i+=4; continue; }
                uint32_t n=be(p+4);
                CHECK((tag>>16)==0x1985 && n>=12 && n<=stop-i);
                i+=(n+3)&~3u;
                byte h[8];
                memcpy(h,p,8);
                h[2]|=0x20;
                CHECK(crc(h,8)==be(p+8));
                switch (tag&0xffffu) {
                case 3: case 0x2003: case 0xc001: case 0xc002:
                    break;
                case 0xe001:
                    if (pass) break;
                    CHECK(n>=40 && n==40u+p[28] && crc(p,32)==be(p+32));
                    CHECK(crc(p+40,p[28])==be(p+36));
                    if (be(p+12)==1 && p[28]==8 && !memcmp(p+40,"iss.conf",8)) {
                        uint32_t v=be(p+16);
                        CHECK(v!=latest);
                        if (v>latest) { latest=v; ino=be(p+20); }
                    }
                    break;
                case 0xe002:
                    CHECK(n>=68 && crc(p,60)==be(p+64));
                    if (pass && be(p+12)==ino) {
                        CHECK(used<sizeof(parts)/sizeof(*parts));
                        parts[used++]=p;
                    }
                    break;
                default: return 0;
                }
            }
        }
        CHECK(ino>1);
    }
    CHECK(used>0);
    qsort(parts,used,sizeof(*parts),order);
    for (unsigned j=0;j<used;j++) {
        const byte *p=parts[j];
        uint32_t n=be(p+4)-68, size=be(p+52);
        CHECK(!j || be(p+16)>be(parts[j-1]+16));
        CHECK((be(p+20)&0170000)==0100000 && n==be(p+48) && crc(p+68,n)==be(p+60));
        CHECK(size && size<=4096 && length+size<=MAXCFG);
        CHECK(be(p+44)==length && be(p+28)==length+size);
        if (p[56]==6) {
            uLong src=n;
            uLongf out=size;
            CHECK(uncompress2(cfg+length,&out,p+68,&src)==Z_OK && out==size && src==n);
        } else {
            CHECK(p[56]==0 && size==n);
            memcpy(cfg+length,p+68,n);
        }
        length+=size;
    }
    return length>102;
}
