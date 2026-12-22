"""Add a single synchronized in-kernel STP transition hook to the pinned driver."""
from pathlib import Path
import sys
base=Path(sys.argv[1])
def patch(name,anchor,before):
    p=base/name
    t=p.read_text()
    assert t.count(anchor)==1
    if before+anchor not in t:
        assert 'ep1_before_block' not in t
        p.write_text(t.replace(anchor,before+anchor))

patch('otto_dsa.h','\tu32 pie_failed_blocks;',"""	/* GS316EP EP1: installed and removed only under reg_mutex. */
	void (*ep1_before_block)(int port);
""")
patch('stp.c','\totto_stp_port_slot_state_set(priv, port, state, 0);',"""	/* Revoke any affected L3 lookup before closing a CIST port. */
	if (state != BR_STATE_FORWARDING && priv->ep1_before_block)
		priv->ep1_before_block(port);
""")
