#!/usr/bin/env python3
"""Stand-ins for Pat, the modems and Hamlib in the store screenshots
(tools/store-screenshots.sh puts this folder first in PATH). They report
the pinned versions from scripts/versions.env and play a sample session
with placeholder calls (K1ABC, N0CALL-10). They never open a sound card,
serial port or radio."""
import os, re, socket, sys, time

name = os.path.basename(sys.argv[0])
args = sys.argv[1:]
env = {}
here = os.path.dirname(os.path.realpath(__file__))
for line in open(os.path.join(here, "..", "..", "scripts", "versions.env")):
    m = re.match(r'([A-Z_]+)="([^"$]*)"', line)
    if m: env[m.group(1)] = m.group(2)

def listen(*ports):
    socks = []
    for p in ports:
        s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        s.bind(("127.0.0.1", p)); s.listen(1); socks.append(s)
    time.sleep(300)

def say(text): print(time.strftime("%H:%M:%S"), text, flush=True)

if name == "pat":
    if "version" in args: print("Pat v%s (linux/arm64)" % env["PAT_VERSION"])
    elif "connect" in args:
        time.sleep(0.3); say("Connecting to N0CALL-10 (ardop)..."); time.sleep(0.8)
        say("Connected to N0CALL-10 (ardop)")
        print("K1ABC has 180 daily minutes remaining with N0CALL-10 (FN42AA)")
        print("CMS via N0CALL-10 >", flush=True)
        say("Transmitting [Net check-in] [offset 0]")
        print("7K3QX2PLM9ZD: 100% (398 bytes)", flush=True)
        time.sleep(2); say("Disconnected.")
elif name == "ardopcf":
    if "-h" in args: print("ardopcf Version %s" % env["ARDOP_REF"])
    else:
        port = next((int(a) for a in args if a.isdigit()), 8515)
        print("ardopcf listening on port %d" % port, flush=True)
        listen(port, port + 1)
elif name == "mercury":
    if "-V" in args: print("Mercury Version %s" % env["MERCURY_REF"].lstrip("v"))
    else: listen(8300, 8301)
elif name == "direwolf":
    if "-u" in args: print("Dire Wolf version 1.8.1")
    else: listen(8000, 8001)
elif name in ("rigctld", "rigctl"):
    if "--version" in args: print("%s Hamlib %s" % (name, env["HAMLIB_VERSION"]))
    elif "-l" in args:
        print(" Rig #  Mfg                    Model                   Version         Status      Macro")
        print("  2057  QRP Labs               QMX                     20250101.0      Stable      RIG_MODEL_QMX")
        print("  3091  Xiegu                  X6200                   20250101.0      Beta        RIG_MODEL_X6200")
    elif name == "rigctld": listen(4532)
