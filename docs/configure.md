# Configuration reference

The configuration is a JSON file; the daemon gives the driver its path (`path-config`, see [Use it with a VSCP daemon](daemon.md)). Comments (`// ...` and `/* ... */`) are allowed. Relative paths are relative to the folder of the configuration file. A sample with every channel type is installed as `/usr/share/vscpl2drv-alarm/vscpl2drv-alarm.json`. On Windows, write paths with `/` or double each `\`.

Only `rules` is needed.

| Section | What |
| --- | --- |
| `rules` | The [rules](rules.md) (a list) |
| `channels` | The [notification channels](channels.md), name: settings |
| `defaults` | Settings for every rule that does not set them ([Rules](rules.md#defaults)) |
| `nodes` | Names for node GUIDs, for `{{node}}`: `{ "FF:...:01": "Freezer" }` |
| `delivery` | Sending notifications (below) |
| `logging` | The driver's log (below) |
| `statistics-interval` | Seconds between statistics in the log (default 3600, 0: never) |

## A rule

| Setting | Default | What |
| --- | --- | --- |
| `name` | `rule <n>` | Must be unique; in messages as `{{name}}` |
| `enable` | `true` | `false`: the rule is not used |
| `match` | all events | [Which events](rules.md#match): `events`, `guids`, `sensorindex`, `unit`, `zone`, `subzone` |
| `condition` | | [The condition](rules.md#condition): `type` (`measurement`, `count`, `missing`) and its settings |
| `per` | `rule` | `rule`, `guid` or `sensor` ([one alarm or one per node](rules.md#per-one-alarm-or-one-per-node-or-sensor)) |
| `notify` | | Channel names |
| `message`, `clear-message`, `subject` | per condition | [Texts](rules.md#notifications) |
| `notify-clear` | `true` | Notify when the alarm clears |
| `repeat` | 0 | Reminder every so many seconds while active |
| `min-interval` | 0 | Least seconds between two notifications of the rule (per node) |
| `event` | off | [Alarm event](events.md): `true` or settings |

## delivery

| Setting | Default | What |
| --- | --- | --- |
| `retries` | 3 | Tries per notification |
| `retry-delay` | 10 | Seconds before the second try; doubled for each next |
| `queue-size` | 1000 | Notifications waiting to be sent; more are logged as failed |

## Limits

There is no set limit on the number of channels or rules; only memory limits them.

* **Channels**: any number, each with its own name. A channel with `"enable": false` is skipped. No channels at all is fine when the rules only send [alarm events](events.md).
* **Rules**: any number, each with its own name. Each rule can notify any number of channels. `rules` must be there, but it can be an empty list; the driver then does nothing with the events.
* **Nodes and sensors**: a rule with `"per": "guid"` or `"per": "sensor"` keeps an alarm for every node (or node and sensor) it sees, with no limit.

Every event is checked against every rule, so hundreds of rules are fine; many thousands of rules with heavy traffic cost CPU time.

The queues have limits:

| Queue | Size | When full |
| --- | --- | --- |
| Events waiting to be checked | 10000 | New events are dropped (`dropped` in the [statistics](troubleshooting.md)) |
| Notifications waiting to be sent | `queue-size` (1000) | New notifications are logged as failed |
| Alarm events waiting for the daemon | 1000 | The oldest is dropped, with a warning |

## logging

The same settings as the other VSCP drivers:

| Setting | Default |
| --- | --- |
| `console-enable-log` | `true` |
| `console-log-level` | `info` (`trace`, `debug`, `info`, `warning`, `error`, `critical`, `off`) |
| `console-pattern` | `[vscpl2drv-alarm %c] [%^%l%$] %v` |
| `file-enable-log` | `false` |
| `file-log-level` | `info` |
| `file-pattern` | as the console |
| `file-path` | `/var/log/vscp/vscpl2drv-alarm.log` |
| `file-max-size` | 5242880 (bytes) |
| `file-max-files` | 7 |

## Checks when the driver starts

The whole configuration is checked when the daemon loads the driver; `VSCPOpen` fails with a message that says what is wrong:

* JSON syntax, unknown condition types, `per` values, channel types
* class and type tokens (a misspelled token, or a type token where a class should be)
* GUIDs (16 bytes, hex or `*`)
* placeholders in messages and channel templates
* channels named in `notify` that do not exist, channels without the settings they need (a recipient, a token)
* `-file` settings whose file can not be read
