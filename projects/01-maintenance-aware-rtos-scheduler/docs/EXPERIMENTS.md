# Experiments

## Goal

Compare two RTOS scheduling policies under recurring maintenance windows:

- `naive`
  Always enqueue sensor work.
- `aware`
  Skip non-critical jobs while maintenance is active.

## Runtime setup

- job release period: `100 ms`
- report period: `500 ms`
- maintenance cycle: `1200 ms`
- maintenance duration: `450 ms`
- queue length: `6`
- total releases: `30`
- deadline: `260 ticks`

## Artifacts

- raw log: [`../results/run_001.log`](../results/run_001.log)
- timeline data: [`../results/timeline.csv`](../results/timeline.csv)
- summary data: [`../results/summary.csv`](../results/summary.csv)

## Key results

| Policy | Processed | Skipped | Dropped | Deadline Misses | Avg Latency | Max Queue Depth |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| naive | 25 | 0 | 4 | 16 | 578.00 ticks | 6 |
| aware | 22 | 8 | 0 | 13 | 322.36 ticks | 3 |

## Interpretation

The `aware` policy processed fewer jobs because it intentionally skipped
non-critical work during maintenance windows. That tradeoff reduced queue
pressure and improved timing behavior:

- deadline misses fell from `16` to `13`
- average latency dropped from `578.00` to `322.36` ticks
- max queue depth fell from `6` to `3`
- queue overflow drops fell from `4` to `0`

This is exactly the kind of scheduling tradeoff the project is meant to show:
maintenance-aware policies may sacrifice some throughput, but they can protect
latency and reduce overload effects during constrained execution windows.
