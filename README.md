<p align="center"><img src="docs/beacon.jpg" alt="Beacon beside a turntable in a record shop: a cream case with a VU meter and a red ON AIR button" width="640"></p>

<p align="center"><img src="https://img.shields.io/badge/status-work%20in%20progress-orange" alt="Status: work in progress"></p>

# Beacon

**Live music, streamed from where it happens.** Small hardware beacons plug into the sound of a place, like a club, a record shop or a community radio, and broadcast it live to a web radio portal, so anyone, anywhere, can tune in.

Streaming made every song available everywhere, but it flattened the sense of place. Beacon is a way to hear what a city actually sounds like, live, from the rooms where music happens.

> **Work in progress.** This is the firmware running on the current prototype beacon. It captures line-level audio and streams it live to a relay server; the relay and the listening portal live elsewhere and are still being built. See [Status](#status).

More about the project, with a video and architecture diagram: **[zerofriction.work](https://zerofriction.work)**

## How it works

```
Line source ──► PCM1808 ADC ──I2S──► ESP32-S3 ──TCP──► Relay server ──► Web radio portal ──► Listeners
(decks, mixer)   (line in)           PSRAM buffer       (cloud VM)
```

1. **Plug in.** The beacon takes a line-level feed from anything with a line out: DJ decks, a shop's mixer, a radio desk.
2. **Go live.** Press the button. The status LED turns solid once the beacon is connected and streaming; press again to stop.
3. **Capture.** A PCM1808 audio ADC digitises the signal at 48 kHz stereo. Its 24-bit samples are converted to 16-bit PCM.
4. **Buffer.** Audio goes into a 512 KB ring buffer in PSRAM, about 2.7 seconds, so short Wi-Fi hiccups don't cause dropouts. Capture and networking run on separate cores.
5. **Stream.** The beacon opens a TCP connection to the relay, identifies itself with a secret stream path, and sends the audio continuously.
6. **Listen.** The relay turns the stream into a web radio feed that listeners open in their browser.

## Hardware

| Part | Role |
| --- | --- |
| ESP32-S3 with PSRAM | Captures audio, buffers it and streams it over Wi-Fi |
| PCM1808 audio ADC | Converts the line-level input to digital audio |
| Push button | Go live / stop |
| LED | Status: off while idle or connecting, solid when live |

### Pin map (ESP32-S3)

| Signal | GPIO |
| --- | --- |
| I2S master clock (MCLK) | 38 |
| I2S bit clock (BCLK) | 42 |
| I2S word select (LRCK) | 41 |
| I2S data in (from the PCM1808's DOUT) | 40 |
| Go-live button | 4 |
| Status LED | 2 |

## Getting started

1. Install the [Arduino IDE](https://www.arduino.cc/en/software) with the ESP32 board package, core 2.x (this uses the legacy `driver/i2s.h` API).
2. Select an ESP32-S3 board and enable PSRAM in the board settings.
3. Copy `beacon/secrets.example.h` to `beacon/secrets.h` and fill in the Wi-Fi details, the relay's address and port, and the secret stream path. `secrets.h` is git-ignored: never commit it.
4. Open `beacon/beacon.ino` and upload.
5. On the relay, accept an HTTP POST on the secret path and read the body as raw audio: 16-bit little-endian PCM, stereo, 48 kHz.

## Status

**Working:**
- Line-in capture from the PCM1808 at 48 kHz stereo
- PSRAM buffering, with capture and networking on separate cores
- Live streaming to the relay over TCP, with automatic reconnection to the relay
- Go-live button and status LED

**Next:**
- The relay server and web radio portal (not in this repository yet)
- Reconnecting automatically when Wi-Fi drops
- Encrypting the stream (TLS) instead of relying on a secret path over plain HTTP
- The VU meter and ON AIR button on the case
- Moving to the new I2S driver in ESP32 Arduino core 3.x

## Security

No credentials live in the code. Wi-Fi details, the relay's address and the secret stream path come from a local `secrets.h` that is never committed.

## Licence

The code is released under the [MIT licence](LICENSE). The Beacon name and images are not covered by it.

## Built with

Designed and built solo by [Juliano Marchese](https://zerofriction.work), with AI coding tools.
