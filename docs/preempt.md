# Preempt

`Preempt` marks the point where a new branch of a reactive tree starts. Without it,
a reactive node can only halt the siblings of a child *after* that child returned
RUNNING, so an asynchronous action started in `onStart()` runs for a moment next to
the action that is about to be preempted (issue #1031). With the ROS action wrappers
that means a new goal is sent before the previous one is cancelled.

Wrap the action that starts the new branch, and the RUNNING branches of the reactive
ancestors above it are halted first:

```xml
<ReactiveSequence>
  <Fallback>
    <BatteryOk/>
    <Preempt>
      <GotoCharging/>
    </Preempt>
  </Fallback>
  <GotoKitchen/>
</ReactiveSequence>
```

When `battery_ok` turns false, `GotoKitchen` is halted before `GotoCharging` starts.

The preemption runs on the first tick of `Preempt` in each activation, that is,
whenever the node is not already `RUNNING` or completed. It walks up through the
parent chain across `SubTree` boundaries up to the root, halting `RUNNING` siblings
of every `ReactiveSequence` and `ReactiveFallback` on the path, and stops if it hits
a `Parallel` or `ParallelAll` boundary (whose children are allowed to run concurrently).
`Preempt` is opt-in: a tree that does not use it behaves exactly as before.

## Usage caveats

- **Place `Preempt` strictly after its guard condition:** `Preempt` halts reactive
  ancestors unconditionally on entry. For example, place `_skipIf` on `<Preempt>`
  itself (not on `<Preempt>`'s child), and avoid wrapping a direct child of
  `ReactiveFallback` that returns `FAILURE` immediately while a sibling is `RUNNING`
  — otherwise the running sibling will be halted before preemption is actually warranted.
- **Asynchronous / remote cancellation (e.g. ROS actions):** `Preempt` guarantees that
  `halt()` / `onHalted()` on the running sibling returns before `Preempt`'s child
  begins ticking, not that an external server finishes processing a cancel request
  before the new action starts.

Note that `Preempt` is a builtin node, so registering a custom node with that ID will
now throw.
