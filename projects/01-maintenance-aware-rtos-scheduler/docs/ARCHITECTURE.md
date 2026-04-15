# Architecture

This project is built on top of the real [`FreeRTOS-Kernel`](../../../FreeRTOS-Kernel)
POSIX port rather than a hand-rolled scheduler simulation.

## System model

- `sensor task`
  Releases periodic jobs every 100 ms.
- `naive processor task`
  Always accepts work when queue space is available.
- `aware processor task`
  Skips non-critical jobs while maintenance is active.
- `maintenance timers`
  Periodically toggle a maintenance event bit.
- `reporter task`
  Emits periodic runtime metrics.
- `supervisor task`
  Stops the run and prints the final summary.

## RTOS primitives used

- `tasks`
- `queues`
- `event groups`
- `software timers`
- `mutex`

## Why maintenance matters here

During maintenance windows, processing cost is intentionally increased. This
creates a constrained execution period that behaves like a reduced-capacity
system. The `aware` policy trades some throughput for lower queue pressure and
better latency by skipping non-critical work during those windows.

## Data flow

```mermaid
flowchart LR
    A[Sensor Task] --> B[Naive Queue]
    A --> C[Aware Queue]
    D[Maintenance Start/End Timers] --> E[Event Group: MAINTENANCE_ACTIVE]
    E --> A
    E --> F[Naive Processing Task]
    E --> G[Aware Processing Task]
    B --> F
    C --> G
    F --> H[Metrics Store]
    G --> H
    I[Reporter Task] --> H
    J[Supervisor Task] --> H
```
