"""Generate the only ustp source patch for both native tests and the MIPS package."""
from difflib import unified_diff
from pathlib import Path
import hashlib, sys, tarfile
root=Path(__file__).resolve().parent
source=Path(sys.argv[1])
if source.is_dir():
    data=(source/'bridge_track.c').read_bytes()
else:
    with tarfile.open(fileobj=sys.stdin.buffer,mode='r|') as tar:
        data,=[tar.extractfile(e).read() for e in tar if e.name.endswith('/bridge_track.c')]
assert hashlib.sha256(data).hexdigest()=='258d1520438156066afc45d0959e3ec25d0a26bd73fc048201c9db66c77a94b6'
old=data.decode()
anchor='void bridge_one_second(void)\n{'
assert old.count(anchor)==old.count('        MSTP_IN_one_second(br);')==1
new=old.replace(anchor,(root/'snapshot.inc').read_text()+'\n'+anchor).replace(
    '        MSTP_IN_one_second(br);','        MSTP_IN_one_second(br);\n    ep1_snapshot();')
if source.is_dir():
    (source/'bridge_track.c').write_text(new)
else:
    patch=''.join(unified_diff(old.splitlines(True),new.splitlines(True),'a/bridge_track.c','b/bridge_track.c'))
    dest=Path('package/network/services/ustp/patches/920-ep1-status.patch')
    dest.parent.mkdir(exist_ok=True)
    if not dest.exists() or dest.read_text()!=patch:
        dest.write_text(patch)
