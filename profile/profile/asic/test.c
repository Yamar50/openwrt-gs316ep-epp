// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdint.h>
#include <errno.h>
#include <stdbool.h>
#include <string.h>
#include <stdio.h>
typedef uint64_t u64;
typedef uint32_t u32;
typedef uint16_t u16;
typedef uint8_t u8;
#define BIT(n) (1U<<(n))
#define BIT_ULL(n) (1ULL<<(n))
enum otto_table_id { RTL8380_TBL_ROUTING, RTL8380_TBL_L2_UC, RTL8380_TBL_IACL };
struct otto_dsa_priv;
struct ops { u32 (*l2_hash_key)(struct otto_dsa_priv *,u64); };
struct otto_dsa_priv { int map; int pie_use_bm[256]; const struct ops *r; };
static u32 tbl[3][8192][18], snapshot[3][8192][18];
static int written,fail,corrupt,lookup,tmpl=136,drop_lookup,stuck_enabled;
static int find_first_bit(int *map, int n) {for(int i=0;i<n;i++)if(map[i])return i;return n;}
static void bitmap_set(int *b,int i,int n) {while(n--)b[i++]=1;}
static void bitmap_clear(int *b,int i,int n) {while(n--)b[i++]=0;}
static int memchr_inv(const void *s,int v,int len) {
 const u8 *p=s; for(int i=0;i<len;i++)if(p[i]!=v)return 1;
 return 0;
}
static u32 hashkey(struct otto_dsa_priv *p,u64 key) { assert(p);return ((key>>12)&2047); }
static int no_mirror;
static int odd_slots=0x118;
static int regmap_read(int map,int reg,u32 *v) { *v=reg==0x6100?lookup:reg==0x610c?odd_slots:tmpl;return map;}
static int regmap_update_bits(int map,int reg,int mask,int value) {
 assert((mask==1 || mask==3) && reg==0x6100);
 if((value && !drop_lookup) || (!value && !stuck_enabled))
     lookup=(lookup&~mask)|value;
 return map;
}
static int otto_table_read_bytes(int t,int n,void *v,int offset,int len) {
 assert(!offset && t<3 && n>=0 && n<8192);
 memcpy(v,tbl[t][n],len);return 0;
}
static int otto_table_write_bytes(int t,int n,const void *v,int len) {
 assert(!(lookup&1));
 if(t==2 && n>=128)assert(!(lookup&2));
 assert((t==0 && n>=480 && n<=511 && len==8) ||
        (t==1 && n>=0 && n<8192 && len==12) ||
        (t==2 && ((n>=96 && n<=127) || (n>=160 && n<=255)) && len==72));
 written++;
 if(fail==written)return -EIO;
 memcpy(tbl[t][n],v,len);
 if(t==2 && n>=160 && n<224 && !(n&1) && !no_mirror)
    tbl[t][n+1][14]=(tbl[t][n+1][14]&~BIT(29))|(tbl[t][n][14]&BIT(29));
 if(corrupt==written)tbl[t][n][0]^=1<<17;
 return 0;
}
#define __ro_after_init
#include "ep1_hw.h"

static struct ops ops={hashkey};
static struct otto_dsa_priv sw={.r=&ops};
static struct ep_hw h;
static struct ep_path paths[EP_CAP];
static void learn(int vid,int port,u64 mac) {
 u64 seed=(mac<<12)|vid;
 u32 *r=tbl[1][hashkey(&sw,seed)*4+1];
 r[0]=EP_AGE|(port<<12);r[1]=seed>>32;r[2]=seed;
}
static void reset(void) {
 memset(tbl,0,sizeof(tbl));memset(&h,0,sizeof(h));
 memset(sw.pie_use_bm,0,sizeof(sw.pie_use_bm));
 written=fail=corrupt=drop_lookup=stuck_enabled=0;lookup=4;tmpl=136;
 for(int i=0;i<EP_CAP;i++){
  unsigned side=i&1;
  paths[i]=(struct ep_path){.key={0xc6120a02U+side*256+i/2,0xc6120b02U-side*256+i/2,310+side,311-side,1},
     .via=0xc6120b02U-side*256,.mac=0x02316e010014ULL-side,.ingress=9+side,.egress=10-side};
  learn(311-side,10-side,paths[i].mac);
 }
 memcpy(snapshot,tbl,sizeof(tbl));
}
static void clean(void) {
 assert(!ep_restore(&sw,&h));assert(!h.live && !h.reserved);
 assert(find_first_bit(sw.pie_use_bm,256)==256);
 assert(lookup==4 && !memcmp(snapshot,tbl,sizeof(tbl)));
}
static void occupied_or_enabled(void) {
 /* Real EP1 cold boot: all twelve lookup blocks enabled, rows vacant. */
 for (int before=0xffe; before<=0xfff; before++) {
  for (int n=0;n<=6;n++) {
   reset();lookup=before;fail=n;
   int rc=ep_program(&sw,&h,paths,2);
   if(n)assert(rc<0 && !h.live);
   else assert(!rc && h.live && lookup==0xfff && ep_intact(&sw,&h));
   assert(!ep_restore(&sw,&h) && !h.reserved && !h.live);
   assert(lookup==before && !memcmp(snapshot,tbl,sizeof(tbl)));
   assert(find_first_bit(sw.pie_use_bm,256)==256);
  }
 }
 for(int row=0;row<128;row++) {
  reset();lookup=0xfff;tbl[2][row][14]=BIT(31);
  assert(ep_program(&sw,&h,paths,2)==-EBUSY && !written && !h.reserved);
  assert(lookup==0xfff && tbl[2][row][14]==BIT(31));
  reset();lookup=0xfff;sw.pie_use_bm[row]=1;
  assert(ep_program(&sw,&h,paths,2)==-EBUSY && !written && !h.reserved);
  assert(lookup==0xfff && sw.pie_use_bm[row]);
 }
 reset();lookup=0xfff;stuck_enabled=1;
 assert(ep_program(&sw,&h,paths,2)<0 && h.reserved && !written);
 assert(ep_restore(&sw,&h)<0 && !written);
 stuck_enabled=0;assert(!ep_restore(&sw,&h) && lookup==0xfff);
 reset();lookup=0xfff;assert(!ep_program(&sw,&h,paths,2));
 stuck_enabled=1;int w=written;
 assert(ep_restore(&sw,&h)<0 && h.reserved && written==w);
 stuck_enabled=0;fail=w+1;
 assert(ep_restore(&sw,&h)<0 && h.reserved && lookup==0xffe);
 drop_lookup=1;
 assert(ep_restore(&sw,&h)<0 && h.reserved && lookup==0xffe);
 drop_lookup=0;
 assert(!ep_restore(&sw,&h) && !h.reserved && lookup==0xfff);
 assert(!memcmp(snapshot,tbl,sizeof(tbl)));
 puts("PASS EP1 boot 0xfff, initial disabled, all 128 row and bitmap collisions, failure and restore retries");
}
static void vlan_matrix(void) {
 reset();
 u32 r[18];
 struct ep_key k=paths[0].key;
 for (int vid=1;vid<=4094;vid++) {
  k.in_vid=vid;
  k.out_vid=vid==4094?1:vid+1;
  for (int port=0;port<15;port++) {
   assert(!ep_encode(r,&k,port,423));
   assert(r[4]>>16==(u32)vid && (r[6]>>16)==(u32)port);
  }
  k.out_vid=k.in_vid;
  assert(ep_encode(r,&k,1,423)<0);
 }
 k.in_vid=0;k.out_vid=1;assert(ep_encode(r,&k,2,423)<0);
 k.in_vid=4095;assert(ep_encode(r,&k,2,423)<0);
 k.in_vid=37;assert(ep_encode(r,&k,26,423)<0);
 k.out_vid=4095;assert(ep_encode(r,&k,2,423)<0);
 struct ep_path cycle[3]={};
 const int vids[]={1,4037,203}, ports[]={14,0,6};
 for (int i=0;i<3;i++) {
  int j=(i+1)%3;
  cycle[i]=(struct ep_path){
    .key={0xc6120002U+i,0xc6120002U+j,vids[i],vids[j],6},
    .via=0xc6120002U+j,.mac=0x02316e0100e0ULL+j,.source=0x02316e0100e0ULL+i,
    .ingress=ports[i],.egress=ports[j]};
  learn(vids[j],ports[j],cycle[i].mac);
  assert(ep_locate(&sw,&h,cycle[i].mac,vids[j])==ports[j]);
  assert(ep_locate(&sw,&h,cycle[i].mac,vids[i])<0);
 }
 memcpy(snapshot,tbl,sizeof(tbl));
 assert(!ep_program(&sw,&h,cycle,3) && h.n==3 && h.adj==3);
 for (int i=0;i<3;i++) {
  assert(ep_locate(&sw,&h,cycle[i].source,vids[i])==ports[i]);
  assert((tbl[2][127-i][4]>>16)==(u32)vids[i] && tbl[2][127-i][6]>>16==(u32)ports[i]);
 }
 clean();
 puts("PASS 4094 VLAN IDs x 15 access ports, 3-VLAN cycle, learned FDB, mismatched RVID, invalid IDs and ports");
}
static void dual_test(void)
{
 for(int i=0;i<=256;i++) {
  reset();
  struct ep_key *k=&paths[1].key;
  k->v6=true;k->src6[0]=0xfd31006e;k->dst6[0]=0x20010db8;
  k->proto=6;k->sport=43117;k->dport=43118;
  if(i<256) {
    sw.pie_use_bm[i]=1;
    assert(ep_program(&sw,&h,paths,2)==-EBUSY && !written);
    sw.pie_use_bm[i]=0;tbl[2][i][7]=1;
    assert(ep_program(&sw,&h,paths,2)==-EBUSY && !written);
    continue;
  }
  for(int fault=0;fault<=6;fault++) {
    written=0;fail=fault;
    int rc=ep_program(&sw,&h,paths,2);
    if(fault) assert(rc<0 && !h.live);
    else {
     assert(!rc && ep_intact(&sw,&h) && lookup==7);
     u32 *r=tbl[2][254];
     assert(r[2]==0x20010db8 && r[0]==(6<<16) && r[1]==((43117U<<16)|43118));
     assert(r[8]==0xffffffff && r[6]==((10<<16)|BIT(14)|(3<<8)|1));
     assert(tbl[2][127][0]==paths[0].key.dst);
    }
    clean();
    assert(find_first_bit(sw.pie_use_bm,256)==256);
  }
  k->src6[0]=0xfe800000;assert(!ep_eligible(k));
  k->src6[0]=0xff020000;assert(!ep_eligible(k));
  k->src6[0]=0x20010db9;k->sport=0;assert(!ep_eligible(k));
  k->proto=58;k->dport=0;assert(ep_eligible(k));
 }
 puts("PASS mixed IPv4/IPv6 rows, scope, 512 collisions and write rollback");
}

/* SPDX-License-Identifier: GPL-2.0-only */
/* Linked only with the repository's simulated switch. Build the packet side
 * from the independent fixed field positions, not the proposed row encoder. */
static bool matches(const u32 *row, const struct ep_key *k, unsigned int port,
                    int slot, u16 tci, bool inner, bool outer, bool to_switch,
                    bool later_fragment)
{
    static const int formats[]={0,3,4};
    u16 fields[12]={0};
    const u32 *ip=slot==1?k->dst6:k->src6;
    assert(slot==1 || slot==2);
    for (int j=0;j<8;j++) fields[j]=ip[3-j/2]>>(16*(j%2));
    if (formats[slot]==3) {
        fields[8]=k->dport;fields[9]=k->sport;fields[11]=k->proto;
    } else fields[8]=tci;
    for (int j=0;j<12;j++) {
        unsigned shift=16*(j%2);
        if (((fields[j]^(row[5-j/2]>>shift))&(row[12-j/2]>>shift)&65535U)!=0) return false;
    }
    u32 fixed=(port<<16)|(to_switch?BIT(14):0)|(later_fragment?BIT(13):0)|
        (3U<<8)|(inner?BIT(4):0)|(outer?BIT(5):0)|slot;
    return (row[14]&BIT(31)) && !((row[6]^fixed)&row[13]);
}
static bool route_match(int index,const struct ep_key *key,unsigned port,u16 tag,
                        int inner,int outer,int local,int frag)
{
    assert(index>=128 && !(index&1) && index<255);
    const u32 *a=tbl[2][index],*b=tbl[2][index+1];
    assert((a[14]&BIT(29)) && (a[17]&BIT(13)) && (a[16]>>13)==6);
    assert((b[14]&BIT(29)) && !b[17] && !b[16] && !b[15]);
    return matches(a,key,port,1,tag,inner,outer,local,frag) &&
           matches(b,key,port,2,tag,inner,outer,local,frag);
}
static void setup6(int count)
{
    reset();
    for(int i=0;i<count;i++) {
        struct ep_key *k=&paths[i].key;
        k->v6=true;k->tagged=true;
        k->proto=i%3==0?17:(i%3==1?6:58);
        if(k->proto!=58) {k->sport=32000+i;k->dport=45000-i;}
        k->src6[0]=0x20010db8;k->src6[1]=0x12345678;
        k->src6[2]=0x87654321;k->src6[3]=0x76543210+i;
        k->dst6[0]=0xfd312345;k->dst6[1]=0x01234567;
        k->dst6[2]=0x89abcdef;k->dst6[3]=19+i;
    }
}
/* Same port, same IPv6 5-tuple. Only the tag selects the next hop. */
static void trunk_test(u8 proto)
{
    setup6(2);
    paths[0].key.proto=proto;
    paths[0].ingress=paths[1].ingress=5;
    paths[1].key=paths[0].key;
    paths[0].key.in_vid=37;
    paths[1].key.in_vid=4094;
    paths[1].key.out_vid=310;
    assert(!ep_program(&sw,&h,paths,2) && h.n==2 && ep_intact(&sw,&h));
    assert((tbl[2][222][16]&8191)!=(tbl[2][220][16]&8191));
    for(int id=0;id<4096;id++) {
        bool first=route_match(222,&paths[0].key,5,id,1,0,1,0);
        bool second=route_match(220,&paths[0].key,5,id,1,0,1,0);
        assert(first==(id==37) && second==(id==4094));
    }
    clean();
}
static void tagged_tests(void)
{
    setup6(1);
    no_mirror=1;
    assert(ep_program(&sw,&h,paths,1)==-EIO && !(lookup&3) && !h.live);
    no_mirror=0;
    clean();
    setup6(2);
    struct ep_key l=paths[0].key;
    l.tagged=false;
    struct ep_key other=l;
    other.src6[3]++;
    assert(ep_equal(&l,&other) && !ep_candidate_equal(&l,&other));
    assert(ep_candidate_equal(&l,&l));
    puts("PASS no AND1 mirror => no activation; different IPv6 sources never merged before resolution");
    trunk_test(17);
    trunk_test(6);
    for(int id=0;id<4096;id+=4095){
        setup6(1);paths[0].key.in_vid=id;
        assert(ep_program(&sw,&h,paths,1)==-EINVAL && !written);
        clean();
    }
    puts("PASS single ingress, identical IPv6 TCP/UDP tuples, VID 37/4094, no overlap; reject VID 0/4095");
    setup6(32);
    assert(ep_program(&sw,&h,paths,33)==-EINVAL && !written);
    assert(!ep_program(&sw,&h,paths,32) && h.n==32 && h.adj==2 && ep_intact(&sw,&h));
    for(int i=0;i<32;i++){
        int ix=222-2*i;
        struct ep_key k=paths[i].key;
        int port=paths[i].ingress;
        assert(ix==rowid(&h,i));
        assert(ep_locate(&sw,&h,paths[i].mac,k.out_vid)==paths[i].egress);
        assert(ep_locate(&sw,&h,paths[i].mac,k.in_vid)<0);
        unsigned hop=tbl[2][ix][16]&8191;
        const u32 *l2=tbl[1][hop];
        assert((l2[2]&4095)==k.out_vid && ((l2[0]>>12)&31)==paths[i].egress);
        assert(!(l2[0]&BIT(9)) && (l2[1]&BIT(28)));
        unsigned slot=l2[0]&511;
        assert((((u64)tbl[0][slot][0]<<32)|tbl[0][slot][1])==paths[i].mac);
        for(int id=0;id<=4095;id++)
            assert(route_match(ix,&k,port,id,1,0,1,0)==(id==k.in_vid));
        for(unsigned qos=0;qos<16;qos++)
            assert(route_match(ix,&k,port,k.in_vid|(qos<<12),1,0,1,0));
        assert(!route_match(ix,&k,port,k.in_vid,0,0,1,0));
        assert(!route_match(ix,&k,port,k.in_vid,1,1,1,0));
        assert(!route_match(ix,&k,port,k.in_vid,1,0,0,0));
        assert(!route_match(ix,&k,port,k.in_vid,1,0,1,1));
        assert(!route_match(ix,&k,port+1,k.in_vid,1,0,1,0));
        for(int j=0;j<128;j++){
            struct ep_key x=k;
            x.src6[j/32]^=BIT(j%32);
            assert(!ep_equal(&k,&x) && !route_match(ix,&x,port,k.in_vid,1,0,1,0));
            x=k;x.dst6[j/32]^=BIT(j%32);
            assert(!ep_equal(&k,&x) && !route_match(ix,&x,port,k.in_vid,1,0,1,0));
        }
        struct ep_key x=k;x.proto^=1;
        assert(!route_match(ix,&x,port,k.in_vid,1,0,1,0));
        if(k.proto!=58){
            x=k;x.sport^=1;assert(!route_match(ix,&x,port,k.in_vid,1,0,1,0));
            x=k;x.dport^=1;assert(!route_match(ix,&x,port,k.in_vid,1,0,1,0));
        }
        tbl[2][ix+1][1]^=1;assert(!ep_intact(&sw,&h));tbl[2][ix+1][1]^=1;
        assert(ep_intact(&sw,&h));
    }
    odd_slots=24;assert(!ep_intact(&sw,&h));odd_slots=0x118;
    clean();
    puts("PASS tagged model: 32 flows, 64 rows, VID 0..4095, PCP/DEI combinations, both /128 and next-hop references");
    setup6(1);odd_slots=24;
    assert(ep_program(&sw,&h,paths,1)==-EBUSY && !written);
    odd_slots=0x118;
    for(int tag=0;tag<=32;tag++){
        setup6(32);
        for(int i=tag;i<32;i++){
            paths[i].key.tagged=false;
            if(i%2) { paths[i].key.v6=false; paths[i].key.proto=1; paths[i].key.sport=paths[i].key.dport=0; }
        }
        assert(!ep_program(&sw,&h,paths,32) && h.n==32 && ep_intact(&sw,&h));
        int live=0;
        for(int r=0;r<256;r++)live+=!!(tbl[2][r][14]&BIT(31));
        assert(live==32+tag);
        clean();
    }
    puts("PASS 33 mixes with untagged IPv4/IPv6 and rejection of a missing selector");
    for(int pos=1;pos<=8;pos++){
        setup6(2);fail=pos;
        assert(ep_program(&sw,&h,paths,2)<0 && !h.live);clean();
        setup6(2);assert(!ep_program(&sw,&h,paths,2));
        fail=written+pos;
        assert(ep_restore(&sw,&h)<0 && h.reserved && !h.live && !(lookup&3));
        clean();
    }
    for(int pos=5;pos<=8;pos++){
        setup6(2);corrupt=pos;
        assert(ep_program(&sw,&h,paths,2)<0 && !h.live);
        clean();
    }
    puts("PASS 8 staging failures, 8 removal failures + retries, 4 ACL readback mismatches");
}

int main(int argc,char **argv) {
 assert(argc==2);
 unsigned long long mac=0;
 assert(sscanf(argv[1],"%llx",&mac)==1);
 assert(!ep_bind_router(0) && !ep_bind_router(0xffffffffffffULL));
 assert(!ep_bind_router(0x010000000000ULL) && !ep_bind_router(0x1000000000000ULL));
 assert(ep_bind_router(mac) && !ep_bind_router(mac ^ 1) && ep_router==mac);
 tagged_tests();
 vlan_matrix();
 dual_test();
 occupied_or_enabled();
 reset();
 for (int i=0;i<256;i++) {
  struct ep_key k=paths[0].key; k.proto=i;
  u32 r[18];
  assert((ep_encode(r,&k,4,3)==0)==(i==1||i==6||i==17));
 }
 for(int side=0;side<2;side++)for(int j=0;j<8192;j++) {
  u32 r[18];assert(!ep_encode(r,&paths[side].key,paths[side].ingress,j));
  assert(r[0]==0xc6120b02U-256*side && r[1]==0xc6120a02U+256*side);
  assert(r[3]==0x10800 && r[4]==((u32)(mac>>32)|((310U+side)<<16)) && r[5]==(u32)mac);
  assert(r[7]==0xffffffff && r[8]==0xffffffff && r[10]==0xffffff);
  assert(r[14]==0x88000000 && r[16]==(0xc000U|j) && r[17]==8192);
 }
 assert(!ep_unicast(0) && !ep_unicast(0x7f000001) && !ep_unicast(0xa9fe0001) &&
        !ep_unicast(0xe0000001) && !ep_unicast(0xffffffff));
 for(int i=0;i<EP_CAP;i++) paths[i].key.proto=(i%2)?6:17;
 assert(ep_program(&sw,&h,paths,EP_CAP+1)==-EINVAL && !written);
 assert(!ep_program(&sw,&h,paths,EP_CAP));
 assert(h.adj==2 && h.n==32 && ep_intact(&sw,&h));
 assert(tbl[2][127][3]==0x110800 && tbl[2][126][3]==0x60800);
 tbl[2][127][3]^=1;
 assert(!ep_intact(&sw,&h));clean();
 for(int i=1;i<=6;i++)for(int j=0;j<2;j++) {
  reset(); if(j)corrupt=i;else fail=i;
  assert(ep_program(&sw,&h,paths,2)<0 && !h.live);
  clean();
 }
 reset();drop_lookup=1;assert(ep_program(&sw,&h,paths,2)<0);clean();
 for(int i=0;i<12;i++){
  reset(); u32 *r=tbl[1][4*20+1];
  switch(i){
  case 0: r[0]|=311;break;
  case 1: r[0]^=1<<12;break;
  case 2: r[0]|=BIT(19);break;
  case 3: r[2]^=1;break;
  case 4: sw.pie_use_bm[0]=1;break;
  case 5: tbl[2][51][14]=BIT(31);break;
  case 6: tmpl=0;break;
  case 7: lookup=0xfff;tbl[2][34][0]=1;break;
  case 8: tbl[0][511][0]=42;break;
  case 9: paths[0].mac=ep_router;break;
  case 10: paths[0].key.out_vid=0;break;
  case 11: paths[0].via=0;break;
  }
  assert(ep_program(&sw,&h,paths,1)<0 && !written && !h.live);
  if(h.reserved)assert(!ep_restore(&sw,&h));
 }
 reset(); assert(!ep_program(&sw,&h,paths,2));
 memset(tbl[1][81],0,12);
 assert(!ep_intact(&sw,&h));assert(!ep_restore(&sw,&h));assert(!tbl[1][81][0]);
 reset(); assert(!ep_program(&sw,&h,paths,2));fail=written+1;
 assert(ep_restore(&sw,&h)<0 && h.reserved && !h.live);clean();
 reset(); assert(ep_equal(&paths[0].key,&paths[0].key) && !ep_equal(&paths[0].key,&paths[1].key));
 puts("PASS 16384 encodings, 256 protocols, TCP/UDP, 32 flows shared hops, 12 rejected conditions, failed writes/readback, restore retry, MAC flush");
}
