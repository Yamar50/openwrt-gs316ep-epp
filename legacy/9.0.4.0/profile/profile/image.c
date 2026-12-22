// SPDX-License-Identifier: MIT
// Create regular files only. Authorization (usign or pinned OEM digest) is
// checked by platform.sh before a split and before opening any MTD for update.
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>

enum { KERNEL = 4<<20, ROOT = 7<<20, LIMIT = KERNEL+ROOT, SIG = 101 };
static const char board[16]="GS316EP";
static uint32_t be(const unsigned char *p) {
    return (uint32_t)p[0]<<24 | (uint32_t)p[1]<<16 | (uint32_t)p[2]<<8 | p[3];
}
static int write_file(const char *path,const unsigned char *buf,size_t n) {
    FILE *f=fopen(path,"wbx");
    if (!f) return 0;
    int ok=fwrite(buf,1,n,f)==n;
    return !fclose(f) && ok;
}
static int valid_version(const unsigned char *v) {
    return !memcmp(v,"9.0.",4) && v[4]>='0' && v[4]<='9' && v[5]=='.' &&
           v[6]>='0' && v[6]<='9' && !v[7];
}
int main(int argc, char **argv) {
    if (argc!=5) return 2;
    int extract=!strcmp(argv[1],"extract"), upgrade=!strcmp(argv[2],"upgrade");
    if ((!extract && strcmp(argv[1],"split")) || (!upgrade && strcmp(argv[2],"stock")) ||
        strlen(argv[3])!=7 || !valid_version((const unsigned char *)argv[3])) return 2;
    struct stat st;
    int fd=open(argv[4],O_RDONLY|O_NOFOLLOW|O_NONBLOCK);
    if (fd<0 || fstat(fd,&st) || !S_ISREG(st.st_mode) ||
        st.st_size<=KERNEL+96+SIG || st.st_size>LIMIT+SIG) return 3;
    size_t n=st.st_size, raw=n-(upgrade && extract ? SIG : 0);
    unsigned char *b=malloc(LIMIT+SIG);
    FILE *f=fdopen(fd,"rb");
    if (!b || !f || raw>LIMIT || fread(b,1,n,f)!=n || fgetc(f)!=EOF || ferror(f) || fclose(f)) return 3;
    if (be(b)!=0x27051956 || be(b+12)!=raw-64 || be(b+52)!=raw ||
        memcmp(b+32,board,sizeof board) || be(b+28)!=(upgrade ? 0x05050200 : 0x05050201)) return 4;
    if (upgrade) {
        if (!valid_version(b+56) || memcmp(b+56,argv[3],7)<=0 ||
            be(b+16)!=0x80100000 || be(b+20)!=0x80100000 || memcmp(b+KERNEL,"hsqs",4)) return 4;
        for (int i=0; i<8; ++i)
            if (b[KERNEL+40+i]!=(unsigned char)(((uint64_t)raw-KERNEL)>>(8*i))) return 4;
        if (extract) {
            for (size_t i=raw;i<n-1;i++)
                if (!b[i] || !strchr("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789+/=",b[i])) return 5;
            if (b[n-1]!='\n' || !write_file("signature",b+raw,SIG)) return 5;
        }
    } else if (memcmp(b+56,"2.0.0.5",8) || raw!=8712642) return 4;
    if (extract) {
        if (!write_file("payload",b,raw)) return 6;
    } else {
        memset(b+raw,255,LIMIT-raw);
        if (!write_file("new-k",b,KERNEL) || !write_file("new-r",b+KERNEL,ROOT)) return 6;
    }
    puts((char *)b+56);
    free(b);
    return 0;
}
