#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Check unpacked release trees and optional kernel bytes. Never log matched data."""
import argparse
from collections import Counter
import hashlib
import json
import lzma
import os
from pathlib import Path
import re
import stat
import sys

RULES = {
    'home_path': rb'/(?:Users|home)/[^/\x00\s]{1,80}/',
    'windows_path': rb'[a-z]:\\Users\\[^\\\x00\s]+\\',
    'private_key': rb'-----BEGIN (?:[A-Z0-9]+ )*PRIVATE KEY-----\s+[A-Za-z0-9+/]{26}',
    'ssh_identity': rb'(?:ssh-(?:rsa|ed25519)|ecdsa-sha2-\S+)\s+AAAA[A-Za-z0-9+/]{32}',
    'password_hash': rb"(?:^[^:\x00\n]{1,64}:|(?:password|passwd|hash)[ '\":=]+)\$(?:1|5|6|2[aby])\$[a-zA-Z0-9./]{1,22}\$[a-zA-Z0-9./]{22,}",
    'build_path': rb'/build/(?:openwrt|packages|luci|profile)/',
}
def compile_checks(extra=None):
    patterns = {k:re.compile(v,re.I|re.M) for k,v in RULES.items()}
    if extra is not None:
        lines=[s.strip() for s in Path(extra).read_text().splitlines() if s.strip()]
        if not lines:
            raise ValueError('empty local policy')
        patterns['site'] = re.compile(b'|'.join(b'(?:'+s.encode()+b')' for s in lines),re.I)
    return patterns

def kernel_bytes(path):
    data=Path(path).read_bytes()
    pos=data.find(bytes.fromhex('5d00000004ffffffffffffffff'),64,0x40000)
    if pos<=1024 or data[4194304:4194308]!=b'hsqs':
        raise ValueError('missing kernel or rootfs')
    decoder=lzma.LZMADecompressor(format=lzma.FORMAT_ALONE,memlimit=96<<20)
    expanded=decoder.decompress(data[pos:4194304],max_length=63<<20)
    if not decoder.eof or decoder.unused_data.strip(b'\x00'):
        raise ValueError('kernel framing')
    return data[:pos]+expanded

def scan(root, image=None, policy=None):
    root=Path(root)
    if not root.is_dir() or root.is_symlink():
        raise ValueError('expected real directory')
    patterns=compile_checks(policy)
    totals=Counter()
    findings=[]
    counts=Counter()
    def inspect(name, data):
        matches={k:len(list(r.finditer(data))) for k,r in patterns.items()}
        hits={k:v for k,v in matches.items() if v}
        if hits:
            totals.update(hits)
            token=hashlib.sha256(os.fsencode(name)).hexdigest()[:16]
            findings.append(dict(file_id=token,matches=hits))
    def fail(error):
        raise error
    for parent, directories, files in os.walk(root,followlinks=False,onerror=fail):
        for name in sorted(directories+files):
            p=Path(parent)/name
            rel=p.relative_to(root).as_posix()
            mode=p.lstat().st_mode
            inspect(rel,os.fsencode(rel))
            if stat.S_ISREG(mode):
                counts['files']+=1
                inspect(rel, p.read_bytes())
            elif stat.S_ISLNK(mode):
                counts['links']+=1
                inspect(rel, os.fsencode(os.readlink(p)))
            elif not stat.S_ISDIR(mode):
                raise ValueError('unsupported file type')
    if not counts['files']:
        raise ValueError('empty tree')
    if image:
        inspect('expanded_kernel',kernel_bytes(image))
        counts['kernels']=1
    return dict(result='FAIL' if findings else 'PASS',checked=counts,site_policy=bool(policy),
                hits=totals,findings=sorted(findings,key=lambda item:item['file_id']))

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('tree')
    p.add_argument('--image')
    p.add_argument('--policy')
    args=p.parse_args()
    result=scan(args.tree,args.image,args.policy)
    print(json.dumps(result,indent=2,sort_keys=True))
    sys.exit(1 if result['findings'] else 0)
