# AGENTS.md

This file provides guidance to Codex (Codex.ai/code) when working with code in this repository.

## What This Project Is

A traffic simulation system with two independent implementations of the same core concept:

1. **C backend** (`backend.c`) — discrete time-step engine that writes per-step snapshots to `data.json`
2. **Frontend** (`index.html` + `script.js` + `styles.css`) — canvas-based real-time animation that acts as a visualizer by reading simulation state directly from `data.json`

## Building and Running the C Backend

Compile with gcc (requires `libm`):

```sh
gcc -o sim backend.c -lm
./sim
```

This runs 60 time steps, prints step-by-step logs to stdout, writes all snapshots to `data.json`, and prints a final metrics report. The simulation uses a deterministic seed (`srand(42)`), so output is reproducible.

To compile with warnings:

```sh
gcc -Wall -Wextra -o sim backend.c -lm
```

## Running the Frontend

Open `index.html` directly in a browser — no build step or server required. Use Start / Pause / Reset to control the animation.

## Architecture

### C Backend (`backend.c`)

**Simulation topology:** 8 roads, 4 intersections in a branching linear corridor:

```
[R0]-->[I0]-->[R1]-->[I1]-->[R2]-->[I2]-->[R3]  (main corridor)
             |               |
            [R4]            [R5]
             |
[R6]-->[I3]--+
```

Entry roads: R0, R6. Exit roads: R3, R7.

**Per-step simulation loop order:**
1. `updateSignals` — rotate green phases; decrement emergency override counters
2. `addVehicles` — deterministic arrivals (2–4 normal + 1 emergency every 10 steps)
3. `moveVehicles` — advance vehicles, transfer between roads at intersections, remove completed trips
4. `enforceSafeDistance` — clamp positions to maintain `SAFE_DISTANCE=10` units gap
5. `handleEmergency` — promote emergency vehicles to queue front, set 3-step signal override
6. `detectSpillback` — freeze upstream vehicles when a road is at capacity
7. `updateCongestion` — recompute congestion levels, cap speeds proportionally
8. `recordMetrics` — update averages
9. `writeJSON` — append current snapshot to `data.json`

**Key data structures:** `Vehicle`, `Road` (with FIFO `Queue`), `Intersection`, `Metrics` — all declared as global static arrays.

### Frontend (`script.js`)

Runs a canvas animation loop via `requestAnimationFrame` to visualize the traffic network. It fetches the simulation snapshots from `data.json` and interpolates vehicle movements smoothly between discrete time steps.

Dashboard metrics (congestion %, queue length, completed trips, etc.) and event logs are directly populated from the backend's recorded data to ensure absolute consistency between the C engine and the browser UI.
