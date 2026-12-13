# LDN ID
An Experimental Sysmodule to patch the Local Multiplayer Syscalls to allow cross title Talk. Specifically helpful to allow matchmaking with S2 players on homebrew software getting started through Title Override

Controlled from an Ultrahand overlay. The Switch 2 needs no module, and the homebrew needs no changes.

## Why this is needed

Local wireless (LDN) only connects consoles that use the same *LocalCommunicationId*, and the system only lets an app use the IDs listed for its own title. Homebrew on a Switch 2 runs inside another title and gets that title's IDs, so it can't connect to the same homebrew installed on a Switch 1 as NSP or playing forwarded through another Title.

LDN ID makes the Switch 1 use whichever ID the other console expects. The app doesn't notice.

## Features

- Join lobbies hosted under any title
- Host under the ID the other console needs, learned automatically
- Pick a learned ID, or type one in
- Enable it per app; everything else uses normal local wireless
- No ID lists to maintain

## Requirements

- Switch 1 with Atmosphère, firmware 10.0.0 or newer
- Ultrahand Overlay
- No other module that handles `ldn:u`, such as ldn_mitm

## Installation

1. Copy the contents of the release to the root of your SD card.
2. Reboot.


### First start
1. Start your homebrew.
2. Open the **LDN ID** overlay and set **Use LDN ID for it** to **Yes**.
3. Restart the homebrew.

Homebrew started by holding R on a game is always handled, so you can skip this.


### Joining
Search and join as usual.

A Switch 1 with this Sysmodule can join any ID.

### Hosting
The Switch 1 has to know the other console's ID first. There are a few ways todo this:


1. Host on the Switch 2. Search for that lobby on the Switch 1. After that, leave **Host lobbies as** on **Automatic** and host on the Switch 1. The ID is remembered.



2. Host on the Switch 1 under any ID first. Try to join with the Switch 2. The error message will tell u what ID the Switch 2 wants. Add that ID manually on the Switch 1 hosting in the Ultrahand Overlay. Close and reopen Session under that ID. Switch 2 should now be able to join.


### Names for IDs (optional)
Add them to `sdmc:/config/ldn_id/config.ini`:

```ini
[names]
0123456789ABCDEF = My game
```

Keep a copy: installing an update replaces this file.


## Limitations

- A lobby has one ID. Switch 2 consoles running under **different** titles can't join the same lobby, so start the homebrew from the same title on each of them.


## Uninstalling

Delete these from the SD card and reboot:

- `atmosphere/contents/42000000004C4944`
- `switch/.overlays/ldn_id.ovl`
- `config/ldn_id`

## Building

Needs devkitPro with `switch-dev`, `switch-zlib` and `switch-minizip`.

```sh
./setup.sh   # once: downloads and builds the dependencies
./build.sh   # puts the files for the SD card in out/
```

## Credits

- [Atmosphère](https://github.com/Atmosphere-NX/Atmosphere) and libstratosphere
- [ldn_mitm](https://github.com/spacemeowx2/ldn_mitm) and [ldn_debug_logger](https://github.com/Julienraptor01/ldn_debug_logger), which the module's structure follows
- [libnx](https://github.com/switchbrew/libnx) and [switchbrew](https://switchbrew.org/wiki/LDN_services)
- [libultrahand](https://github.com/ppkantorski/libultrahand)
