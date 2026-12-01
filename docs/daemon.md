# Use it with a VSCP daemon

vscpl2drv-alarm is a VSCP Level II driver: a VSCP daemon loads it and gives it events. It works with **vscp-tcpip-daemon** and **vscp-mqtt-daemon**. The daemon gives the driver the events that pass through it (from its other drivers and from clients); the driver checks them against its [rules](rules.md). Rules with an `event` send [alarm events](events.md) back to the daemon, which passes them on like any other event.

## Add the driver to the daemon

Add an entry to the `drivers.level2` list in the daemon's configuration file (`/etc/vscp/vscpd.json` on Linux):

```json
"drivers": {
  "level2": [
    {
      "enable": true,
      "name": "alarm",
      "path-driver": "/var/lib/vscp/drivers/level2/libvscpl2drv-alarm.so",
      "path-config": "/etc/vscp/vscpl2drv-alarm.json",
      "guid": "FF:FF:FF:FF:FF:FF:FF:F5:05:00:00:00:00:00:00:00"
    }
  ]
}
```

| Key | What |
| --- | --- |
| `enable` | `true` to load the driver |
| `name` | A name for it in the daemon's log |
| `path-driver` | The driver library (`.so` on Linux, `.dylib` on macOS, `.dll` on Windows) |
| `path-config` | The driver's [configuration](configure.md) |
| `guid` | The driver's GUID: the GUID of the [alarm events](events.md) it sends |

vscp-mqtt-daemon also wants an `mqtt` section in the entry; see its documentation. The driver itself does not use MQTT.

Restart the daemon. Its log, and the driver's own log, show the driver starting:

```text
[vscpl2drv-alarm] [info] Started: 3 rules (1 send alarm events), 2 channels
```

A mistake in the configuration (a misspelled channel name, a token that does not exist, a channel without a recipient) stops the driver at once, with a message that says what is wrong, rather than when the first alarm comes.

## Permissions

The daemon usually runs as the user `vscp`. That user needs to read the configuration and the secret files, write the log file if file logging is on (`logging.file-path`), and, for a [GSM modem](channels.md#gsm-modem), use the serial port:

```bash
sudo install -d -o root -g vscp -m 750 /etc/vscp/secrets
echo 'the-smtp-password' | sudo tee /etc/vscp/secrets/smtp-password >/dev/null
sudo chown root:vscp /etc/vscp/secrets/* /etc/vscp/vscpl2drv-alarm.json
sudo chmod 640 /etc/vscp/secrets/* /etc/vscp/vscpl2drv-alarm.json
sudo usermod -aG dialout vscp      # the serial port of a GSM modem
```

## Which events the driver sees

The driver sees every event the daemon gives its drivers. Each rule picks the ones it wants with its `match` ([Rules](rules.md#match)). Events the driver sends itself (alarm events) come back to it through the daemon as well; a rule that matches CLASS1.ALARM events can count them.
