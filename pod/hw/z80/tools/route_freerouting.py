#!/usr/bin/env python3
"""Routes z80-pod.kicad_pcb with the public Freerouting API (https://api.freerouting.app).

Sends the board as a Specctra DSN to POST /v1/autoroute and writes the returned session (.ses).
Import it with KiCad's Python (pcbnew.ImportSpecctraSES) or File > Import > Specctra Session.

    python3 tools/route_freerouting.py <board.dsn> <out.ses> [timeout_s] [max_passes]

The API key is read from ~/.freerouting/api_key (never printed or stored elsewhere). The
profile ID is a random UUID kept in ~/.freerouting/profile_id, as the official MCP bridge does.
Note: the board file is sent to Freerouting's servers.
"""
import json
import os
import sys
import urllib.request
import uuid

API = 'https://api.freerouting.app/v1/autoroute'
CFG = os.path.expanduser('~/.freerouting')


def main(dsn, ses, timeout_s=600, passes=100):
    key = open(os.path.join(CFG, 'api_key')).read().strip()
    pid_file = os.path.join(CFG, 'profile_id')
    if not os.path.exists(pid_file):
        with open(pid_file, 'w') as f:
            f.write(str(uuid.uuid4()))
    pid = open(pid_file).read().strip()
    body = {'file_content': open(dsn).read(), 'output_formats': ['SES', 'DRC_SUMMARY'],
            'timeout_seconds': int(timeout_s),
            'router_settings': {'autorouter': {'max_passes': int(passes)}}}
    req = urllib.request.Request(API, data=json.dumps(body).encode(), method='POST', headers={
        'Content-Type': 'application/json', 'Authorization': 'Bearer ' + key,
        'Freerouting-Profile-ID': pid, 'Freerouting-Environment-Host': 'KiCad/10.0'})
    try:
        with urllib.request.urlopen(req, timeout=int(timeout_s) + 120) as r:
            res = json.load(r)
    except urllib.error.HTTPError as e:
        sys.exit(f'HTTP {e.code}: {e.read()[:500].decode(errors="replace")}')
    out = res.get('outputs', {}).get('SES')
    if out:
        with open(ses, 'w') as f:
            f.write(out)
    res.pop('outputs', None)
    print(json.dumps(res, indent=1)[:3000])
    return 0 if out else 1


if __name__ == '__main__':
    sys.exit(main(*sys.argv[1:]))
