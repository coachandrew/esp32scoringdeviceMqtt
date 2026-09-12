# ESP-NOW Pool Control Protocol

## Status

First protocol slice for the two-machine pool test. The legacy repeater `EVENT` packet remains unchanged.

Test target:

```text
Master: Piste 5
Slave:  Piste 8
Transport: ESP-NOW
```

## Separation from legacy repeater events

The existing `struct_message` in `src/RepeaterDefs.h` continues to carry live display events:

```text
score, timer, lights, cards, priority, weapon
```

The new pool-control packet is a separate type. It carries pool and bout identity and must not be interpreted by the legacy repeater event path.

## Packet contract

Defined in `src/PoolControlProtocol.h`.

Every packet contains:

- Magic and protocol version
- Message sequence
- Event ID
- Pool ID
- Flight number
- Globally unique bout ID
- Source and target piste IDs
- Left and right fencer IDs
- Scores
- Cards
- Timer snapshot
- Bout status

The packet is fixed-size and packed for ESP-NOW transport. Fencer names are intentionally not in this first packet; names belong to roster/assignment metadata and can be added through a separate message later.

## Message kinds

```text
ASSIGN_BOUT
BOUT_ASSIGNED
BOUT_COMPLETE
RESULT_ACCEPTED
```

## Assignment direction

```text
Master Piste 5 -> Slave Piste 8
```

An assignment identifies the active pool bout:

```text
Event: 42
Pool: P1
Flight: 1
Bout: 2
Target piste: 8
Left fencer: 2
Right fencer: 9
```

The slave accepts an assignment only when the packet is valid and its target piste matches its configured piste ID.

## Completion direction

```text
Slave Piste 8 -> Master Piste 5
```

The slave returns the same event, pool, flight, bout, piste, and fencer identities with final score, cards, timer, and `COMPLETE` status.

The master must validate the identity against its assignment before accepting the result. A repeated packet with the same event and bout identity is a duplicate, not a second result.

## Planned implementation sequence

1. Keep legacy live event packets unchanged.
2. Add role-aware ESP-NOW receive/send routing.
3. Start the full local fencing state machine in `SLAVE` role; existing repeater mode remains display-only for compatibility.
4. Route `ASSIGN_BOUT` into the slave local state machine.
5. Route `BOUT_COMPLETE` into the master result engine.
6. Send `RESULT_ACCEPTED` back to the slave.
7. Connect the master pool schedule and matrix to the accepted results.

This document describes the packet contract only. Assignment routing and result handling are not yet enabled by the first protocol slice.
