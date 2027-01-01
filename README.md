# QSO-Pat

A pocket Winlink client for the **M5Stack CardputerZero** (Raspberry Pi CM0,
1.9" 320×170 LCD, 46-key keyboard) running **Debian 13 "trixie"**. It scales
up to bigger screens too: an HDMI monitor on the CardputerZero, or the
**ClockworkPi uConsole** (Raspberry Pi CM4/CM5). QSO-Pat is for these ARM
devices only: the package is arm64, and the installers refuse other machines.

| Home | Setup & install | Modems | A connect session |
|---|---|---|---|
| ![Home menu](packaging/store/screenshots/01-home.png) | ![Setup & install](packaging/store/screenshots/02-setup.png) | ![Modems](packaging/store/screenshots/03-modems.png) | ![A connect session](packaging/store/screenshots/04-session.png) |

The screens as they look on the CardputerZero's 320×170 LCD, from the demo
mode (`qso-pat --demo`): the station is the example call K1ABC, and the
gateway N0CALL-10 is a placeholder.

QSO-Pat sends and receives Winlink email over amateur radio. It is a small
terminal UI written in C on top of **[Pat](https://getpat.io)**, the
Winlink client for Linux, and the soft modems that connect Pat to the radio:

| Mode | Modem | How Pat reaches it | Typical use |
|------|-------|--------------------|-------------|
| ARDOP | [ardopcf](https://github.com/pflarue/ardop) 1.0.4.1.3 | `ardop://` TCP 8515 | HF |
| Mercury | [Mercury](https://github.com/Rhizomatica/mercury) v1.9.27 | `varahf://` TCP 8300 (Mercury speaks the VARA TNC protocol) | HF |
| AX.25 | [Dire Wolf](https://github.com/wb2osz/direwolf) (Debian) | `ax25+agwpe://` AGW TCP 8000 | VHF/UHF packet |
| Telnet | none | `telnet` | Internet testing |

The ARDOP modem (ardopcf) is the one part QSO-Pat bundles: the
CardputerZero's CM0 runs out of memory building it, so the package carries
a prebuilt one (the same arm64 package goes on the uConsole). Pat, Mercury,
Dire Wolf and Hamlib are not bundled: QSO-Pat's **Setup & install** screen
runs helper scripts that install them on the device (see
[scripts/](scripts/)). Versions are pinned in
[scripts/versions.env](scripts/versions.env).

## What QSO-Pat does

- **Mail**: read, write, reply to and forward Winlink messages (Pat's
  Inbox, Outbox, Sent and Archive), on a screen made for 320×170.
- **Forms & requests**: fill in Winlink's standard forms (ICS, FEMA, ARC,
  HICS, Radiogram and more, 155 in all) and post them to the outbox with the
  form XML Winlink Express reads; post catalog requests for weather,
  propagation, gateway lists and more.
- **Connect**: pick a gateway from the RMS list or your favorites, and
  QSO-Pat tunes the radio, starts the modem, listens first (it waits while
  the frequency is in use), and runs Pat's session.
- **Radio setup**: profiles for QRP and portable radios set up Hamlib CAT
  control, PTT, data mode and the sound card, with audio levels and a live
  input meter.
- **GPS time and position**: from the CardputerZero's LoRa/GPS cap or the
  uConsole's GPS (through gpsd), with network time as the fallback.
- **Bigger screens**: an HDMI monitor on the CardputerZero, or the uConsole's
  own screen, get a larger layout with a status sidebar.

Each of these is described in [Operations.md](Operations.md).

## Radios

| Radio | Hamlib model | CAT | Winlink mode | Notes |
|-------|--------------|-----|--------------|-------|
| QRP Labs QMX / QMX+ | 2057 (TS-480 2028 on older Hamlib) | USB, 115200 | USB, 3200 Hz | needs the QMX firmware with SSB |
| Xiegu G90 + Digirig | 3088 | 19200 | USB-D | |
| Xiegu X6100 | 3087 | USB, 19200 | USB-D | |
| Xiegu X6200 | 3091 (X6100 3087 on older Hamlib) | USB, 19200 | USB-D | tested into a dummy load |
| Icom IC-705 | 3085 | USB, 19200 | USB-D | |
| Yaesu FT-891 + Digirig | 1036 | 9600 | USB-D | tested on the air; menu 08-10 DATA PTT SELECT to RTS |
| Yaesu FT-817 / FT-818 + Digirig | 1020 / 1041 | 4800 | USB-D (DIG, USER-U) | not tried yet |
| Elecraft KX2 / KX3 | 2044 / 2045 | 38400 | USB-D (DATA A) | not tried yet |
| any other radio | the number from `rigctl -l` | you set it | USB-D | |

Picking a radio in **Settings → Radio** shows the settings to make on the
radio itself. See [Operations.md](Operations.md#radios-cat-control) for how
CAT control, the data mode and Hamlib versions work.

## Install

**From the CardputerZero AppStore**: search for QSO-Pat (share code
`QPAT`).

**From GitHub**: download `qso-pat_<version>_arm64.deb` from the
[latest release](https://github.com/CzarD0mn/QSO-Pat/releases/latest) and
install it on the CardputerZero or the uConsole:

```sh
sudo apt install ./qso-pat_<version>_arm64.deb
```

On the CardputerZero, QSO-Pat appears in the launcher. On the uConsole, run
`qso-pat` in a terminal; it offers to add itself to the desktop menu.
[Installing from source](Operations.md#installing-from-source) (`install.sh`)
is in Operations.md.

## First steps: what QSO-Pat needs from you

The package carries QSO-Pat and a prebuilt ARDOP modem. Pat and the modems
(ARDOP too) are put in place from inside the app, and a few things only you
can give it. The first time QSO-Pat starts, a **guided setup** takes you
through them in five steps (your station, Pat, your radio, the modems and
permissions, Winlink's forms); answer `n` to skip one, and run it again from
**Setup & install → Guided setup**. By hand, it is:

1. **Your callsign.** The first start asks for it, and for your grid square
   (optional; it sorts gateways by distance). Both can be changed in
   **Settings**.
2. **Pat and the modems.** If Pat is missing, QSO-Pat offers to open
   **Setup & install**. **Install everything** installs Pat, Hamlib, Dire
   Wolf, ARDOP and Mercury, or pick only the ones you need. Installing needs
   internet and asks for **your password** (the installers run with `sudo`).
   ARDOP (prebuilt) takes seconds; Mercury is built from source, which takes
   a long time on the CardputerZero. Each install's output is kept in a log.
3. **Device permissions.** **Setup & install → Device permissions** (part of
   Install everything) adds you to the `audio`, `dialout`, `plugdev` and
   `gpio` groups, so the modems can use the sound card, CAT port and PTT.
   **Log out and back in** afterwards (on the CardputerZero, reboot).
4. **Your Winlink password.** **Settings → Password**. It is stored in
   Pat's config. A Telnet connect (**Connect → Telnet**, over the internet)
   is a good first test of the account.
5. **Your radio.** **Settings → Radio**: pick it from the list, then make the
   settings on the radio that its note shows. QSO-Pat finds the CAT port and
   the radio's sound card by itself; check them with **Modems → Rig control
   → Test radio**.
6. **Winlink's forms.** **Forms & requests → Download the forms** (needs
   internet, about 3 MB): ICS, FEMA and the rest, kept on the device so they
   can be filled in and sent over the radio without internet.
7. **PTT and audio.** **Settings → PTT** (CAT through rigctld is the default
   for the radio profiles; VOX, RTS/DTR, CM108 and GPIO also work), and
   **Settings → In level / Out level**: set the transmit level while sending,
   so the radio's ALC just starts to move.

**Setup & install → System check** (`qso-pat doctor`) shows what is
installed, the sound cards, serial ports, radio and GPS, and what is still
missing. Nothing transmits until you press **Connect**, and QSO-Pat listens
before every call. You need an amateur radio licence and a Winlink account
to send over the air.

## Keys

QSO-Pat binds only letters, digits and real keys, never symbols: on the
CardputerZero `;` `,` `.` `/` and the other symbols are Sym-layer keys.

| Key | Action |
|-----|--------|
| arrows (CardputerZero: fn + F / X / Z / C), or `k` / `j` | move up / down |
| PgUp / PgDn (fn + L / M), or `b` / `space` | page up / down |
| `Enter`, `1`–`9` | open / pick |
| `esc`, `q`, Backspace, ← | back (on the home screen `q` quits and `esc` asks first) |
| hold `esc` 1 s | exit (CardputerZero launcher) |
| Compose: `p` | post to outbox |
| Connect: `c` | connect |
| Message: `r` `f` `a` `d` `s` | reply, forward, archive, delete, save attachments |
| Session: `x` / `i` | abort (press `x` twice to force) / type a line to Pat |
| Editor: `Ctrl-X` or `esc` | finish; `Ctrl-K` cuts a line, `Ctrl-G` help |

**The CardputerZero keyboard.** Its TCA8418 keypad sends each Sym symbol as a
key code of its own (Sym + 6 is code 43, which a US keymap reads as `\`;
here it means `^`). In framebuffer mode QSO-Pat reads the stock keymap,
`/usr/share/keymaps/tca8418_keypad_m5stack_keymap.map`, and has the same
table built in. It applies it only to the built-in keypad, so a USB keyboard
plugged into the CardputerZero keeps the normal US layout. Over SSH or on
the console the terminal does this translation itself.

**Which version do I have?** **Settings -> About** (the last row) shows the
version, whether it is a test build, release candidate or release, the build
date and commit, this project's address, the installed tools and the device.
`qso-pat about` prints the same.

## Documentation

- [Operations.md](Operations.md): every screen and setting, connecting, the
  busy check, forms, GPS, audio, radios, the command line, files, logs and
  problems, installing from source, building and developing.
- [docs/HARDWARE.md](docs/HARDWARE.md): the CardputerZero and uConsole
  hardware, displays and bring-up notes.
- [docs/PACKAGING.md](docs/PACKAGING.md): the `.deb` build, its checks and
  publishing to the CardputerZero store.
- [docs/TODO.md](docs/TODO.md): planned work.

## Status

Tested on a CardputerZero and a uConsole (CM5):

- ARDOP sessions with RMS gateways over the air (Yaesu FT-891 on 80 m), and
  into a dummy load with a Xiegu X6200; messages sent and received, including
  an ICS-213 form through Winlink's test service.
- Mercury and Dire Wolf start through QSO-Pat, and Pat connects to them.
- A modem that dies while transmitting doesn't leave the radio keyed (with
  CAT PTT through rigctld).
- GPS time and position from the uConsole's GPS (through gpsd). The
  CardputerZero's LoRa/GPS cap is read, but hasn't had a fix yet (tried
  indoors).

Not 1.0.0 yet: there may still be issues to debug. Not tried yet: the
FT-817/818 and KX2/KX3 profiles, and PTT by serial RTS/DTR, CM108 or GPIO
(CAT and VOX have been used).

## License

QSO-Pat is free software under the GNU General Public License, version 3 or
later ([LICENSE](LICENSE)). It is a separate project from Pat, which it runs.
