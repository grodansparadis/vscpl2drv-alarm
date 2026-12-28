# Changes in vscpl2drv-alarm

Every change that goes into a release is listed here, newest release first.
Add each change under **Unreleased** when it is made. When a release is
tagged, rename **Unreleased** to the version and date, and start a new
**Unreleased** section above it.

## Unreleased

- Docs: link to the documentation at the top of the README
- vscp library b77097bc: VSCP event dates read from JSON and XML were one month late, and the legacy JSON key `vscpObId` is read
- Docs: install with apt from the VSCP apt repository, https://apt.vscp.org

## v26.12.0 - 2026-12-01

- First version: a VSCP Level II driver that raises alarms from VSCP events. Rules match events (class/type numbers or tokens, GUIDs with `*` bytes, sensor index, unit, zone, subzone) with a condition: a measurement out of bounds for some seconds (with hysteresis), an event more than x times within y seconds, or no event within x seconds (nodes given in full are watched from the start). Per rule, per node or per sensor; reminders (`repeat`) and `min-interval`. Notifications by e-mail (SMTP, STARTTLS/TLS), Telegram, Signal (signal-cli-rest-api), SMS (Twilio, 46elks, any HTTP gateway, a GSM modem with AT commands) and webhooks, with message templates (`{{value}}`, `{{node}}` ...), sent on their own thread with retries. Optional alarm events to the daemon (CLASS1.ALARM alarm occurred / alarm reset, configurable) with the driver's GUID. Secrets in files (`password-file`, `token-file`). Tests without network: mock HTTP and SMTP servers and a fake GSM modem. Documentation in docs/
- Packages: Linux (.deb, .tar.gz), Raspberry Pi OS arm64 and armhf (.deb), macOS (.tar.gz), Windows (.zip)
