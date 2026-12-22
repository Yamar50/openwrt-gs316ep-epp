// SPDX-License-Identifier: MIT
// Pure parsing/validation shared by the RPC plugin and fixture tests.
export function parse_routes(text) {
    if (type(text) != 'string')
        return { available: false, rows: [], error: 'ASIC経路表を読み出せません。' };
    let rows = [], malformed = 0;
    for (let line in split(text, '\n')) {
        line = trim(line);
        if (!length(line) || match(line, /^PIE\s/)) continue;
        let f = split(line, /\s+/);
        // Newer rtl_otto adds a hexadecimal NOT_FROM mask after PACKETS.
        if (length(f) == 13 && match(f[12], /^[0-9A-Fa-f]+$/)) pop(f);
        if (length(f) != 12 || !match(f[0], /^\d+$/) || !match(f[1], /^[0-9a-fA-F:.]+\/\d+$/)) {
            malformed++;
            continue;
        }
        let num = v => match(v, /^\d+$/) ? +v : null;
        let row = {
            pie: +f[0], destination: f[1], family: index(f[1], ':') >= 0 ? 6 : 4,
            l2_index: num(f[2]), valid: num(f[3]), next_hop: num(f[4]),
            port: num(f[5]), mac: f[6], vlan: num(f[7]), route_id: num(f[8]),
            gateway_mac: f[9], mac_id: num(f[10]), packets: num(f[11]), state: 'unresolved'
        };
        if (f[2] == 'trap') row.state = 'cpu';
        else if (row.valid == 1 && row.next_hop == 1 && row.route_id != null &&
                 row.mac_id != null && match(row.gateway_mac, /^([0-9a-fA-F]{2}:){5}[0-9a-fA-F]{2}$/))
            row.state = 'offloaded';
        push(rows, row);
    }
    return { available: true, rows, malformed,
             error: malformed ? '解釈できない行があります。表示は一部です。' : null };
}

export function validate_config(args, devices) {
    if (type(args.enabled) != 'bool') return '有効化の値が不正です。';
    if (type(args.max_hosts) != 'int' || args.max_hosts < 1 || args.max_hosts > 256)
        return 'ホスト経路数の上限は1～256です。';
    if (type(args.interfaces) != 'array' || length(args.interfaces) > 32)
        return '対象VLANは32個まで指定できます。';
    let seen = {};
    for (let name in args.interfaces) {
        if (type(name) != 'string' || length(name) > 15 || !match(name, /^[A-Za-z0-9][A-Za-z0-9_.:-]*$/))
            return 'VLANデバイス名が不正です。';
        if (seen[name]) return '対象VLANが重複しています。';
        seen[name] = true;
        if (args.enabled && !devices[name]) return '選択したVLANが存在しません。画面を再読込してください。';
    }
    if (args.enabled && !length(args.interfaces)) return '有効化する対象VLANを選択してください。';
    return null;
}
