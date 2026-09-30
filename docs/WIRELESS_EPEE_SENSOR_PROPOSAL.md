# Wireless Epee Sensor Proposal

## Status

This document records a possible future design. It is not an implemented or
approved protocol specification. Packet fields, timing, source selection, and
electrical behavior must be reviewed and tested before implementation.

## Objective

Add an optional wireless epee sensing mode while preserving the existing:

- wired `MultiWeaponSensor` input
- fencing state machine behavior
- UART matrix output
- OPP2/MQTT publishing
- AutoRef processing
- score, light, buzzer, and lockout handling

The operator would select one input source:

1. **Wired** - existing weapon sensor controls hit data.
2. **Wireless** - ESP-NOW sensor packets control hit data and wired sensor
   light events are ignored.

Changing source should only be allowed while the timer is stopped and no hit
lights are active. The selection can be stored in NVS.

## Recommended Prototype Hardware

Use one transmitter per fencer based on the **Seeed Studio XIAO ESP32-C3**.

Reasons:

- ESP-NOW support compatible with the scoring apparatus ESP32
- small physical size (approximately 21 x 18 mm)
- external 2.4 GHz antenna connection
- integrated lithium battery charging
- sufficient GPIO and ADC resources for an epee prototype
- lower power consumption than a full-size ESP32 development board

Suggested parts for each transmitter:

- Seeed Studio XIAO ESP32-C3
- protected 3.7 V LiPo battery, approximately 600-1000 mAh
- compatible epee three-pin socket
- dual comparator such as MCP6562 or TLV3202
- precision resistor excitation and threshold network
- series input protection resistors
- low-capacitance ESD protection
- physical power switch and battery indication
- external 2.4 GHz antenna positioned away from the fencer's body
- insulated enclosure with connector strain relief

For a later custom PCB, use an ESP32-C3-MINI-1 module after the sensing method
has been validated.

Weapon lines must not connect directly to ESP32 GPIO pins. The analog front end
must limit current, tolerate static discharge, and remain stable while the radio
is transmitting.

## Existing Epee Behavior to Preserve

The current wired implementation performs more than simple tip-switch
detection. Important behavior includes:

- approximately 160 ohm tip-contact threshold
- approximately 250 ohm guard and piste checks
- 6 ms epee contact debounce
- double-hit timing correction
- epee lockout timing
- weapon leakage indication
- opponent guard and piste hit rejection

The wireless implementation must be tested against the wired implementation,
not only against a simple switch fixture.

## Important Electrical Limitation

Two independent transmitters that only detect their local A-B tip closure can
demonstrate wireless hit transmission, but they cannot fully reproduce grounded
opponent-guard and piste rejection.

A competition-correct implementation requires each transmitter to monitor the
relevant A, B, and C conductors and cooperate with the other transmitter. A
controlled or coded low-voltage excitation method may be required to classify:

- valid target contact
- opponent guard contact
- piste contact
- weapon leakage
- simultaneous hits inside the lockout interval

This electrical classification is the main research risk. ESP-NOW transport is
not the difficult part.

## Firmware Integration

The apparatus already initializes ESP-NOW in `RepeaterSender` and uses UART2
for the matrix display:

- apparatus UART2 RX: GPIO16
- apparatus UART2 TX: GPIO17
- baud rate: 115200

UART and ESP-NOW can operate concurrently.

The current `OnDataRecvMaster()` callback is an available ESP-NOW receive hook.
It must not call the fencing state machine directly. The callback should only:

1. validate packet size, version, piste ID, and sender MAC
2. reject duplicate or stale sequence numbers
3. copy the packet into a small FreeRTOS queue

A normal Core 0 task should consume the queue and inject accepted light changes
into the same FSM light path used by `MultiWeaponSensor`. Downstream FSM events
then continue through the existing UART matrix, MQTT, AutoRef, display, score,
and buzzer paths.

## ESP-NOW Channel Constraint

ESP-NOW and Wi-Fi share one 2.4 GHz radio and must use the same channel.

When the apparatus is connected to an external Wi-Fi router, its AP follows the
router channel. A wireless sensor should therefore:

1. scan for the apparatus `Piste_xxx` access point
2. read its current channel
3. set its ESP-NOW radio to that channel
4. send only to the configured apparatus MAC address

An external antenna is recommended because a fencer's body can significantly
attenuate 2.4 GHz signals.

## Proposed Packet Content

The exact wire format is intentionally not finalized. A future packet should at
least contain:

- fixed magic value
- protocol version
- piste ID
- transmitter side (left or right)
- weapon type
- light/contact state
- monotonically increasing sequence number
- transmitter battery status
- integrity check or authenticated ESP-NOW peer configuration

Packets should be sent on state changes and repeated a small number of times.
A modest heartbeat should report link and battery health without continuously
streaming ADC samples.

## Source Selection and Failure Behavior

Explicit source selection is preferred over automatic switching during a bout.
Automatic fallback could unexpectedly allow the wired sensor to overwrite a
wireless hit or clear its lights.

Recommended behavior:

- `Wired` mode ignores wireless hit packets.
- `Wireless` mode ignores wired `EVENT_LIGHTS` input.
- Loss of wireless heartbeat stops new hit acceptance and reports a visible
  fault; it does not silently switch sources during active fencing.
- Source changes require stopped time and cleared lights.

## Development Stages

1. Build two XIAO ESP32-C3 prototypes that detect local A-B tip closure.
2. Validate ESP-NOW latency, ordering, duplicate filtering, range, battery life,
   and double-hit timing.
3. Add explicit wired/wireless source selection on the apparatus.
4. Develop A/B/C guard and piste discrimination.
5. Compare wireless and wired decisions using identical contact fixtures.
6. Test radio behavior while AP, STA, MQTT, UART, and ESP-NOW are active.
7. Design a custom ESP32-C3-MINI-1 PCB only after electrical validation.

The A-B-only prototype is useful for transport and timing experiments, but it
must not be described as competition-correct until guard, piste, resistance,
debounce, and lockout tests pass.