# Maintenance-Aware RTOS Scheduler

This project is a FreeRTOS-based scheduling study built on top of the
[`FreeRTOS-Kernel`](../../FreeRTOS-Kernel) POSIX port.

Instead of only demonstrating that tasks can run, the project models a more
realistic embedded problem:

- a sensor task periodically releases jobs
- the system enters recurring maintenance windows
- two policies are compared:
  - `naive`: always enqueue work
  - `aware`: skip non-critical work during maintenance
- processing tasks execute jobs and track deadline misses

The goal is to show how maintenance-aware scheduling can reduce backlog and
deadline misses under constrained execution windows.

## Why this project

This project connects:

- RTOS fundamentals
- scheduling behavior
- queue and timer usage
- maintenance-aware decision making

It is intentionally closer to a systems experiment than a toy RTOS hello-world.

## Architecture

```mermaid
flowchart LR
    A[Sensor Task] --> B[Naive Queue]
    A --> C[Aware Queue]
    D[Maintenance Timers] --> E[Event Group: MAINTENANCE]
    E --> A
    E --> F[Naive Processor]
    E --> G[Aware Processor]
    B --> F
    C --> G
    F --> H[Metrics]
    G --> H
    I[Reporter Task] --> H
    J[Supervisor Task] --> H
```

## What the project measures

- total jobs released
- jobs enqueued per policy
- jobs skipped by aware policy
- jobs dropped due to queue pressure
- jobs processed
- deadline misses
- average latency
- max latency
- max observed queue depth

## Build

```sh
cmake -S . -B build
cmake --build build
```

## Run

```sh
./build/maintenance_aware_rtos_scheduler
```

## Current expected behavior

- the naive policy keeps accepting work during maintenance windows
- the aware policy skips non-critical jobs during maintenance windows
- under reduced processing capacity, the aware policy should show fewer misses

## Files

- `main.c`: task, timer, queue, and metrics logic
- `CMakeLists.txt`: project build using `FreeRTOS-Kernel`
- [`FreeRTOSConfig.h`](./FreeRTOSConfig.h): POSIX-oriented RTOS configuration based on the official `Posix_GCC` demo

## Experiment artifacts

- [`results/run_001.log`](./results/run_001.log)
- [`results/timeline.csv`](./results/timeline.csv)
- [`results/summary.csv`](./results/summary.csv)
- [`docs/ARCHITECTURE.md`](./docs/ARCHITECTURE.md)
- [`docs/EXPERIMENTS.md`](./docs/EXPERIMENTS.md)

## First result snapshot

| Policy | Processed | Skipped | Dropped | Deadline Misses | Avg Latency | Max Queue Depth |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| naive | 25 | 0 | 4 | 16 | 578.00 ticks | 6 |
| aware | 22 | 8 | 0 | 13 | 322.36 ticks | 3 |

The `aware` policy deliberately processes fewer jobs, but that tradeoff reduces
queue pressure and improves timing behavior during maintenance windows.

![Average latency comparison](./docs/assets/avg_latency.svg)

![Queue depth and drops comparison](./docs/assets/queue_depth_and_drops.svg)

## Next useful upgrades

- automate multi-scenario experiment sweeps
- compare multiple maintenance durations
- compare multiple queue sizes
- compare fixed-priority variants against the current policy pair
