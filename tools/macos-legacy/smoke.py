#!/usr/bin/env python3
"""Exercise the actual bundled executable in a throwaway home, offline; no GPU claims."""
import json
import re
from pathlib import Path
import subprocess
import sys
import tempfile

MARKER = '<Item class="Part" referent="2"><Properties><string name="Name">Marker</string><bool name="Anchored">true</bool></Properties></Item>'
PLACE = '''<roblox version="4">
<Item class="Workspace" referent="1"><Properties><string name="Name">Workspace</string></Properties>
@@MARKER@@</Item>
<Item class="ServerScriptService" referent="3"><Properties><string name="Name">ServerScriptService</string></Properties>
<Item class="Script" referent="4"><Properties><string name="Name">Check</string><ProtectedString name="Source"><![CDATA[
if workspace:FindFirstChild("Marker") then print("HS_ENGINE_CHECK", 19 + 23) end
]]></ProtectedString></Properties></Item></Item></roblox>'''
EMPTY = PLACE.replace('@@MARKER@@', '')
PLACE = PLACE.replace('@@MARKER@@', MARKER)

def run(binary, report=None):
    binary=Path(binary).resolve(strict=True)
    with tempfile.TemporaryDirectory(prefix="rustudio hs smoke ") as tmp:
        root=Path(tmp)
        home=root/"disposable home"; home.mkdir()
        (root/"scene.rbxlx").write_text(PLACE)
        (root/"control.rbxlx").write_text(EMPTY)
        env={"PATH":"/usr/bin:/bin:/usr/sbin:/sbin","HOME":str(home),"TMPDIR":tmp,
             "DYLD_BIND_AT_LAUNCH":"1","RUSTUDIO_NO_SESSION":"1","RUSTUDIO_NO_AUDIO":"1",
             "RUSTUDIO_NO_DIALOG":"1","RUSTUDIO_NO_UPDATE_CHECK":"1","RUSTUDIO_CORE_SCRIPTS":"0",
             "RUSTUDIO_NO_STUDIO_FETCH":"1","RUSTUDIO_OFFLINE":"1","RUSTUDIO_TOOLBOX_OFFLINE":"1",
             "RUSTUDIO_HEADLESS_CHILD":"1"}
        def call(*args):
            p=subprocess.run([str(binary),*args],cwd=tmp,env=env,capture_output=True,
                             text=True,errors="replace",timeout=120)
            if args[0] != "--help":
                print(f"{args[0]} {' '.join(args[1:])} (exit {p.returncode})\nstdout: {p.stdout[:3000]}\nstderr: {p.stderr[:3000]}", flush=True)
            if p.returncode:
                raise RuntimeError(f"{args[0]} exited {p.returncode}: {p.stderr[:3000]}")
            return p.stdout
        if "usage: rustudio" not in call("--help"):
            raise RuntimeError("executable did not identify itself")
        # Opening a place adds default services, including Terrain (an anchored
        # BasePart). Compare otherwise identical files rather than assuming no defaults.
        def stats(name):
            output = call("--stats", name)
            m = re.search(r"^parts (\d+) \(in Workspace (\d+), anchored (\d+), CanCollide off \d+\)$", output, re.M)
            if not m:
                raise RuntimeError(f"unrecognized stats for {name}: {output[-3000:]}")
            classes = dict((c, int(n)) for n, c in re.findall(r"^ *([0-9]+) (\w+)$", output, re.M))
            return tuple(map(int, m.groups())), classes
        before, control_classes = stats("control.rbxlx")
        after, scene_classes = stats("scene.rbxlx")
        if (tuple(b - a for a, b in zip(before, after)) != (1, 1, 1)
                or control_classes.get("Part", 0) != 0 or scene_classes.get("Part") != 1):
            raise RuntimeError(f"marker did not add exactly one anchored Workspace Part: {before} -> {after}")
        call("--playtest-only","scene.rbxlx","--no-render","--from-play",
             "--seconds","2","--result","result.json")
        data=json.loads((root/"result.json").read_text())
        lines=[s["text"] for s in data["output"]]
        if data.get("ended")!="seconds" or not any("HS_ENGINE_CHECK" in s and "42" in s for s in lines):
            raise RuntimeError(f"headless Play never executed the local Luau marker: {lines[-8:]}")
        if (root/"scene.rbxlx").read_text()!=PLACE:
            raise RuntimeError("smoke unexpectedly changed the place")
        if report is not None:
            Path(report).write_text(json.dumps(data,indent=2))
    print("PASS: bundle loads, fixture parses, Luau executes during no-render Play. No GUI/GPU test.")

if __name__=="__main__":
    run(*sys.argv[1:])
