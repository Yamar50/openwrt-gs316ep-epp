"""Apply only after OW09 snapshot and OW09-ports policy patches."""
from pathlib import Path
import sys

base = Path(__file__).resolve().parent
src = Path(sys.argv[1])
c = src / "bridge_track.c"
h = src / "mstp.h"
text = c.read_text()
header = h.read_text()
assert "static const struct ep_policy *ep_find" in text and "fa_propagate" not in text
def insert(s, anchor, addition):
    assert s.count(anchor) == 1, anchor
    return s.replace(anchor, addition + anchor)
header = insert(header, "    sysdep_if_data_t sysdeps;", """
    unsigned fa_calls, fa_writes, fa_failures, fa_vid;
    int fa_rc;
""")
text = insert(text, "static bridge_t * create_br(", (base / "fast-age.inc").read_text()+"\n")
text = insert(text, "    /* Completion signal MSTP_IN_all_fids_flushed", "    fa_propagate(ptp);\n")
text = insert(text, "            ep_export_port(out,p);", r'''            fprintf(out,"fastage %s %s %u %u %u %u %d\n",br->sysdeps.name,p->sysdeps.name,
                    p->fa_calls,p->fa_writes,p->fa_failures,p->fa_vid,p->fa_rc);
''')
h.write_text(header)
c.write_text(text)
