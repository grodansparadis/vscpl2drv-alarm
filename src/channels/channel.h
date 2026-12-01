// channel.h
//
// A notification channel: e-mail, Telegram, Signal, SMS (Twilio, 46elks, any
// HTTP gateway, a GSM modem) or a webhook. send() delivers one message to
// all recipients of the channel and throws ChannelError when it fails.
//

#ifndef VSCPL2DRV_ALARM_CHANNEL_H
#define VSCPL2DRV_ALARM_CHANNEL_H

#include "../config.h"
#include "../text.h"

#include <memory>
#include <stdexcept>
#include <string>

namespace vscpalarm {

struct Message {
  std::string subject;
  std::string text;
  Vars vars; ///< For the channel's own templates (sms-http, webhook)
};

class ChannelError : public std::runtime_error {
public:
  /// retry: false when trying again can not help (bad credentials, bad request)
  explicit ChannelError(const std::string& what, bool retry = true)
    : std::runtime_error(what)
    , m_retry(retry)
  {
  }
  bool retry(void) const { return m_retry; }

private:
  bool m_retry;
};

class Channel {
public:
  virtual ~Channel() = default;
  virtual void send(const Message& msg) = 0;
  const std::string& name(void) const { return m_name; }
  const std::string& type(void) const { return m_type; }

protected:
  Channel(const ChannelConfig& cfg)
    : m_name(cfg.name)
    , m_type(cfg.type)
  {
  }

private:
  std::string m_name;
  std::string m_type;
};

/// The channel of a configuration; throws std::runtime_error for bad settings
std::unique_ptr<Channel>
makeChannel(const ChannelConfig& cfg);

// Helpers for the channels' settings
std::string
setting(const ChannelConfig& cfg, const char* key, const std::string& def = "", bool required = false);

std::vector<std::string>
recipients(const ChannelConfig& cfg, const char* key);

long
numberSetting(const ChannelConfig& cfg, const char* key, long def);

bool
boolSetting(const ChannelConfig& cfg, const char* key, bool def);

} // namespace vscpalarm

#endif
