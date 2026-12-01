# Notification channels

A channel is where alarms go. Each has a name (the key in `channels`) that rules use in `notify`, and a `type`. A channel with `"enable": false` is not used (rules can still name it).

Any setting ending in `-file` reads its value from the first line of a file: `"password-file": "/etc/vscp/secrets/smtp"` instead of `"password": "..."`. Keep those files readable for the daemon only ([permissions](daemon.md#permissions)).

Notifications are sent on a thread of their own. One that fails is tried again (`delivery.retries`, after `delivery.retry-delay` seconds, doubled each time), except when trying again can not help (a wrong password, an unknown chat). Every channel has `timeout` (seconds, default 30, modem 60).

## E-mail

```json
"mail": {
  "type": "email",
  "url": "smtp://smtp.example.com:587",
  "user": "alarm@example.com",
  "password-file": "/etc/vscp/secrets/smtp-password",
  "from": "VSCP alarm <alarm@example.com>",
  "to": ["me@example.com", "you@example.com"]
}
```

| Setting | What |
| --- | --- |
| `url` | `smtp://host:587` (STARTTLS) or `smtps://host:465` (TLS from the start). Or `host` and `port` |
| `user`, `password` | Login, if the server wants one |
| `from`, `to` | Sender, and one or more recipients |
| `starttls` | `true` (default): `smtp://` must switch to TLS. `false` only for a server on your own network |
| `tls-verify` | `true` (default): check the server's certificate |

The subject is the rule's `subject` (default `{{state}}: {{name}}`). Gmail and Outlook.com need an *app password*, not the account password.

## Telegram

1. In Telegram, talk to **@BotFather**: `/newbot`. It gives you the bot's token, `123456789:AA...`.
2. Send your bot a message (or add it to a group).
3. Open `https://api.telegram.org/bot<token>/getUpdates`: the `chat` `id` in it is your chat id (groups have negative ids).

```json
"telegram": { "type": "telegram", "token-file": "/etc/vscp/secrets/telegram-token", "chat-id": [123456789, -1001234567890] }
```

`chat-id` is one id or a list; a channel's `@name` also works for public channels the bot can post to.

## Signal

Signal has no official bot API. The driver talks to [signal-cli-rest-api](https://github.com/bbernhard/signal-cli-rest-api), which runs signal-cli with a phone number of its own (a second SIM or a landline number that can get an SMS or call for the registration):

```bash
docker run -d --name signal-api --restart=always -p 127.0.0.1:8080:8080 \
  -v /var/lib/signal-cli:/home/.local/share/signal-cli -e MODE=normal bbernhard/signal-cli-rest-api
```

Register or link the number as its README describes. Then:

```json
"signal": { "type": "signal", "url": "http://localhost:8080", "number": "+46700000001", "recipients": ["+46700000002"] }
```

`recipients` can also hold group ids (`group.xxx`). `user`/`password`: basic authentication, when the API is behind a proxy that needs it.

## SMS

### Twilio

```json
"sms": { "type": "sms-twilio", "account-sid": "ACxxxxxxxx", "auth-token-file": "/etc/vscp/secrets/twilio",
         "from": "+15550000000", "to": ["+46700000002"] }
```

`messaging-service-sid` instead of `from` sends through a Twilio messaging service.

### 46elks

```json
"sms": { "type": "sms-46elks", "username": "u0123456789abcdef", "password-file": "/etc/vscp/secrets/46elks",
         "from": "VSCPalarm", "to": ["+46700000002"] }
```

`from` is a phone number or a name of at most 11 letters.

### Any SMS gateway with an HTTP API

The request is a template: `url`, `headers` and `body` can use the [placeholders](rules.md#placeholders), and `{{to}}` (the recipient) and `{{message}}` (the text). Add `|url` in a form body or URL, `|json` inside a JSON string. One request is sent per recipient.

```json
"gateway": {
  "type": "sms-http",
  "url": "https://sms.example.com/api/send",
  "method": "POST",
  "headers": { "Authorization": "Bearer YOUR-API-KEY" },
  "body": "to={{to|url}}&text={{message|url}}",
  "to": ["+46700000002"]
}
```

| Setting | Default | What |
| --- | --- | --- |
| `method` | `POST` | `GET`, `POST`, `PUT` ... |
| `headers` | | An object `{"Name": "value"}` or a list `["Name: value"]` |
| `content-type` | `application/x-www-form-urlencoded` | When `headers` has no Content-Type |
| `user`, `password` | | Basic authentication |

### GSM modem

A USB or serial GSM modem with a SIM card (a SIM800/SIM7600 board, a Huawei stick in modem mode ...) sends SMS without internet: good for a "the internet is down" alarm.

```json
"modem": { "type": "sms-modem", "port": "/dev/ttyUSB0", "baud": 115200, "pin-file": "/etc/vscp/secrets/sim-pin",
           "to": ["+46700000002"] }
```

| Setting | Default | What |
| --- | --- | --- |
| `port` | | `/dev/ttyUSB0`, `/dev/serial/by-id/...` (Linux), `COM3` (Windows) |
| `baud` | 115200 | |
| `pin` | | The SIM's PIN, when it asks for one |
| `init` | | AT commands to send first, `["AT+CNMI=0,0,0,0,0"]` |
| `charset` | `IRA` | The character set for `AT+CSCS` |
| `max-length` | 160 | Longer texts are cut |

The driver opens the port for each message: `AT`, `ATE0`, the PIN if the SIM asks for it, `AT+CMGF=1` (text mode), then `AT+CMGS` per recipient. The text is sent as plain ASCII: letters with accents lose them (`å` → `a`, `°` → `deg`), other characters become `?`.

## Webhook

Any HTTP service: Home Assistant, Node-RED, ntfy, Pushover, Slack, Discord, your own script.

```json
"home-assistant": { "type": "webhook", "url": "http://homeassistant.local:8123/api/webhook/vscp-alarm" }
```

Without `body`, the driver posts a JSON object with every placeholder value and the `message`:

```json
{ "name": "Freezer too warm", "state": "ALARM", "node": "Freezer", "value": "-10", "message": "...", "time": "...", ... }
```

`method`, `headers`, `body`, `content-type` (default `application/json`), `user`, `password` and `tls-verify` work as for [SMS gateways](#any-sms-gateway-with-an-http-api). Examples:

```json
"ntfy":    { "type": "webhook", "url": "https://ntfy.sh/my-vscp-alarms", "body": "{{message}}", "content-type": "text/plain",
             "headers": { "Title": "{{state}}: {{name}}" } },
"slack":   { "type": "webhook", "url": "https://hooks.slack.com/services/...", "body": "{\"text\": \"{{message|json}}\"}" },
"discord": { "type": "webhook", "url": "https://discord.com/api/webhooks/...", "body": "{\"content\": \"{{message|json}}\"}" },
"pushover": { "type": "webhook", "url": "https://api.pushover.net/1/messages.json",
              "body": "{\"token\": \"APPTOKEN\", \"user\": \"USERKEY\", \"title\": \"{{name|json}}\", \"message\": \"{{message|json}}\"}" }
```
