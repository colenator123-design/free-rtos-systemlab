# Resume Notes

## Repo focus

`freertos-systems-lab` is a dedicated RTOS-oriented project repo focused on
task scheduling, queue behavior, timer-driven coordination, and policy
comparison using real FreeRTOS codebases.

## Current representative project

### Maintenance-Aware RTOS Scheduler

Built a FreeRTOS-based scheduling study that compares a naive policy against a
maintenance-aware policy under recurring maintenance windows. The project uses
real RTOS tasks, queues, event groups, and software timers, and records
latency, queue depth, dropped jobs, and deadline misses to show trade-offs
between throughput and system stability.
