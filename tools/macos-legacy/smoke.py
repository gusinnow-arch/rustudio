#!/usr/bin/env python3
"""Exercise the actual bundled executable in a throwaway home, offline; no GPU claims."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

PLACE = '''<roblox version="4">
<Item class="Workspace" referent="1"><Properties><string name="Name">Workspace</string></Properties>
<Item class="Part" referent="2"><Properties><string name="Name">Marker</string><bool name="Anchored">true</bool></Properties></Item></Item>
<Item class="ServerScriptService" referent="3"><Properties><string name="Name">ServerScriptService</string></Properties>
<Item class="Script" referent="4"><Properties><string name="Name">Check</string><ProtectedString name="Source"><![CDATA[
if workspace:FindFirstChild("Marker") then print("HS_ENGINE_CHECK", 19 + 23) end
]]></ProtectedString></Properties></Item></Item></roblox>'''

def run(binary, report=None):
    binary=Path(binary).resolve(strict=True)
    with tempfile.TemporaryDirectory(prefix="rustudio hs smoke ") as tmp:
        root=Path(tmp)
        home=root/"disposable home"; home.mkdir()
        (root/"scene.rbxlx").write_text(PLACE)
        env={"PATH":"/usr/bin:/bin:/usr/sbin:/sbin","HOME":str(home),"TMPDIR":tmp,
             "DYLD_BIND_AT_LAUNCH":"1","RUSTUDIO_NO_SESSION":"1","RUSTUDIO_NO_AUDIO":"1",
             "RUSTUDIO_NO_DIALOG":"1","RUSTUDIO_NO_UPDATE_CHECK":"1","RUSTUDIO_CORE_SCRIPTS":"0",
             "RUSTUDIO_NO_STUDIO_FETCH":"1","RUSTUDIO_OFFLINE":"1","RUSTUDIO_TOOLBOX_OFFLINE":"1",
             "RUSTUDIO_HEADLESS_CHILD":"1"}
        def call(*args):
            p=subprocess.run([str(binary),*args],cwd=tmp,env=env,capture_output=True,
                             text=True,errors="replace",timeout=120)
            if p.returncode:
                raise RuntimeError(f"{args[0]} exited {p.returncode}: {p.stderr[-3000:]}")
            return p.stdout
        if "usage: rustudio" not in call("--help"):
            raise RuntimeError("executable did not identify itself")
        if "parts 1 (in Workspace 1, anchored 1," not in call("--stats","scene.rbxlx"):
            raise RuntimeError("failed to read the actual place or count the marker")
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
