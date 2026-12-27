#!/usr/bin/env python3
"""Copy the logger's second flash chip (8 MB) over Wi-Fi. Reading only: the logger has no code that could change it.

  python3 tools/backup_spiflash.py LOGGER OUTPUT.bin
"""
import sys
import time
import urllib.request

SIZE, PART = 8 * 1024 * 1024, 64 * 1024


def fetch(host, start):
    for attempt in range(5):
        try:
            with urllib.request.urlopen(f"http://{host}/spiflash?from={start}&count={PART}", timeout=30) as answer:
                data = answer.read()
            if len(data) == PART:
                return data
        except OSError as error:
            print(f"0x{start:06x}: {error}, trying again")
        time.sleep(2)
    sys.exit(f"no complete answer for 0x{start:06x}")


host, output = sys.argv[1:]
began = time.time()
with open(output, "xb") as file:
    for start in range(0, SIZE, PART):
        file.write(fetch(host, start))
        if start // PART % 16 == 15:
            print(f"{(start + PART) // 1024 // 1024} MB after {time.time() - began:.0f} s", flush=True)
