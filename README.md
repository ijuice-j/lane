<div align="center">

<img src="docs/logo.png" width="112" alt="Lane logo: a hand holding a microphone on a red rounded square">

# Lane

**Talk to Claude hands-free, from across the room.**<br>
A tiny Windows tray app and an Android companion for Claude's voice calls: music that steps aside, a phone that starts and ends the call, and a phone that doubles as your PC's microphone.

![Windows 10 and 11](https://img.shields.io/badge/Windows-10%20%7C%2011-DA2020?logo=windows11&logoColor=white)
![Android 8 and up](https://img.shields.io/badge/Android-8%2B-DA2020?logo=android&logoColor=white)
![About 340 KB](https://img.shields.io/badge/PC%20app-~340%20KB-DA2020)
![MIT licence](https://img.shields.io/badge/licence-MIT-DA2020)

<a href="https://github.com/ijuice-j/lane/releases/latest/download/Lane.exe"><img src="https://img.shields.io/badge/Download-Lane.exe-DA2020?style=for-the-badge&logo=windows11&logoColor=white" alt="Download Lane for Windows"></a>
&nbsp;
<a href="https://github.com/ijuice-j/lane/releases/latest/download/Lane.apk"><img src="https://img.shields.io/badge/Download-Lane.apk-0A0A0A?style=for-the-badge&logo=android&logoColor=white" alt="Download Lane for Android"></a>

<sub>Free · no account · no cloud · no telemetry</sub>

<br>

<img src="docs/hero.png" width="860" alt="The Lane phone app on a call, red with a white hang-up button, next to the white Lane Settings window on the PC">

</div>

---

Lane sits in your tray while you talk to Claude. When you or Claude speak, Spotify drops out of the way in an instant, then fades back a moment after the talking stops. Your phone becomes a remote with one big button to start or end the call, and it can also stream its microphone to the PC, so you can walk around and still be heard.

## Music that steps aside

Lane checks the sound level of the Claude app and of the microphone it's using, 20 times a second. The moment either of you starts talking, Spotify drops to 30% of whatever volume you had. After a second of quiet, the music fades back up over about a second, so it never jumps.

Only Spotify is touched, and only while someone on the call is speaking. Lane adapts to the noise in your room and ignores key clicks. Prefer music while you talk? Turn off **Dim while you talk too**. Every number is adjustable in Settings: how far to dim, how long to wait, and how slowly to fade back.

## One button on your phone

<img src="docs/phone.png" width="100%" alt="Three phone screens: Ready, black with a red call button; On a call, red with a white hang-up button; and the white Settings page">

Open Lane on your phone and tap the big button to start a voice call with Claude on your PC. Tap it again to hang up. The screen turns red while a call is live, and the small button underneath mutes Claude's microphone.

The button shows a spinner until the PC confirms the call really started or ended, so you always know where things stand. It also has a Quick Settings tile, so you can start or end the call from the notification shade without opening the app.

## Your phone is the mic

Turn on **Use phone as PC mic** in the phone's Settings, and Lane streams your phone's microphone to the PC over Wi-Fi or Tailscale. Windows sees it as an ordinary microphone called **Lane Cable**, so you pick it in Claude, Discord or any other app like a headset.

It uses the phone's voice-call processing (echo and noise cancellation), sends uncompressed 48 kHz audio, and reconnects by itself. With **Connect when Lane opens** on, opening the app is all it takes.

## What you get

| | |
|---|---|
| **Spotify dimming** | Drops Spotify while you or Claude speak and fades it back after. Instant down, smooth up, with every timing adjustable. |
| **Call remote** | Start, end and mute Claude's voice call from your phone, with live status and a Quick Settings tile. |
| **Phone as microphone** | Your phone's mic shows up on the PC as "Lane Cable", in every app. |
| **Works away from home** | Through [Tailscale](https://tailscale.com) from anywhere. The phone mic also works over plain home Wi-Fi. |
| **Stays out of the way** | Lives in the tray. Click the icon for Settings; right-click for a quick status and pause. |
| **Starts with Windows** | Optional, from Settings. |

## Light by design

Lane is native code on both sides: plain Win32 and C++ on the PC, and plain Android Java on the phone, with no frameworks bundled. It only does work when something changes, and its Settings window loads its drawing library when it opens and lets it go when it closes.

| | Lane for Windows | Lane for Android |
|---|---|---|
| Download | **about 340 KB** | **about 170 KB** |
| CPU, in the tray with the phone mic streaming | **under 1% of one core** | |
| Memory, in the tray | **about 5.5 MB** private | |
| Memory, with Settings open | about 6 MB private | |
| Processes | **1** | **1** |

<sub>Measured on an Intel i7-9750H laptop with Spotify playing and the phone streaming its mic. The Settings window itself shows Lane's live memory use in its footer.</sub>

## Install

**On your PC**

1. Download **[Lane.exe](https://github.com/ijuice-j/lane/releases/latest/download/Lane.exe)**, put it in a folder of its own, and run it. A red microphone appears in the tray.
2. When Windows asks, allow Lane on **private networks**, so your phone can reach it.
3. Click the tray icon to open Settings. **Copy** gives you the connection key for each phone feature.

**On your phone**

1. Install **[Lane.apk](https://github.com/ijuice-j/lane/releases/latest/download/Lane.apk)** (allow installs from your browser or file manager when Android asks).
2. Open Lane, tap the settings button, and enter your PC's address and the key from the PC's Settings.
   - **Call remote:** your PC's Tailscale address (like `100.x.y.z`). For safety the remote only answers Tailscale devices.
   - **Phone mic:** the Tailscale address, the home Wi-Fi address (like `192.168.1.x`), or both separated by a comma. Lane uses whichever answers.

**For the phone mic** (optional)

1. Install **[VB-Audio Virtual Cable](https://vb-audio.com/Cable/)**, a free virtual audio driver, and restart.
2. Optional: run `scripts\name-lane-cable.ps1` from an administrator PowerShell, so Windows lists the cable as "Lane Cable".
3. In Claude (or any app), choose **Lane Cable** as the microphone. Then turn on **Use phone as PC mic** on your phone.

> [!NOTE]
> Windows SmartScreen may warn about an unrecognised app, because Lane.exe is not code-signed. Click **More info → Run anyway**, or [build it yourself](#build-from-source). The phone app is signed with a development key, so Android may also ask you to confirm the install.

## Settings

<img src="docs/settings.png" width="462" align="right" alt="The Lane Settings window: Spotify dimming with dim level, wait and fade controls; phone remote and phone mic switches with connection keys; start with Windows">

Click the tray icon, or right-click it and choose **Settings…**. Every change saves as you make it.

- **Dim Spotify while Claude talks**, with **Dim while you talk too**, **Dim to** (5–90%), **Wait before fading back** and **Fade back over**.
- **Control calls from your phone**: turn the phone remote on or off, and copy its key.
- **Use your phone as the PC mic**: turn the phone mic on or off, see whether the phone is connected, and copy its key.
- **Start Lane with Windows**.

The phone app has its own white Settings page for the phone mic, its addresses and keys, and whether it connects by itself when Lane opens.

<br clear="right">

## Questions

<details>
<summary><b>How does Lane start and end the call?</b></summary>
<br>
It presses the Claude app's own on-screen call buttons through Windows UI Automation, the interface screen readers use. Nothing is injected into Claude. If a Claude update renames those buttons, the remote shows "button not found" until Lane is updated to match.
</details>

<details>
<summary><b>Does it work with other music players?</b></summary>
<br>
Spotify is the default. Lane can dim any app and watch any app for speech: run it with <code>--music</code> and <code>--voice</code> followed by the program's file name, for example <code>Lane.exe --music chrome.exe</code>.
</details>

<details>
<summary><b>Why does the phone mic need a driver?</b></summary>
<br>
Windows only lists a device as a microphone if a driver provides it. VB-Audio Virtual Cable is a free, signed driver that does exactly that: Lane plays your phone's voice into one end, and Windows offers the other end as a microphone.
</details>

<details>
<summary><b>The phone says it can't reach my PC.</b></summary>
<br>
Check that Lane is running in the tray, that both devices are signed in to Tailscale (the call remote needs it; the phone mic also works on the same Wi-Fi), and that Windows allowed Lane on private networks. The PC's Settings window shows whether the phone mic is connected.
</details>

<details>
<summary><b>How do I remove it?</b></summary>
<br>
Turn off <b>Start Lane with Windows</b>, quit Lane from the tray, and delete its folder. Its settings and keys live next to <code>Lane.exe</code>, so nothing is left behind elsewhere. On the phone, uninstall Lane like any app.
</details>

## Requirements

- Windows 10 or 11, with the Claude desktop app
- An Android phone, version 8 or later
- [Tailscale](https://tailscale.com) on both devices (the phone mic alone also works on the same Wi-Fi)
- For the phone mic: [VB-Audio Virtual Cable](https://vb-audio.com/Cable/)

## Build from source

**Windows app.** You need [MinGW-w64](https://www.mingw-w64.org) (g++ and windres) on your PATH.

```bat
git clone https://github.com/ijuice-j/lane.git
cd lane
build.cmd
```

That produces `Lane.exe`. `make-icon.ps1` rebuilds `Lane.ico` from `Lane-icon-source.png`, and `install-startup.ps1` adds Lane to Windows Startup (`-Remove` takes it out).

**Android app.** You need the Android SDK (build-tools 36.0.0, platform android-36) and a JDK. No Gradle or Android Studio required:

```powershell
android\build-apk.ps1
```

That produces `android\Lane.apk`, signed with your Android debug key. Set `ANDROID_HOME` if your SDK isn't in the default place.

## How it works

```
 Claude app ──► sound level, 20× a second ──► Lane ──► Spotify's volume: dim / fade back
     ▲                                        │  ▲
     │  UI Automation: start · end · mute     │  │  port 47800: call remote (key required)
     └────────────────────────────────────────┘  │
                                                 │  port 47810: phone mic, 48 kHz PCM (key required)
                         Lane phone app ─────────┘
                                                 Lane ──► VB-Cable ──► "Lane Cable" microphone
```

[docs/how-it-works.md](docs/how-it-works.md) has the details: the dimming logic, both network protocols, and the measurements.

## Privacy

Everything stays between your phone and your PC. The call remote only answers your Tailscale devices, the phone mic only answers private-network and Tailscale addresses, and both only respond when the phone presents the secret key Lane generated on first run. Your voice is never stored or sent anywhere else. No analytics, no telemetry, no accounts.

## Credits

- Phone mic driver by [VB-Audio Virtual Cable](https://vb-audio.com/Cable/), free donationware by VB-Audio Software.
- Remote access across networks by [Tailscale](https://tailscale.com).

## Licence

MIT, see [LICENSE](LICENSE).

Lane is not affiliated with, endorsed by or connected to Anthropic, Spotify AB, VB-Audio Software or Tailscale. Claude is a trademark of Anthropic; Spotify is a trademark of Spotify AB.

<sub>Keywords: claude voice call remote · dim spotify while talking · auto duck music windows · phone as pc microphone over wifi · android mic to pc · hands-free claude · tray app windows native</sub>
