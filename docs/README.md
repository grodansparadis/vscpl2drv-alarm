# vscpl2drv-alarm

A VSCP Level II driver that watches the events on a VSCP system and raises alarms. It works in [vscp-tcpip-daemon](https://github.com/grodansparadis/vscp-tcpip-daemon) and [vscp-mqtt-daemon](https://github.com/grodansparadis/vscp-mqtt-daemon), on Linux (also Raspberry Pi, 32 and 64 bit), macOS and Windows.

## What it does

You write **rules**. A rule looks at some events (by class and type, node GUID, sensor index, unit, zone) and raises an alarm when its **condition** is met:

| Condition | An alarm when ... | Example |
| --- | --- | --- |
| `measurement` | a measurement value is below `min` or above `max` for `for` seconds | the freezer is warmer than -15 °C for 10 minutes |
| `count` | more than `count` events come within `within` seconds | more than 10 alarm events in a minute |
| `missing` | no event comes for `within` seconds | a node has not sent its heartbeat for 5 minutes |

When the condition is no longer met, the alarm is **cleared** (measurements with a hysteresis, so a value that hovers around the limit does not give one alarm after the other).

Alarms are sent to **notification channels**, with a text you write yourself (`{{node}} is {{value}} °C`):

* **e-mail** (SMTP, also with TLS and login)
* **Telegram** (a bot)
* **Signal** (through [signal-cli-rest-api](https://github.com/bbernhard/signal-cli-rest-api))
* **SMS**: Twilio, 46elks, any SMS gateway with an HTTP API, or a **GSM modem** on a serial port (no internet needed)
* **webhook**: any HTTP service (Home Assistant, ntfy, Pushover, Slack, Discord, Node-RED ...)

A rule can also send an **alarm event** back to the VSCP daemon (by default CLASS1.ALARM "Alarm occurred" and "Alarm reset"), so other nodes, decision matrices and VSCP Works see the alarm too.

More:

* Per rule, per node or per sensor: one rule can watch many nodes, each with its own alarm.
* Reminders while an alarm stays active (`repeat`), and at most one alarm every `min-interval` seconds.
* Notifications that fail are tried again (with a growing delay), on their own thread: the daemon never waits for a mail server.
* Classes and types as numbers or as the tokens of the VSCP headers (`VSCP_CLASS1_MEASUREMENT:VSCP_TYPE_MEASUREMENT_TEMPERATURE`).
* Passwords and tokens can be in files of their own (`password-file`, `token-file`).

## Quick start

1. [Install](install.md) the driver.
2. Copy the sample configuration `/usr/share/vscpl2drv-alarm/vscpl2drv-alarm.json` to `/etc/vscp/vscpl2drv-alarm.json`, set up a [channel](channels.md) (Telegram is quick to try) and write a [rule](rules.md):

```json
{
  "channels": {
    "telegram": { "type": "telegram", "token-file": "/etc/vscp/secrets/telegram-token", "chat-id": 123456789 }
  },
  "rules": [
    {
      "name": "Freezer too warm",
      "notify": ["telegram"],
      "match": { "events": ["VSCP_CLASS1_MEASUREMENT:VSCP_TYPE_MEASUREMENT_TEMPERATURE"],
                 "guids": ["FF:FF:FF:FF:FF:FF:FF:FE:00:00:00:00:00:00:00:01"] },
      "condition": { "type": "measurement", "max": -15, "for": 600, "hysteresis": 1 },
      "message": "Freezer: {{value}} °C for {{duration}} s"
    }
  ]
}
```

3. Add the driver to the daemon ([how](daemon.md)) and restart it.
