"""Apply after OW09's status patch to the pinned upstream ustp tree."""
from pathlib import Path
import sys
base=Path(__file__).resolve().parent
d=Path(sys.argv[1])
fn=d/'bridge_track.c'
s=fn.read_text()
def sub(old,new):
    global s
    assert s.count(old)==1,old
    s=s.replace(old,new)
sub('static LIST_HEAD(bridges);','static LIST_HEAD(bridges);\n'+(base/'policy.inc').read_text())
# Keep uptime at index zero for the original OW09 polling RPC.
sub('    list_for_each_entry(br, &bridges, list) {\n        tree_t *tree', '    ep_export(out);\n    list_for_each_entry(br, &bridges, list) {\n        tree_t *tree')
sub('            fprintf(out, "port %s','            ep_export_port(out,p);\n            fprintf(out, "port %s')
sub('        MSTP_IN_one_second(br);','''    {
        port_t *p;
        list_for_each_entry(p, &br->ports, br_list)
            ep_apply(p);
        MSTP_IN_one_second(br);
    }''')
sub('void bridge_one_second(void)\n{','void bridge_one_second(void)\n{\n    ep_load();')
sub('    bool bpdu_filter;\n','')
i=s.index('\tbpdu_filter = get_bpdu_filter(')
j=s.index('    if(changed)\n        MSTP_IN_set_port_enable',i)
s=s[:i]+'    }\n    ep_apply(prt);\n'+s[j:]
fn.write_text(s)
p=d/'CMakeLists.txt'
s=p.read_text()
assert s.count('ustpd ubox ubus Threads::Threads')==1
p.write_text(s.replace('ustpd ubox ubus Threads::Threads','ustpd ubox ubus uci Threads::Threads'))
