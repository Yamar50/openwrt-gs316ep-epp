// SPDX-License-Identifier: MIT
// Pure conversion and planning for tests. No UART, controller or power actions.
#ifndef GS316_PORT_POLICY_H
#define GS316_PORT_POLICY_H
#include <stdint.h>
#include <stdbool.h>
#include <errno.h>

enum { PORTS=15, PORT_MAX_MW=30000, UNIT_MW=200, PRIORITY_MAX=3,
       OEM_MIN_MW=3000, USER_MODE=2 };
enum po_function { PORT_LIMIT, LIMIT_TYPE, PRIORITY };
struct po_step { enum po_function function; uint8_t index, value; };
struct po_plan { struct po_step steps[2]; unsigned count; };

// Gen1 30W profile. Only use after independent device identification.
// Retain raw bytes so a clipped display value cannot be mistaken for proof.
struct po_observation {
    uint8_t raw_limit, raw_priority;
    unsigned limit_mw, priority;
    bool in_range;
};
static inline struct po_observation po_decode(uint8_t raw_limit, uint8_t raw_priority) {
    unsigned mw=(unsigned)raw_limit * UNIT_MW;
    return (struct po_observation){
        raw_limit,raw_priority,mw>PORT_MAX_MW?PORT_MAX_MW:mw,
        raw_priority>PRIORITY_MAX?PRIORITY_MAX:raw_priority,
        mw<=PORT_MAX_MW && raw_priority<=PRIORITY_MAX
    };
}
static inline int po_priority(int port, int priority, struct po_plan *out) {
    if(!out) return -EINVAL;
    *out=(struct po_plan){0};
    if(port<1 || port>PORTS || priority<0 || priority>PRIORITY_MAX) return -ERANGE;
    out->steps[0]=(struct po_step){PRIORITY,(uint8_t)(port-1),(uint8_t)priority};
    out->count=1;
    return 0;
}
static inline int po_user_limit(int port, int mw, struct po_plan *out) {
    if(!out) return -EINVAL;
    *out=(struct po_plan){0};
    if(port<1 || port>PORTS || mw<0 || mw>PORT_MAX_MW) return -ERANGE;
    uint8_t index=(uint8_t)(port-1);
    // Match the driver conversion and order. A plan is not an atomic operation.
    out->steps[0]=(struct po_step){PORT_LIMIT,index,(uint8_t)((mw+UNIT_MW-1)/UNIT_MW)};
    out->steps[1]=(struct po_step){LIMIT_TYPE,index,USER_MODE};
    out->count=2;
    return 0;
}
// Separate OEM UI constraint. Zero is not the switch's administrative OFF.
static inline bool po_oem_ui_limit(int mw) {
    return mw>=OEM_MIN_MW && mw<=PORT_MAX_MW && mw%UNIT_MW==0;
}
#endif
