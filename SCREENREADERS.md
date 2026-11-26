# Screen readers in EKA2L1

This fork makes the Symbian screen readers TALKS and Mobile Speak run inside
EKA2L1, and lets the emulator behave like a whole phone that starts in its own
Menu. It is meant for people who used these screen readers on S60 phones and
want to use, show or study them again.

Development and testing were done with one device only: Nokia 5320 XpressMusic
(RM-409, S60 3rd Edition Feature Pack 2). Most of what is listed under "What
works" was checked by reading the emulator's log, not by a person listening.

## What is not in this repository

You have to supply these yourself, and you need the right to use them:

- A firmware (ROM) of the phone. Install it as a device in EKA2L1 as usual.
- The screen reader's installation file and a licence for it. TALKS ties its
  licence to the IMEI, which EKA2L1 takes from `imei` in `config.yml`.
- Voices that do not come with the screen reader, such as Eloquence for TALKS
  or the Fonix and Acapela voices for Mobile Speak.

Nothing here removes or works around a licence check.

## Using it

Install the screen reader like any other package:

    eka2l1_qt.exe --install path\to\screenreader.sisx

Then start the emulator as a phone:

    eka2l1_qt.exe --phone

The emulator starts in the device's own Menu and returns to it when an
application exits. The Menu key and the End key bring the Menu forward, as on
a phone.

When both screen readers are installed they both start with the phone and
fight over it, as they would on a real phone. Say which one may start:

    eka2l1_qt.exe --screen-reader talks --phone
    eka2l1_qt.exe --screen-reader mobilespeak --phone

The choice is saved in `config.yml` as `screen-reader-at-start` (`talks`,
`mobilespeak` or `all`). The other screen reader stays installed.

## What was added

- Phone mode (`--phone`): the Menu application is the shell and is restarted
  if it exits.
- A stand-in for the UI server (AknCapServer), `ekacapsrv.exe`. It hosts the
  system's front end processor for the whole uptime, which is where a screen
  reader keeps its state, and it owns the Menu and End keys.
- A host process for window server animation DLLs from installed software,
  `ekaanimhost.exe`. Screen readers read raw key events through such a DLL.
- A loader for the font rasterizer plug-ins of installed software,
  `ekafontplugins.exe`. Screen readers use such a plug-in to get started with
  the phone.
- Window server: walking the window tree (parent, child, sibling), delivery
  of captured keys, and key repeat that stops when the host key is up.
- Installer: runs the programs a package asks to run at installation, and
  reports Nokia as the manufacturer on Nokia devices.
- Speech: the phone's built-in speech synthesiser (`(tts)` playback) is
  spoken by the host's synthesiser (SAPI on Windows). Eloquence and the voices
  of Mobile Speak run as guest code and play through the emulated DevSound.
- Kernel: server and object names are matched without regard to case when the
  exact name is not found.
- Telephony: a request for network changes stays pending instead of failing,
  and a custom API subsession can be opened.
- DevSound: one buffer is handed to the client at a time.
- `keep-unlisted-language` in `config.yml` keeps a system language that the
  firmware does not list. Off by default: the phone's own texts are then
  missing and application names become unreadable.

The three guest programs are in `src/guest`. They are built with the S60 3rd
Edition FP2 SDK (GCCE, `bldmake bldfiles` and `abld build gcce urel` in each
`group` folder) and belong in the emulator's `patch` folder, next to the patch
DLLs. The emulator copies them to the guest's `C:\sys\bin` and starts them.

## What works

- TALKS 5.50: registration, speech with the phone's own synthesiser through
  the host, speech with Eloquence, reading of the Menu grid, folders, list
  dialogs and settings views.
- Mobile Speak 5.90: installation, start with its tune, speech.

## Known gaps

- No standby (idle) screen: the phone application does not run.
- The magnifiers (ZOOMS, Mobile Magnifier) are not supported.
- Speed and volume set in TALKS do not reach the host's synthesiser.
- With Mobile Speak chosen, speech starts at the first key press after its
  start tune, not by itself.
- Only tested on the device named above.
