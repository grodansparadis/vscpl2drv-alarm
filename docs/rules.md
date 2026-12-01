# Rules

A rule picks events with `match`, and raises an alarm when its `condition` is met. Each alarm is sent to the channels in `notify`, and, with `event`, as a VSCP [alarm event](events.md).

```json
{
  "name": "Freezer too warm",
  "match": { "events": ["VSCP_CLASS1_MEASUREMENT:VSCP_TYPE_MEASUREMENT_TEMPERATURE"],
             "guids": ["FF:FF:FF:FF:FF:FF:FF:FE:00:00:00:00:00:00:00:01"], "sensorindex": 0 },
  "condition": { "type": "measurement", "max": -15, "for": 600, "hysteresis": 1 },
  "notify": ["mail", "telegram"],
  "message": "{{node}} is {{value}} °C (max {{max}})",
  "repeat": 3600
}
```

## match

All parts are optional; an event must fit all that are given.

| Setting | What |
| --- | --- |
| `events` | A list of `"class"` or `"class:type"`. Numbers (`"10:6"`, `"0x0a:6"`) or the tokens of [vscp-class.h](https://github.com/grodansparadis/vscp/blob/master/src/vscp/common/vscp-class.h) and [vscp-type.h](https://github.com/grodansparadis/vscp/blob/master/src/vscp/common/vscp-type.h), any case. `*` is any (`"VSCP_CLASS1_ALARM:*"`) |
| `guids` | A list of node GUIDs. A byte can be `*`: `FF:FF:FF:FF:FF:FF:FF:FE:00:00:00:00:00:00:00:*` is every node of that interface |
| `sensorindex` | Only measurements from this sensor index |
| `unit` | Only measurements in this unit (as in the event: 0 is the default unit of the type, for temperatures 1 is °C) |
| `zone`, `subzone` | Only events for this zone/subzone (measurement zone classes, CLASS2.MEASUREMENT_STR/FLOAT, and the alarm, security, information and control classes) |

A measurement value is compared in the unit the node sends it in.

## condition

### measurement: a value out of bounds

```json
"condition": { "type": "measurement", "min": 2, "max": 8, "for": 300, "hysteresis": 0.5 }
```

| Setting | What |
| --- | --- |
| `min`, `max` | The allowed range; one of them or both. A value below `min` or above `max` is out of bounds |
| `for` | Seconds the value must be out of bounds before the alarm (0: at once). A value back within the limits before that cancels it |
| `hysteresis` | The alarm clears when the value is back within `min + hysteresis` .. `max - hysteresis` |

Only measurement events are looked at: all the measurement classes the VSCP helper library decodes (CLASS1.MEASUREMENT and X1-X4, MEASUREMENT32/64, the zone classes, CLASS1.DATA, CLASS2.MEASUREMENT_STR and _FLOAT, and their CLASS2.LEVEL1 versions).

### count: an event too often

```json
"condition": { "type": "count", "count": 10, "within": 60 }
```

An alarm when more than `count` matching events come within `within` seconds (a sliding window). It clears when the window holds `count` or fewer again. `"count": 0` alarms on every matching event ("tell me when this happens"), and clears `within` seconds after the last one.

### missing: an event that does not come

```json
"condition": { "type": "missing", "within": 300 }
```

An alarm when no matching event has come for `within` seconds. It clears when one comes. Typical: node heartbeats (`VSCP_CLASS1_INFORMATION:VSCP_TYPE_INFORMATION_NODE_HEARTBEAT`).

With `"per": "guid"`, every node is watched on its own. The nodes given in full in `match.guids` are watched from the start, so a node that never sends anything also gives an alarm; other nodes are watched from their first event.

## per: one alarm, or one per node or sensor

| Value | What |
| --- | --- |
| `rule` (default) | One state for the rule: one alarm, whatever node sent the event |
| `guid` | One per node: each node has its own alarm |
| `sensor` | One per node and sensor index |

## Notifications

| Setting | Default | What |
| --- | --- | --- |
| `notify` | | Channel names (a list or one name) |
| `message` | per condition | The text of the alarm and of reminders |
| `clear-message` | per condition | The text when the alarm clears |
| `subject` | `{{state}}: {{name}}` | The subject of e-mails |
| `notify-clear` | `true` | Also notify when the alarm clears |
| `repeat` | 0 | Seconds between reminders while the alarm stays active; 0: no reminders |
| `min-interval` | 0 | At most one notification every so many seconds for the same rule (and node/sensor); alarms in between are logged and their alarm events still sent |

The defaults are:

| Condition | Alarm | Cleared |
| --- | --- | --- |
| measurement | `{{state}}: {{name}} - {{node}}, sensor {{sensorindex}}: {{value}} (limits {{min}} .. {{max}}) at {{time}}` | `{{state}}: {{name}} - {{node}}, sensor {{sensorindex}}: {{value}} (after {{duration}} s)` |
| count | `{{state}}: {{name}} - {{node}} sent class {{class}} type {{type}} more than {{limit}} times within {{within}} s at {{time}}` | `{{state}}: {{name}} - {{node}} (after {{duration}} s)` |
| missing | `{{state}}: {{name}} - nothing from {{node}} for {{seconds}} s at {{time}}` | `{{state}}: {{name}} - {{node}} sends again (after {{duration}} s)` |

### Placeholders

| Placeholder | Value |
| --- | --- |
| `{{name}}` | The rule's name |
| `{{state}}` | `ALARM`, `STILL ACTIVE` (reminders) or `CLEARED` |
| `{{time}}` | Local date and time, `2026-12-01 14:03:12` |
| `{{node}}` | The node's name from `nodes`, or its GUID |
| `{{guid}}` | The node's GUID |
| `{{class}}`, `{{type}}`, `{{class-token}}` | The event's class and type numbers, and the class token (`VSCP_CLASS1_MEASUREMENT`) |
| `{{value}}`, `{{unit}}`, `{{sensorindex}}` | The measurement |
| `{{zone}}`, `{{subzone}}` | Zone and subzone, when the event has them |
| `{{data}}` | The event's data bytes as hex |
| `{{min}}`, `{{max}}`, `{{for}}` | The measurement condition |
| `{{count}}`, `{{limit}}`, `{{within}}` | Events in the window, the condition's count and within |
| `{{seconds}}` | Seconds since the last matching event |
| `{{duration}}` | Seconds since the condition became true (for a measurement: since the value went out of bounds) |
| `{{key}}` | The node (and sensor) of a per-node rule |

The values of the last matching event are used. A misspelled placeholder stops the driver when it starts, with its name in the error.

## defaults

`notify`, `message`, `clear-message`, `subject`, `notify-clear`, `repeat`, `min-interval`, `per` and `event` can be set once in `defaults`; every rule that does not set them itself gets them.

## Examples

A fridge between 2 and 8 °C, with reminders every hour:

```json
{ "name": "Fridge", "match": { "events": ["VSCP_CLASS1_MEASUREMENT:VSCP_TYPE_MEASUREMENT_TEMPERATURE"],
                               "guids": ["FF:FF:FF:FF:FF:FF:FF:FE:00:00:00:00:00:00:00:03"] },
  "condition": { "type": "measurement", "min": 2, "max": 8, "for": 900, "hysteresis": 0.5 }, "repeat": 3600 }
```

Every node of an interface must send a heartbeat at least every 5 minutes:

```json
{ "name": "Node silent", "per": "guid",
  "match": { "events": ["VSCP_CLASS1_INFORMATION:VSCP_TYPE_INFORMATION_NODE_HEARTBEAT"],
             "guids": ["FF:FF:FF:FF:FF:FF:FF:FE:00:00:00:00:00:00:00:*"] },
  "condition": { "type": "missing", "within": 300 } }
```

Any security alarm, at once, by SMS:

```json
{ "name": "Security", "notify": ["sms"], "match": { "events": ["VSCP_CLASS1_SECURITY:*"] },
  "condition": { "type": "count", "count": 0, "within": 60 },
  "message": "Security: {{node}} class {{class}} type {{type}} zone {{zone}} at {{time}}", "notify-clear": false }
```

A water leak (a Level II float measurement, zone 3):

```json
{ "name": "Water", "match": { "events": ["VSCP_CLASS2_MEASUREMENT_FLOAT:*"], "zone": 3 },
  "condition": { "type": "measurement", "max": 0.5 }, "event": { "index": 2 } }
```
