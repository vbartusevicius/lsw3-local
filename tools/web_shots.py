#!/usr/bin/env python3
"""Checks and photographs the logger's web page in every scene of tools/web_mock.py. The checks are in tools/web_probe.js.

  python3 tools/web_shots.py                                    # everything
  python3 tools/web_shots.py --only day,apply --widths 1200     # some scenes or behaviours
  python3 tools/web_shots.py --part 1/4 --out DIR               # a part of it, to run several at the same time

Needs Docker: docker build -t lsw3-webshots -f tools/web_shots.Dockerfile tools
"""
import argparse
import re
import subprocess
import sys
from pathlib import Path

from web_mock import SCENES

ROOT = Path(__file__).resolve().parent.parent
PROBE = ROOT / "tools" / "web_probe.js"


def main():
    behaviours = re.findall(r"^  '?([\w-]+)'?: \['", PROBE.read_text(), re.M)
    everything = [s for s in SCENES if s != "unreachable"] + behaviours
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--only", default=",".join(everything), metavar="A,B")
    ap.add_argument("--part", default="1/1", metavar="N/M")
    ap.add_argument("--widths", default="1200,768,390,360")
    ap.add_argument("--page", type=Path, default=ROOT / "firmware" / "openbeken" / "web" / "solar.html", help="check.sh gives the minified one")
    ap.add_argument("--out", type=Path, default=ROOT / "build" / "reports" / "web")
    args = ap.parse_args()
    unknown = set(args.only.split(",")) - set(everything)
    if unknown:
        ap.error(f"unknown: {', '.join(sorted(unknown))}. There are: {', '.join(everything)}")
    part, parts = map(int, args.part.split("/"))
    jobs = args.only.split(",")[part - 1::parts]
    args.out.mkdir(parents=True, exist_ok=True)
    for old in args.out.glob("*.png"):
        old.unlink()

    # Page, simulator and browser share one container without a network: through Docker's own, one page load in 200 hung
    script = """python3 -B /r/tools/web_mock.py --port 8080 --page /page.html >/dev/null &
        until python3 -c 'import socket; socket.create_connection(("localhost", 8080))' 2>/dev/null; do sleep 0.2; done
        node /r/tools/web_probe.js http://localhost:8080 /out "$@" """
    result = subprocess.run(
        ["docker", "run", "--rm", "--init", "--network", "none", "-e", "NODE_PATH=/usr/lib/node_modules",
         "-v", f"{ROOT}:/r:ro", "-v", f"{args.page.resolve()}:/page.html:ro", "-v", f"{args.out.resolve()}:/out", "lsw3-webshots", "timeout", "900", "bash", "-c", script, "bash",
         args.widths, ",".join(jobs)], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    print(result.stdout)
    return 0 if result.returncode == 0 and result.stdout.endswith("DONE\n") and "FAIL " not in result.stdout else 1


if __name__ == "__main__":
    sys.exit(main())
