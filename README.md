# freertos-systems-lab

A focused C portfolio for RTOS-oriented systems experiments built around real
FreeRTOS codebases and scheduling studies.

## Current project line

1. [`projects/01-maintenance-aware-rtos-scheduler`](./projects/01-maintenance-aware-rtos-scheduler)

This first project studies how a maintenance-aware scheduling policy behaves
under recurring maintenance windows in a FreeRTOS POSIX environment.

## Why this repo exists

This repo is meant to sit between:

- pure OS / RTOS fundamentals
- firmware-style coordination problems
- scheduling ideas connected to maintenance-aware decision making

Instead of only showing that FreeRTOS tasks can run, the goal is to build
projects that compare policies, record metrics, and explain trade-offs.
