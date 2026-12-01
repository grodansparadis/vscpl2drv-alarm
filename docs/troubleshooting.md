# Troubleshooting

## The log

The driver logs to the console (in the daemon's log, `journalctl -u vscpd`) and, with `file-enable-log`, to its own file. It logs every alarm, every notification and every failure:

```text
[vscpl2drv-alarm] [warning] ALARM Freezer too warm
[vscpl2drv-alarm] [info] Sent to telegram (telegram): Freezer too warm
[vscpl2drv-alarm] [warning] Sending to mail failed (try 1 of 3), again in 10 s: e-mail: Couldn't connect to server
[vscpl2drv-alarm] [info] Cleared: Freezer too warm
```

Every `statistics-interval` seconds (default an hour):

```text
[vscpl2drv-alarm] [info] received 48871, dropped 0, alarms 3, cleared 2, notifications sent 9, failed 0, not sent (min-interval) 1, alarm events 5; active now 1
```

| | |
| --- | --- |
| received | Events the daemon gave the driver |
| dropped | Events not looked at because the driver's queue (10000) was full |
| alarms, cleared | Alarms started and cleared |
| notifications sent, failed | Notifications delivered, and given up after all tries |
| not sent (min-interval) | Alarms that were not notified because of `min-interval` |
| alarm events | Events sent to the daemon |
| active now | Alarms that are active |

## Test a rule

Lower the limits for a moment (or use `count` with `"count": 0`), send an event with VSCP Works or `vscp-cli`, and look at the log.

## Messages

**`VSCPOpen failed (...)`** in the daemon's log: the configuration has a mistake; the message says which ([what is checked](configure.md#checks-when-the-driver-starts)).

**E-mail: `Login denied`**: wrong user or password; for Gmail and Outlook.com use an app password. **`Couldn't connect to server`**: wrong host or port, or a firewall. **`SSL peer certificate ... was not OK`**: the server's certificate is not trusted (`tls-verify: false` only on your own network).

**Telegram: `chat not found`**: the bot has not been talked to in that chat yet, or the chat id is wrong (groups have negative ids). **`HTTP 401`**: the token is wrong.

**Signal: `HTTP 400`** with a message from signal-cli: the number is not registered, or a recipient is not on Signal. Look at the signal-cli-rest-api container's log.

**Twilio/46elks: `HTTP 401`**: wrong credentials; **`HTTP 400`**: a number not in international format (`+46...`), or a sender not allowed.

**Modem: `can not open /dev/ttyUSB0`**: the port is wrong, or the daemon's user is not in the `dialout` group. **`does not answer AT`**: wrong baud rate, or another program has the port (ModemManager: `sudo systemctl disable --now ModemManager`). **`the SIM PIN was not accepted`**: the PIN is wrong; after three wrong PINs the SIM needs its PUK. **`+CMS ERROR`**: the network refused the SMS (no credit, no signal, a wrong number).

**`Alarm events are not read by the daemon`**: the daemon does not read the driver's events (an old daemon version); the oldest are dropped.
