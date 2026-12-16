// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
typedef uint16_t u16;
#define EP_CAP 32
#include "zone.h"
static void reject(const char *s) {
    struct ep_zone z={0};
    assert(!ep_parse_zone(&z,s));
}
int main(void)
{
    struct ep_zone z={0};
    assert(ep_parse_zone(&z,"33 310:34 311:35"));
    assert(z.limit==32);
    for (int i=1;i<=EP_CAP;i++) {
        struct ep_zone test={0};
        char b[80];
        snprintf(b,sizeof(b),"@%d 33 310:34 311:35",i);
        assert(ep_parse_zone(&test,b) && test.limit==i && ep_bound(&test,310,34,33));
    }
    reject("@0 33 310:34 311:35");
    reject("@33 33 310:34 311:35");
    reject("@01 33 310:34 311:35");
    reject("@1 33 310:34");
    reject("@1x 33 310:34 311:35");
    puts("PASS defaults, all 32 limits, invalid max and malformed input");
    assert(ep_bound(&z,310,34,33));
    assert(ep_bound(&z,311,35,33));
    assert(!ep_bound(&z,310,35,33));
    assert(!ep_bound(&z,310,34,32));
    assert(!ep_bound(&z,310,34,0));
    assert(!ep_bound(&z,310,0,33));
    assert(!ep_bound(&z,404,0,33));
    assert(!ep_bound(&z,310,36,33));
    puts("PASS exact binding, wrong bridge, alias index, missing VLAN and stale index");
    const char *bad[]={NULL,""," ","33","33 ","33 1:2","33 1:2 2:3 ","033 1:2 2:3",
        "0 1:2 2:3","-1 1:2 2:3","33 1:0 2:3","33 1:2 2:33","33 1:2 2:2","33 1:2 1:3",
        "33 2:3 1:2","33 0:2 2:3","33 1:2 4095:3","33 1:2 2:2147483648","33 01:2 2:3",
        "33 1:2 2:04","2147483648 1:2 2:3","33 1:2 2:3\n","33 1:2 2","33 1:2 2:3x",
        "33 1:2 40940:3","33 1:2 2:","33 1:2 2::","33 1:2 2:3:4","33 1:2 2:99999999999999999999999999"};
    for (unsigned i=0;i<sizeof(bad)/sizeof(bad[0]);i++)reject(bad[i]);
    char s[EP_REQUEST_MAX+80]="2147483647";
    for(int i=1;i<=64;i++)
        sprintf(s+strlen(s)," %d:%d",4030+i,2000000000+i);
    memset(&z,0,sizeof(z));
    assert(strlen(s)+7<EP_REQUEST_MAX && ep_parse_zone(&z,s));
    assert(z.size==64 && ep_bound(&z,4094,2000000064,2147483647));
    strcat(s," 4094:199");
    reject(s);
    puts("PASS canonical ordering, bounded IDs, duplicate and overflow checks, 64 SVIs");
    return 0;
}
