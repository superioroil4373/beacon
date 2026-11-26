// Copy this file to secrets.h and fill in your own values.
// secrets.h is git-ignored: never commit real credentials.
#pragma once

// Wi-Fi at the venue
#define WIFI_SSID     "your-wifi-ssid"
#define WIFI_PASSWORD "your-wifi-password"

// Relay server that receives the stream (string literals, because they're
// joined into the HTTP request)
#define RELAY_HOST  "your-relay-server-ip-or-hostname"
#define RELAY_PORT  8000

// Secret path the relay accepts the stream on. Treat it like a password:
// long, random, and never committed.
#define STREAM_PATH "/your-long-random-stream-key"
