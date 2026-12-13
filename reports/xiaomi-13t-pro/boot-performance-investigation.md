# Boot Latency Regression Investigation & Controlled Benchmark (Xiaomi 13T Pro)

## Executive Summary

A controlled 20-boot comparison across **E4**, **P3**, **P4**, and **P6** (5 consecutive boots per configuration under identical conditions, plus a 15-second Perfetto boot trace and app-reopen reconnect test) established three key facts:

1. **P6 did NOT introduce a boot regression — it is the fastest and most reliable configuration tested.**
   - **P6 warm median:** **`11.50 s`** (warm mean `11.61 s`, **5/5 clean boots**, well under the 20 s target).
   - **P3 warm median:** `11.80 s` (warm mean `11.75 s`, 5/5 clean).
   - **E4 warm median:** `13.17 s` (warm mean `13.05 s`, **1/5 hung >75 s** on Apple logo).
   - **P4 warm median:** `13.66 s` (warm mean `14.21 s`, **1/5 hung >75 s** on Apple logo).
2. **Root causes of the prolonged splash / Apple logo experience:**
   - **Cold `pipelineCacheUUID` on first boot after driver rebuild:** Rebuilding `libvulkan_panfrost.so` changes PanVK's `pipelineCacheUUID`, causing Boot #1 to compile pipelines into a new `reims-vgpu-rt/pipelines-<uuid>` file (`+2.9 s` on P6: `14.41 s` cold #1 vs `11.50 s` warm; `+5.1 s` on E4: `18.24 s` cold #1 vs `13.17 s` warm). Additionally, `reims-vgpu-rt` retains only the 4 most recent `pipelines-*` files, so cycling through multiple driver builds evicts older UUIDs.
   - **Intermittent ~10% Apple-logo stall (`E4 #4` and `P4 #4`, >75 s):** On both hung boots, the Apple logo appeared normally at `4.2–4.8 s`, after which `cameracaptured` submitted bursts of camera Metal pipelines to `gpu-host` (driving `gpuhost_rss` from `~540 MB` up to **`873–946 MB`**) while `home-ready` failed to fire within 75 s. Because this occurred identically on **E4** (baseline without any P3/P4/P6 sync patches), it is an existing upstream boot race, not a P6 regression.
3. **App reopen / reconnect verified:** Reopening iDroid while a healthy guest is running takes **`203 ms`** (`unnecessarilyRebooted = false`) and reconnects without restarting the guest.

## Controlled 20-Boot Stage-by-Stage Comparison

All measurements collected via `work/diag/perf/boot_bench.py` (full raw data in [boot-benchmark-results.json](boot-benchmark-results.json)):

| Config | Cold #1 (`home-ready`) | Warm Median (`#2–#5`) | Warm Mean | `killAll` | `gpu-host` + PanVK up | `panel link` | 1st Apple Logo (`SF`) | Apple Logo → Home | `gpuRSS` (warm) | Hangs (`>75 s`) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| **E4** | `18.24 s` | `13.17 s` | `13.05 s` | `3–5 ms` | `681–994 ms` | `453–641 ms` | `5.95 s` | `7.22 s` | `540–796 MB` | **1 / 5 (`#4`)** |
| **P3** | `14.25 s` | `11.80 s` | `11.75 s` | `3–7 ms` | `675–761 ms` | `438–563 ms` | `4.34 s` | `7.18 s` | `503–749 MB` | `0 / 5` |
| **P4** | `11.80 s` | `13.66 s` | `14.21 s` | `3–5 ms` | `694–705 ms` | `484–531 ms` | `4.81 s` | `8.09 s` | `537–646 MB` | **1 / 5 (`#4`)** |
| **P6** | `14.41 s` | **`11.50 s`** | **`11.61 s`** | **`2–7 ms`** | **`667–732 ms`** | **`453–532 ms`** | **`4.45 s`** | **`7.17 s`** | **`516–569 MB`** | **`0 / 5`** |

## P6 Synchronization Audit (15-Second Perfetto Boot Trace)

Perfetto (`sched_switch`, `sched_waking`, `power/cpu_frequency`, `android.surfaceflinger.frametimeline`) on a full P6 boot confirmed zero synchronization regressions in `jim-panvk-timeline-wait-many.patch` or `jim-panvk-csf-1.18-event-driven.patch`:

- **`m2v-complete`:** `371` wakeups across the entire 15 s boot, `avg 0.07 ms`, `max 2.88 ms`, **0 runnable delays > 5 ms**.
- **`m2v-submit`:** `78` wakeups across 15 s, `avg 0.07 ms`, `max 1.07 ms`, **0 runnable delays > 5 ms**.
- **`libgpuhost.so`:** `avg 0.12 ms`, `max 10.85 ms`, **0 runnable delays > 16 ms**.

## Where the 11.5 s Warm Boot Time Goes (Perfetto CPU Breakdown)

| Phase / Process | Time / CPU | Notes |
| --- | --- | --- |
| Android `am start` → `killAll` → `gpu-host` + PanVK → `ikernel` | `~0.9 s` | `killAll = 3 ms`, `gpuUp = 700 ms`, `ikernel = +140 ms` |
| `panel link` → 1st visible Apple logo (`backboardd` init) | `~3.9 s` | Guest `launchd` + `backboardd` bring-up |
| Apple logo → `home-ready` (`SpringBoard` + daemons) | `~7.1 s` | `SpringBoard` (`9.28 s` CPU), `chronod` (`5.79 s`), `launchd` (`3.21 s`), `audiomxd` (`3.01 s`), `kswapd0` (`2.62 s`), `locationd` (`2.51 s`), `reims-vgpu.grap` (`2.39 s`), `runningboardd` (`2.10 s`), `PosterBoard` (`1.97 s`), `cameracaptured` (`1.82 s`) |

## Shader Cache & Memory Pressure Findings

- **Warm boots hit 100% cache:** On P6 boots `#2–#5`, `mesaFiles` delta was **`+0`** and `pipelines-<uuid>` size delta was **`0 KB`**.
- **Memory during boot vs long sessions:**
  - Clean boot: `MemAvailable = 4.75–4.88 GB`, `gpuhost_rss = 516–569 MB`, `SwapUsed = 3.19–3.34 GB`.
  - Prolonged 54-app-launch session: `gpuhost_rss` grows up to `1.93 GB` (touching shared `1024 MiB` surface RAM + `1024 MiB` control/resource region in `gpu-host`), causing `kswapd0` activity (`2.62 s` CPU during boot burst).
- **Upstream PR audit:** `#617` (`e8610d0`, shader worker reservation), `#600` (`78d374c`, lazy compute pipeline creation on Android), `#636` (`5e24e61`, `BootStats`), and `#356` (`837c33e`, `chronod` startup) are all already present in iDroid v0.7.1.
