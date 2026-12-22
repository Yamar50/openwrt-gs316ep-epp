#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Apply the switch profile to a fresh, unmounted OpenWrt staging root."""
import hashlib
from pathlib import Path
import shutil
import stat
import sys

if not __debug__:
    raise RuntimeError('assertions required')
src = Path(__file__).resolve().parent
root = Path(sys.argv[1]).resolve()
assert root.name == 'dhcp' and root.parent == Path.cwd()
assert (root/'etc/openwrt_version').read_text().strip() == 'r38580-87b6393560'
assert not (root/'etc/gs316ep-build').exists()
assert (root/'usr/sbin/uhttpd').is_file() and (root/'sbin/rpcd').is_file()

def install(f, rel, mode):
    p = root/rel
    assert root in p.resolve().parents and not p.is_symlink(), rel
    assert f.is_file() and not f.is_symlink()
    p.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(f,p)
    p.chmod(mode)

for file in sorted((src/'root').rglob('*')):
    assert not file.is_symlink()
    if file.is_file():
        install(file, file.relative_to(src/'root'), 0o755 if file.stat().st_mode & stat.S_IXUSR else 0o644)
for binary, rel in [
    ('gs316-image','usr/libexec/gs316-image'),
    ('built/gs316_window.ko','usr/lib/gs316ep/gs316_window.ko'),
    ('inherit','usr/libexec/gs316-inherit'),
    ('first','usr/share/gs316-first/cgi-bin/luci'),
    ('pse','usr/sbin/gs316ep-pse'),
    ('ports','usr/libexec/gs316ep-port-policy'),
    ('watch','usr/sbin/gs316ep-watch'),
    ('ustpd','sbin/ustpd'),
    ('built/ep1route.ko','usr/lib/gs316ep/ep1route.ko'),
    ('built/ep1route.ko','usr/lib/gs316ep/role/ep1route.ko'),
]:
    install(Path(binary),rel,0o644 if rel.endswith('.ko') else 0o755)
install(src/'THIRD-PARTY-NOTICES.txt','usr/share/doc/gs316/THIRD-PARTY-NOTICES.txt',0o644)

# The public profile has one supervisor for initial setup, rpcd and LuCI.
# Do not leave a second default HTTP or RPC listener.
rc=root/'etc/rc.d'
for link in rc.iterdir():
    if link.is_symlink() and link.readlink().name in ('rpcd','uhttpd'):
        link.unlink()
for rel in ('etc/config/rpcd','etc/config/uhttpd','etc/init.d/rpcd','etc/init.d/uhttpd',
            'etc/uci-defaults/00_uhttpd_ubus','etc/uci-defaults/50-migrate-rpcd-ubus-sock.sh'):
    (root/rel).unlink(missing_ok=True)
for name in ('S21ep1led','S22ep1budget','S96ep1ui','K10ep1ui','S97firstnet',
             'K09firstnet','S98ep1route','K08ep1route'):
    (rc/name).symlink_to('../init.d/'+name[3:])
for name in ('S18ustpd','S19dropbear','S96ep1ui','S97firstnet','S98ep1route'):
    assert (rc/name).is_symlink() and (rc/name).is_file(), name
shadow=root/'etc/shadow'
assert shadow.read_text().startswith('root::')
shadow.write_text(shadow.read_text().replace('root::','root:!:',1))
shadow.chmod(0o600)
key=root/'etc/dropbear/authorized_keys'
key.parent.mkdir(mode=0o700,exist_ok=True)
assert not key.exists() and not key.is_symlink()
key.touch(mode=0o600)
assert not list(key.parent.glob('*host_key*'))
assert not list((root/'etc').glob('.initial-*'))
assert not (root/'etc/board.json').exists()
assert not (root/'etc/config/rpcd').exists()
assert not (root/'etc/config/system').exists() or not (root/'etc/config/system').read_text().strip()
assert not (root/'etc/gs316ep-poe-off').exists()
assert not (root/'usr/lib/gs316ep/poe-off-expected').read_text().strip()
for p in (root/'etc/uci-defaults').iterdir():
    if p.is_file() and any(x in p.read_bytes() for x in (b'/etc/config/rpcd',b'uci set rpcd.',b'uhttpd.main')):
        raise ValueError('unexpected service default: '+p.name)
lib=root/'usr/lib/gs316ep'
(lib/'window.sha256').write_text(hashlib.sha256((lib/'gs316_window.ko').read_bytes()).hexdigest()+'\n')
# Keep upstream backup, restore and reset. Route flashing only through the guarded view.
page=root/'www/luci-static/resources/view/system/flash.js'
text=page.read_text()
i=text.index("o=s.option(form.SectionValue,'actions',form.NamedSection,'actions','actions',_('Flash new firmware image')")
j=text.index("s=m.section(form.NamedSection,'config'",i)
page.write_text(text[:i]+text[j:])
guard=(root/'usr/lib/gs316ep/role/guard.sha256')
paths=(src/'guard.list').read_text().splitlines()
assert len(set(paths)) == len(paths) == 64
assert all((root/p).is_file() and root in (root/p).resolve().parents for p in paths)
guard.write_text(''.join(hashlib.sha256((root/p).read_bytes()).hexdigest()+'  '+p+'\n' for p in paths))
print('Clean DHCP profile installed, guarded files:',len(paths))
