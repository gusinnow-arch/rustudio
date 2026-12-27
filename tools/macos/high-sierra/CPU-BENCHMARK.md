# Core 2 Duo CPU validation

The branch's normal two-core worker policies already avoid most excess
parallelism: mesh/composite workers and texture decoders each have one worker,
collision decomposition has one, the physics pool is only parallel for
sufficiently large worlds, and pose and character pools hold small groups
inline. Actor scripts execute at most two runnable Actors per batch on a
two-core machine. Their worker threads block for jobs. Networking uses
single-thread Tokio runtimes. Luau's optional native code generation checks
AVX support before enabling itself; Core 2 uses the interpreter.

Do not turn every worker off, reduce the simulation tick rate, impose more
CPU cache limits, or disable collision/physics features to improve a counter.
Measure first. Separate background jobs can still contend for the same two
cores during asset loading, physics and rendering. The legacy graphics
profile sets a 30 FPS default display cap, so compare CPU work time and the
99th-percentile frame interval, not just average FPS at that cap.

On the real High Sierra Mac use a trusted, non-networked local test place,
not a downloaded script from strangers. Work from a copy of the place.
Keep power, viewport size, camera, rendering settings and scene fixed; leave
the window in front. Stop other applications and background jobs. First
load the place once to fill asset and shader caches. Use an existing Python
3 interpreter to run:

```sh
python3 tools/macos/high-sierra/benchmark-cpu.py \
  /path/to/rustudio.app/Contents/MacOS/rustudio /path/to/local-copy.rbxl results
```

This runs three 20-second windows per mode/variant, plus warm-up and loading;
it tests only the existing worker-count controls, one at a time. Review
`results/meta.json`, `summary.json`, each raw frame-time report and console log.
One trial is sufficient to check that the harness works, not to draw a
performance conclusion. For narrow measurement use `--mode play --variant
baseline physics1 --trials 3`. Run with `--fps 60` only if comparing the
throughput limits independently of the 30 FPS default. Do not mix the results.

Test at least:
- a small map with few parts, no script workers, editor and play;
- a local map with many moving parts and contacting/aligned bodies;
- animated rigs and long-running Luau scripts with representative workloads;
- complex mesh selection and asset import, separately from steady-state frames.

Keep only a change that reproducibly lowers frame-work cost or tail latency
without wrong physics, broken assets, input or UI. A cap of 30 FPS has a
33.3 ms frame budget; report p99 and 1%-low alongside average FPS. In Activity
Monitor record total process CPU (%) and peak memory during each test.
For an idle editor, leave mouse and keyboard untouched for 60 s and record
total CPU separately (the bench intentionally requests frames). Test editing
and playback separately; physical High Sierra GPU support and responsiveness
still require a real Mac.

No measured old-Mac FPS is implied by these instructions.
