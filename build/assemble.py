#!/usr/bin/env python3
"""Assemble LuCI additions from the matching OpenWrt .pkgdir outputs.

Run inside the archived build VM. No package post-install scripts are executed.
Base firmware libraries and network configuration are deliberately not bundled.
"""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import tarfile
from app_payload import install_app

PACKAGES = '''luci-base luci-i18n-base-ja luci-mod-admin-full luci-mod-status
luci-mod-system luci-mod-network luci-theme-bootstrap luci-proto-ipv6
luci-app-firewall luci-lib-uqr rpcd-mod-luci rpcd-mod-ucode rpcd-mod-iwinfo
rpcd-mod-rrdns libiwinfo libiwinfo-data ucode-mod-log ucode-mod-html
liblucihttp liblucihttp-ucode cgi-io uhttpd uhttpd-mod-ubus
uhttpd-mod-ucode'''.split()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('openwrt', type=Path)
    ap.add_argument('output', type=Path)
    ap.add_argument('--version', default='1.1.0')
    args = ap.parse_args()
    tree = args.openwrt.resolve()
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=True)
    root = out / 'payload'
    if root.exists():
        shutil.rmtree(root)
    root.mkdir()
    entries = {}
    for package in PACKAGES:
        candidates = list((tree / 'build_dir/target-mips_24kc_musl').glob('*/.pkgdir/' + package))
        if len(candidates) != 1:
            raise SystemExit(f'{package}: expected one build payload, got {candidates}')
        src = candidates[0]
        for part in ('usr', 'www'):
            if (src / part).exists():
                shutil.copytree(src / part, root / part, symlinks=True, dirs_exist_ok=True)
        entries[package] = str(src.relative_to(tree))
        for config in ('luci', 'luci_plugins'):
            source = src / 'etc/config' / config
            if source.exists():
                (root / 'defaults').mkdir(exist_ok=True)
                shutil.copy2(source, root / 'defaults' / config)
    with (root / 'defaults/luci').open('a') as f:
        f.write("\nconfig internal 'diag'\n\toption ping 'openwrt.org'\n\toption dns 'openwrt.org'\n\toption route 'openwrt.org'\n")
    config = root / 'defaults/luci'
    text = config.read_text().replace("option lang 'auto'", "option lang 'ja'")
    text = text.replace("config internal 'languages'", "config internal 'languages'\n\toption ja '日本語 (Japanese)'")
    text = text.replace("config internal 'themes'", "config internal 'themes'\n\toption Bootstrap '/luci-static/bootstrap'\n\toption BootstrapDark '/luci-static/bootstrap-dark'\n\toption BootstrapLight '/luci-static/bootstrap-light'")
    config.write_text(text)
    # The GS750E application is interpreted by the existing ucode/JS runtime.
    app = Path(__file__).resolve().parent / 'app'
    application = install_app(root, app, args.version)
    shutil.copytree(app.parent / 'rstp-ui', root, dirs_exist_ok=True)
    strip, = (tree / 'staging_dir').glob('toolchain-*/bin/mips-openwrt-linux-musl-strip')
    for dest in root.rglob('*'):
        if not dest.is_symlink() and dest.is_file() and dest.read_bytes()[:4] == b'\x7fELF':
            subprocess.run([str(strip), '--strip-unneeded', str(dest)], check=True)
        if not dest.is_symlink():
            dest.chmod(0o755 if dest.is_dir() or dest.stat().st_mode & 0o111 else 0o644)
    # These paths would replace existing firmware components and are forbidden.
    for name in ('libucode', 'libubox', 'libubus', 'libuci', 'libc.'):
        if any(p.name.startswith(name) for p in (root / 'usr/lib').glob('*')):
            raise SystemExit('Unexpected base library replacement: ' + name)
    manifest = {
        'schema_version': 1,
        'name': 'GS750E-L3-' + args.version + '-luci',
        'firmware': 'GS750E-L3-1.1.0',
        'openwrt_revision': 'r-95e2ee2e64',
        'architecture': 'mips_24kc',
        'luci_commit': 'edae9ed926d82eeda5f9c1d4e2ef757aa8d13b08',
        'packages': entries,
        'application': application,
        'files': {},
    }
    for p in sorted(root.rglob('*')):
        rel = str(p.relative_to(root))
        if p.is_symlink():
            manifest['files'][rel] = {'symlink': str(p.readlink())}
        elif p.is_file():
            manifest['files'][rel] = {'sha256': hashlib.sha256(p.read_bytes()).hexdigest(), 'bytes': p.stat().st_size}
    (root / 'manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')
    archive = out / (manifest['name'] + '.tar.gz')
    # Stable file order, owner and timestamps; deterministic gzip header via gzip -n.
    raw = out / 'payload.tar'
    with tarfile.open(raw, 'w', format=tarfile.GNU_FORMAT) as tf:
        for p in sorted(root.rglob('*')):
            info = tf.gettarinfo(str(p), str(p.relative_to(root)))
            info.uid = info.gid = 0
            info.uname = info.gname = ''
            info.mtime = 0
            if info.isfile():
                with p.open('rb') as stream:
                    tf.addfile(info, stream)
            else:
                tf.addfile(info)
    with archive.open('wb') as stream:
        subprocess.run(['gzip', '-n', '-9', '-c', str(raw)], stdout=stream, check=True)
    raw.unlink()
    digest = hashlib.sha256(archive.read_bytes()).hexdigest()
    (out / 'SHA256SUMS').write_text(f'{digest}  {archive.name}\n')
    (out / 'manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')
    print(json.dumps({'archive': str(archive), 'sha256': digest, 'compressed_bytes': archive.stat().st_size,
                      'payload_bytes': sum(v.get('bytes', 0) for v in manifest['files'].values()),
                      'files': len(manifest['files'])}))


if __name__ == '__main__':
    main()
