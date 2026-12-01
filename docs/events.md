# Alarm events

A rule with `event` also sends a VSCP event when its alarm starts and when it clears. The daemon passes them on like any other event: to its clients (VSCP Works, a web page), to other drivers, to nodes with a decision matrix that switch on a siren.

```json
"event": true
```

sends **CLASS1.ALARM, Alarm occurred** (class 1, type 2) when the alarm starts, and **CLASS1.ALARM, Alarm reset** (type 13) when it clears. The data is three bytes:

| Byte | What |
| --- | --- |
| 0 | `index` (the "alarm byte", 0 by default) |
| 1 | `zone`: from the setting, else the zone of the event that caused the alarm, else 0 |
| 2 | `subzone`: likewise |

The event has the driver's GUID (`guid` in the daemon's driver entry), the rule's `priority`, and the time as a Unix time in nanoseconds.

## Settings

```json
"event": { "index": 1, "zone": 5, "subzone": 0, "priority": 0 }
```

| Setting | Default | What |
| --- | --- | --- |
| `class`, `type` | `VSCP_CLASS1_ALARM`, `VSCP_TYPE_ALARM_ALARM` | The event when the alarm starts; numbers or tokens |
| `clear-class`, `clear-type` | `class`, `VSCP_TYPE_ALARM_RESET` | The event when it clears. `"clear-type": false`: no event when it clears |
| `index`, `zone`, `subzone` | 0, event's, event's | Data bytes 0..2 |
| `data` | | A list of data bytes instead of index, zone, subzone |
| `priority` | 0 | 0 (highest) .. 7 |
| `enable` | `true` | `false` turns it off (also one given in `defaults`) |

A warning instead of an alarm:

```json
"event": { "type": "VSCP_TYPE_ALARM_WARNING", "clear-type": false }
```

Reminders (`repeat`) send no event. With `min-interval`, alarms that are not notified still send their event.

The driver also gets its own alarm events back from the daemon: a rule can count them ("more than 10 alarms in a minute").
