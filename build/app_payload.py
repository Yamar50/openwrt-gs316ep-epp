"""Install interpreted app files and give browser resources a content version."""
import hashlib
from pathlib import Path
import re
import shutil


def patch_network_overview(path: Path):
    # Keep the upstream loader, addresses, counters and translations. Only
    # intercept badge creation and the final hand-off to status/index.js.
    source = path.read_text()
    replacements = (
        ("'require baseclass';", "'require baseclass';'require tools.gs750e_overview as overview';"),
        ('renderBadge(', 'overview.badge(renderBadge,'),
        ('return E([netstatus,ctstatus]);', 'return overview.update(netstatus,ctstatus);'),
    )
    for original, replacement in replacements:
        if source.count(original) != 1:
            raise ValueError('Unexpected upstream network overview: ' + original)
        source = source.replace(original, replacement)
    path.write_text(source)


def install_app(root: Path, app: Path, version: str):
    digest = hashlib.sha256()
    for path in sorted(app.rglob('*')):
        if path.is_file():
            digest.update(str(path.relative_to(app)).encode() + b'\0' + path.read_bytes())
    for part in ('usr', 'www'):
        shutil.copytree(app / part, root / part, symlinks=True, dirs_exist_ok=True)
    # The overview loads and polls every *.js in this directory. Only the
    # dedicated views should import these modules.
    resources = root / 'www/luci-static/resources'
    tools = resources / 'tools'
    tools.mkdir(parents=True, exist_ok=True)
    hashes = {}
    for name in ('20_memory', '25_storage', '29_ports'):
        src = resources / 'view/status/include' / (name + '.js')
        module = name.split('_', 1)[1]
        dst = tools / ('gs750e_' + module + '.js')
        if not src.is_file() or dst.exists():
            raise ValueError('Unexpected upstream status layout: ' + name)
        hashes[module] = hashlib.sha256(src.read_bytes()).hexdigest()
        src.rename(dst)
    # Even a detached <img src> can cause Safari to revalidate the SVG.
    # Defer both port and network badge icons to the view's per-page cache.
    ports = tools / 'gs750e_ports.js'
    code = ports.read_text()
    code, count = re.subn(r"""['"]src['"]\s*:\s*L\.resource\(\s*(?=['"]icons/)""",
                          "'data-gs750e-icon':L.resource(", code)
    if count != 2:
        raise ValueError('Unexpected upstream port or network badge icon markup')
    ports.write_text(code)
    patch_network_overview(resources / 'view/status/include/30_network.js')
    # LuCI appends this revision to resource URLs. File mtimes in reproducible
    # payloads are constant, so a new content tag avoids stale browser JS.
    path = root / 'usr/share/ucode/luci/version.uc'
    text = path.read_text()
    tag = 'gs750e-' + version + '-' + digest.hexdigest()[:12]
    text, count = re.subn(r"revision = '([^']+)'", lambda m: "revision = '" + m[1].split('-gs750e-')[0] + '-' + tag + "'", text)
    assert count == 1, 'LuCI resource version declaration changed'
    path.write_text(text)
    # header.ut has a compiled-in LuCI version and uses pkgs_update_time for
    # JS URLs. External updates do not touch the APK database, so include our
    # app hash in that runtime cache token as well. Never touch the APK DB.
    runtime = root / 'usr/share/ucode/luci/runtime.uc'
    text = runtime.read_text()
    old = "self.env.pkgs_update_time = stat('/lib/apk/db/installed')?.mtime ?? stat('/usr/lib/opkg/status')?.mtime ?? 0;"
    new = "self.env.pkgs_update_time = sprintf('%d-" + tag + "', stat('/lib/apk/db/installed')?.mtime ?? stat('/usr/lib/opkg/status')?.mtime ?? 0);"
    assert text.count(old) == 1, 'LuCI runtime cache declaration changed'
    runtime.write_text(text.replace(old, new))
    return {'name': 'gs750e-ui-extensions', 'version': version,
            'source_sha256': digest.hexdigest(), 'resource_tag': tag,
            'upstream_port_module_sha256': hashes['ports'],
            'relocated_port_module_sha256': hashlib.sha256(ports.read_bytes()).hexdigest(),
            'relocated_memory_module_sha256': hashes['memory'],
            'relocated_storage_module_sha256': hashes['storage']}
