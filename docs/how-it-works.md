# How Lane works

Lane is two small native apps that talk to each other over your own network: a Win32 tray app
(`Lane.exe`, C++) and an Android app (`Lane.apk`, Java). The PC app does three jobs in one process:
Spotify dimming, the call remote, and the phone-mic receiver. Each can be turned off on its own in
Settings.

## Spotify dimming

Windows keeps a separate audio session for every app that plays sound, and each session has a
peak meter and its own volume. Lane checks the Claude app's (`claude.exe`) meter every 50 ms.

- **Claude starts talking** (peak above 0.02): every Spotify session is faded down to 30% of the
  volume it had, over 50 ms, which sounds instant.
- **Claude goes quiet**: Lane waits 1 s, so the music doesn't pump between sentences, then fades
  Spotify back to its original volume over 0.9 s.

### While you talk

The same dimming applies while you speak, unless **Dim while you talk too** is off. Every 2 s Lane
looks for microphones the Claude app is recording from, and reads their level every 50 ms. It reads
only the level, never the audio itself.

- You count as talking when the level is above 0.03 (0.02 for the phone mic) and above three times the
  room's own noise, in at least 3 of the last 5 checks. That skips key clicks and bumps.
- For the phone mic, Lane uses the level of the audio it receives, because the virtual cable
  driver's own meter falls slowly and reads "loud" for about 3 s after speech ends.
- With no Claude call there is no microphone to watch, so your voice does nothing.

### Staying dimmed

Spotify can reset its volume or open a new stream while it is dimmed. Lane compares the real volume
with the one it set five times a second, and dims again if they differ.

### Log

Add `log=1` to `Lane.ini` and restart Lane to write `Lane.log`: when and why it dimmed, and the
levels it saw each second during a call. It holds numbers only, never audio, and starts over at 1 MB.

The dimming numbers can be changed in Settings or on the command line:

| Option | Default | Meaning |
|---|---|---|
| `--keep` | 30 | Percent of Spotify's volume kept while Claude talks |
| `--hold` | 1000 | Milliseconds of quiet before the music comes back |
| `--down` | 50 | Milliseconds to fade down |
| `--up` | 900 | Milliseconds to fade back up |
| `--threshold` | 0.02 | How loud Claude must be to count as talking |
| `--voice` | claude.exe | Which app to listen to |
| `--music` | Spotify.exe | Which app to dim |

Settings changed in the Settings window are saved to `Lane.ini` next to the exe.

## Call remote (port 47800)

The phone sends small HTTP requests with the key from `Lane.key` in an `X-Key` header:

| Request | Does |
|---|---|
| `GET /status` | Reports `idle`, `on-call`, `on-call-muted`, `no-claude` or `no-button` |
| `POST /start` | Starts a voice call |
| `POST /end` | Ends the call |
| `POST /toggle` | Starts or ends, whichever applies |
| `POST /mute` | Mutes or unmutes Claude's microphone |

Lane finds the Claude window's call buttons by their accessible names ("Talk to Claude", "End call",
"Turn off microphone") with Windows UI Automation and presses them. After a start or end, it waits
until the call state actually changes before answering, which is what lets the phone show a spinner
and then the true state. Only Tailscale addresses (100.64.0.0/10) and the PC itself are answered.

## Phone mic (port 47810)

1. The phone opens a TCP connection and sends the key from `LaneCable.key` and a newline.
2. Lane answers `OK` (or `BADKEY` and hangs up).
3. The phone streams raw 48 kHz, mono, 16-bit PCM from its voice-call microphone source, which
   gives it Android's echo and noise cancellation.
4. Lane writes the audio through a small ring buffer into the VB-Cable "Lane Cable Input" playback
   device. Windows presents the other end of the cable as the "Lane Cable" microphone.

Only private-network addresses (10/8, 172.16/12, 192.168/16) and Tailscale (100.64/10) are accepted.
A newer connection replaces an older one, so a phone that changes networks simply reconnects. The
phone tries each address in its list for 2.5 s, keeps a Wi-Fi low-latency lock and a wake lock
while streaming, and runs as a foreground service so Android doesn't stop it.

## Keys

On first run Lane generates two random 32-character keys (`Lane.key` and `LaneCable.key`) next to
the exe. They never leave your PC except when you copy them into the phone app. Delete a key file
and restart Lane to make a new one; the phone then needs the new key.

## Memory and CPU

Measured on an Intel i7-9750H laptop running Windows 11, with Spotify playing and the phone
streaming its mic:

| | Lane for Windows |
|---|---|
| Size of `Lane.exe` | 336 KB |
| CPU in the tray, phone mic streaming | 0.6% of one core |
| Private memory in the tray | 5.5 MB |
| Private memory with Settings open | 5.8 MB |
| Threads | 12 |

The Settings window is drawn with GDI+, which is started when the window opens and shut down when it
closes, after which Lane asks Windows to trim its working set. The window's one-second refresh timer
only runs while it is open.

The Android app is about 170 KB and uses no libraries beyond the Android platform itself.
