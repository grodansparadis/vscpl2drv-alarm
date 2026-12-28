# vscpl2drv-alarm

[![Linux](https://github.com/grodansparadis/vscpl2drv-alarm/actions/workflows/build-linux.yml/badge.svg)](https://github.com/grodansparadis/vscpl2drv-alarm/actions/workflows/build-linux.yml)
[![macOS](https://github.com/grodansparadis/vscpl2drv-alarm/actions/workflows/build-macos.yml/badge.svg)](https://github.com/grodansparadis/vscpl2drv-alarm/actions/workflows/build-macos.yml)
[![Windows](https://github.com/grodansparadis/vscpl2drv-alarm/actions/workflows/build-windows.yml/badge.svg)](https://github.com/grodansparadis/vscpl2drv-alarm/actions/workflows/build-windows.yml)
[![Raspberry Pi](https://github.com/grodansparadis/vscpl2drv-alarm/actions/workflows/build-raspberry-pi.yml/badge.svg)](https://github.com/grodansparadis/vscpl2drv-alarm/actions/workflows/build-raspberry-pi.yml)

**Documentation:** <https://grodansparadis.github.io/vscpl2drv-alarm/>

A VSCP Level II driver that raises alarms from VSCP events: **e-mail**, **Telegram**, **Signal**, **SMS** (Twilio, 46elks, any HTTP gateway, or a GSM modem) and **webhooks** (Home Assistant, ntfy, Slack, Discord ...), with a text you write, when

* a **measurement** is out of bounds for some seconds (with hysteresis),
* an event comes **too often** (more than x times within y seconds),
* an event does **not come** within x seconds (heartbeats).

It can also send **alarm events** (CLASS1.ALARM, alarm occurred / alarm reset) back to the daemon. For vscp-tcpip-daemon and vscp-mqtt-daemon, on Linux (also Raspberry Pi, 32 and 64 bit), macOS and Windows.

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
      "message": "Freezer: {{value}} °C for {{duration}} s",
      "event": true
    }
  ]
}
```

## Documentation

The documentation is available at [grodansparadis.github.io/vscpl2drv-alarm](https://grodansparadis.github.io/vscpl2drv-alarm/). The same pages are in [docs/](docs/README.md):

* [Introduction](docs/README.md)
* [Install and build](docs/install.md)
* [Use it with a VSCP daemon](docs/daemon.md)
* [Rules](docs/rules.md)
* [Notification channels](docs/channels.md)
* [Alarm events](docs/events.md)
* [Configuration reference](docs/configure.md)
* [Troubleshooting](docs/troubleshooting.md)

## Build

```bash
sudo apt install build-essential cmake pkg-config libcurl4-openssl-dev libssl-dev libexpat1-dev
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DVSCPL2DRV_ALARM_BUILD_TESTS=ON
cmake --build build
(cd build && ctest --output-on-failure)
sudo cmake --install build
```

The tests need no network: the channels are tested against local mock servers (HTTP, SMTP) and a fake GSM modem on a pseudo terminal. See [Install and build](docs/install.md) for macOS and Windows.

## License

MIT, see [LICENSE](LICENSE).

## Manual as PDF

The whole manual is available as a PDF:
[vscpl2drv-alarm.pdf](https://github.com/grodansparadis/vscpl2drv-alarm/releases/download/docs-latest/vscpl2drv-alarm.pdf) (latest, made from the docs on main).
Every release includes the PDF manual of its own version, made by the
**PDF manual** workflow; see [docs/tools/README.md](docs/tools/README.md).
