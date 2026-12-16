/* SPDX-License-Identifier: GPL-2.0-only */
/* Served from its own document root, with no ubus or LuCI handler. */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <crypt.h>

#ifndef ROOT
#define ROOT ""
#endif
#define SHADOW ROOT "/etc/shadow"
#define RPC ROOT "/etc/config/rpcd"
#define TOKEN ROOT "/tmp/.setup-token"
static const char *env(const char *p) { const char *s=getenv(p); return s?s:""; }
static void page(int status, const char *text, const char *token)
{
    printf("Status: %d %s\r\nContent-Type: text/html; charset=utf-8\r\nCache-Control: no-store\r\n"
           "Content-Security-Policy: default-src 'none'; style-src 'unsafe-inline'; base-uri 'none'; form-action 'self'; frame-ancestors 'none'\r\n"
           "Referrer-Policy: no-referrer\r\nX-Content-Type-Options: nosniff\r\n\r\n",
           status,status==200?"OK":"Error");
    printf("<!doctype html><html lang=ja><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'>"
           "<title>GS316EP/EPP | OpenWrt</title><style>body{margin:10vh auto;max-width:26em;padding:16px;"
           "font:16px/1.6 system-ui;color:#163047}input,button{box-sizing:border-box;width:100%%;font-size:1em;"
           "padding:.55em;margin:.3em 0 1em;border:1px solid #708998;border-radius:5px}button{background:#006489;color:white}"
           "</style><main><b>OpenWrt · GS316EP/EPP</b><h2>初回パスワード設定</h2><p>%s</p>",text);
    if(token)
        printf("<form method=post action='/cgi-bin/luci'><input type=hidden name=t value='%s'>"
               "<label>root の初期パスワード<input required type=password name=a autocomplete=current-password></label>"
               "<label>新しいパスワード（12文字以上）<input required type=password name=b minlength=12 maxlength=128 autocomplete=new-password></label>"
               "<label>新しいパスワードの確認<input required type=password name=c minlength=12 maxlength=128 autocomplete=new-password></label>"
               "<button>ログインして変更する</button></form>",token);
    else puts("<a href='/cgi-bin/luci'>LuCI を開く</a>");
    puts("</main></html>");
    exit(0);
}
static void fail(void) { page(503,"保存できませんでした。画面を再読み込みしてください。",NULL); }
static int hexval(int c) {
    if (c>='0' && c<='9') return c-'0';
    if (c>='a' && c<='f') return c-'a'+10;
    if (c>='A' && c<='F') return c-'A'+10;
    return -1;
}
static char *field(char **pos,char k) {
    char *p=strsep(pos,"&");
    if (!p || p[0]!=k || p[1]!='=') return NULL;
    p+=2;
    char *out=p;
    for(char *q=p;*q;q++) {
        unsigned char c=*q;
        if(c=='%') {
            int x=hexval(q[1]);
            if(x<0 || hexval(q[2])<0) return NULL;
            c=16*x+hexval(q[2]); q+=2;
        } else if(c=='+') c=' ';
        if(c<32 || c==127) return NULL;
        *out++=c;
    }
    *out=0;return p;
}
static void replace(const char *path,const char *data) {
    char tmp[256];
    if(snprintf(tmp,sizeof tmp,"%s.XXXXXX",path)>=(int)sizeof tmp) fail();
    int fd=mkstemp(tmp);
    if(fd<0) fail();
    if(write(fd,data,strlen(data))!=(ssize_t)strlen(data) || fsync(fd) || close(fd) || rename(tmp,path)) {
        unlink(tmp);fail();
    }
}
int main(void)
{
    umask(077);
    int lock=open(ROOT "/tmp/.first-lock",O_CREAT|O_RDWR|O_NOFOLLOW,0600);
    if(lock<0 || flock(lock,LOCK_EX|LOCK_NB)) fail();
    char buf[4096],token[64],shadow[8192],out[8704];
    FILE *f=fopen(SHADOW,"r");
    if(!f) fail();
    size_t size=fread(shadow,1,sizeof(shadow)-1,f);
    if(!size || !feof(f) || fclose(f)) fail();
    shadow[size]=0;
    if(strncmp(shadow,"root:!:",7))
        page(409,"初期設定は完了しています。数秒後に LuCI を開いてください。",NULL);
    f=fopen(TOKEN,"r");
    if(!f || !fgets(token,sizeof token,f) || fclose(f)) fail();
    token[strcspn(token,"\n")]=0;
    static const char uuid_chars[] = "0123456789abcdef-";
    if(strlen(token)!=36 || strspn(token,uuid_chars)!=36) fail();
    if(!strcmp(env("REQUEST_METHOD"),"GET"))
        page(200,"隔離LANで管理者パスワードを変更してください。",token);
    char *end;
    long len=strtol(env("CONTENT_LENGTH"),&end,10);
    if(strcmp(env("REQUEST_METHOD"),"POST") || strcmp(env("CONTENT_TYPE"),"application/x-www-form-urlencoded") ||
       *end || len<=0 || len>=(long)sizeof buf || fread(buf,1,len,stdin)!=(size_t)len || memchr(buf,0,len))
        page(400,"リクエストを確認してください。",NULL);
    buf[len]=0;
    char *pos=buf,*t=field(&pos,'t'),*a=field(&pos,'a'),*b=field(&pos,'b'),*c=field(&pos,'c');
    if(!t || !a || !b || !c || pos || strcmp(t,token) || strcmp(a,"password"))
        page(403,"初期パスワードを確認し、画面を再読み込みしてください。",NULL);
    size_t count=0;
    for (unsigned char *p=(unsigned char *)b;*p;p++) count+=(*p&0xc0)!=0x80;
    if(count<12 || strlen(b)>256 || strcmp(b,c) || !strcmp(b,a))
        page(400,"新しいパスワードの長さと確認入力を確認してください。",token);
    unsigned char rnd[16];
    int fd=open("/dev/urandom",O_RDONLY);
    if(fd<0 || read(fd,rnd,sizeof rnd)!=sizeof rnd) fail();
    close(fd);
    char salt[21]="$6$";
    for(int i=0;i<16;i++) salt[i+3]="./0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz"[rnd[i]&63];
    salt[19]='$';
    char *h=crypt(b,salt);
    if(!h || strncmp(h,salt,20) || strlen(h)!=106) fail();
    if(snprintf(out,sizeof out,"root:%s%s",h,shadow+6)>=(int)sizeof out) fail();
    /* Only the final shadow rename enables administration. The account is
       locked if power fails after the RPC policy has been staged. */
    replace(RPC,"config rpcd\n\toption socket '/var/run/ubus/ubus.sock'\n\toption timeout '30'\n\n"
                "config login\n\toption username 'root'\n\toption password '$p$root'\n\tlist read '*'\n\tlist write '*'\n");
    sync();
    replace(SHADOW,out);
    sync();
    unlink(TOKEN);
    page(200,"パスワードを変更しました。数秒後に root と新しいパスワードでログインしてください。",NULL);
}
