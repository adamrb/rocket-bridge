#!/usr/bin/env python3
"""Call one of the bridge's API actions directly (no Home Assistant).

Run inside the ESPHome image, which has aioesphomeapi:
  docker run --rm --network host -v "$PWD":/config -w /config --entrypoint python3 \
      ghcr.io/esphome/esphome:2026.9.0 tools/bridge_call.py HOST ACTION [name=value ...]
The API key is read from secrets.yaml (api_encryption_key). Values: true/false
are booleans, anything else an integer.
"""
import asyncio
import re
import sys

from aioesphomeapi import APIClient


async def main():
    host, action, *pairs = sys.argv[1:]
    key = None
    for line in open("secrets.yaml"):
        m = re.match(r'\s*api_encryption_key:\s*"?([^"\s]+)"?', line)
        if m:
            key = m.group(1)
    client = APIClient(host, 6053, None, noise_psk=key)
    await client.connect(login=True)
    _, services = await client.list_entities_services()
    svc = next((s for s in services if s.name == action), None)
    if svc is None:
        print("no such action; have:", ", ".join(s.name for s in services))
        await client.disconnect()
        return 1
    data = {}
    for p in pairs:
        name, value = p.split("=", 1)
        data[name] = value == "true" if value in ("true", "false") else int(value)
    r = client.execute_service(svc, data)
    if asyncio.iscoroutine(r):
        await r
    await asyncio.sleep(0.3)
    await client.disconnect()
    return 0


sys.exit(asyncio.run(main()))
