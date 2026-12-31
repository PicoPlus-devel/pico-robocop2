# pico-robocop2

**pico-robocop2** is an emulator of Data East's arcade game **RoboCop 2** (1991) for RP2350-based microcontroller boards with PSRAM or 16 MB of flash, with video and audio over HDMI. Besides HDMI, LCD screens are supported, starting with the [Fruit Jam Touch Deck](#fruit-jam-touch-deck). It emulates the board: the 68000 main CPU at 14 MHz, the two DECO 55 tile generators (four scrolling playfields), the DECO 52 sprite generator, the DECO 146 that holds the inputs, the DIP switches and the protection, and the sound board, a Hudson HuC6280 with a Yamaha YM2203, a Yamaha YM2151 and two OKI MSM6295s for the sampled music, voices and effects. The emulation is based on the cninja driver of [MAME](https://www.mamedev.org/) with MAME's Data East devices, the 68000 core [Musashi](https://github.com/kstenerud/Musashi), and MAME's HuC6280, YM2203, YM2151 and MSM6295 emulations.

It runs on the [Adafruit Fruit Jam](https://www.adafruit.com/product/6200), the [Pimoroni Pico Plus 2](https://shop.pimoroni.com/products/pimoroni-pico-plus-2?variant=42092668289107) with the Adafruit DVI breakout, the [Murmulator M2](https://murmulator.ru), the [Adafruit Feather RP2350 with HSTX Port](https://www.adafruit.com/product/6130) with PSRAM, the [Olimex RP2040-PICO-PC](https://www.olimex.com/Products/MicroPython/PICO/RP2040-PICO-PC/) with a Pimoroni Pico Plus 2, the [Pico Computer 3](https://github.com/UKTailwind/Pico-Computer-3), and the [PCB for the Waveshare RP2350-PiZero](https://github.com/PicoPlus-devel/pico-infonesPlus#pcb-with-waveshare-rp2350-pizero); see [Supported hardware](#supported-hardware). Without PSRAM, the game runs from the board's flash memory on a board with 16 MB of it; see [Boards without PSRAM](#boards-without-psram).

The Adafruit Fruit Jam can also be used with the [Fruit Jam Touch Deck 2.8"](https://www.adafruit.com/product/6562) display instead of a monitor; see [Fruit Jam Touch Deck](#fruit-jam-touch-deck).

It uses the same menu, display, audio and controller framework as this family of emulators:

- NES: [pico-infonesPlus](https://github.com/PicoPlus-devel/pico-infonesPlus)
- Super Nintendo: [pico-snesPlus](https://github.com/PicoPlus-devel/pico-snesPlus)
- Sega Master System / Game Gear: [pico-smsplus](https://github.com/PicoPlus-devel/pico-smsplus)
- Game Boy / Game Boy Color: [pico-peanutGB](https://github.com/PicoPlus-devel/pico-peanutGB)
- Sega Mega Drive / Genesis: [pico-genesisPlus](https://github.com/PicoPlus-devel/pico-genesisPlus)
- OutRun: [pico-outrun](https://github.com/PicoPlus-devel/pico-outrun)
- 1943 and 1943 Kai: [pico-1943](https://github.com/PicoPlus-devel/pico-1943)
- Salamander and Lifeforce: [pico-salamander](https://github.com/PicoPlus-devel/pico-salamander)
- Double Dragon and Double Dragon II: [pico-ddragon](https://github.com/PicoPlus-devel/pico-ddragon)
- Contra: [pico-contra](https://github.com/PicoPlus-devel/pico-contra)
- Rastan: [pico-rastan](https://github.com/PicoPlus-devel/pico-rastan)
- Teenage Mutant Ninja Turtles and M.I.A.: [pico-tmnt](https://github.com/PicoPlus-devel/pico-tmnt)
- Golden Axe, Altered Beast and other System 16 games: [pico-system16](https://github.com/PicoPlus-devel/pico-system16)
- RoboCop: [pico-robocop](https://github.com/PicoPlus-devel/pico-robocop)
- Phoenix: [pico-phoenix](https://github.com/PicoPlus-devel/pico-phoenix)
- Moon Cresta: [pico-mooncresta](https://github.com/PicoPlus-devel/pico-mooncresta)
- Pac-Man, Galaga, 1942 and other games: [pico-galagino](https://github.com/PicoPlus-devel/pico-galagino)

**The ROM set is not included and must be supplied by the user.** It is copyright Data East and is not distributed with this project.

**updateAll can download the ROM set.** updateAll, the ROM set installer included in every release as `updateAll.exe` (Windows; a Python version for Linux and macOS is available in pico-bootLoader), downloads the set from a third-party database when it is not at hand and installs it on the SD card. The user remains responsible for holding the rights to the set. See [Game data](#game-data).

The emulator can also be started from [pico-bootLoader](https://github.com/PicoPlus-devel/pico-bootLoader), where it appears in the Arcade category.

***

## Getting started

1. **Flash the emulator.** Download the `.uf2` for your board from the [Releases](https://github.com/PicoPlus-devel/pico-robocop2/releases) page; the possible configurations are listed under [Supported hardware](#supported-hardware), with the file name for each board and a link to the wiring instructions. Hold BOOTSEL, connect the board over USB, and copy the `.uf2` onto the `RP2350` drive that appears.
2. **Prepare the SD card.** Format a microSD card as FAT32 (recommended) or exFAT. The board creates the folder `/roms/arcade/ROBOCOP2` the first time it starts with the card inserted, and shows which files are missing.
3. **Copy the ROM set.** Copy MAME's `robocop2.zip` into `/roms/arcade/ROBOCOP2`, with a card reader or through [USB drive mode](#usb-drive-mode) from the screen that reports the missing files. The ROM set is not part of this project, and holding the rights to it is the user's responsibility; [Game data](#game-data) describes which versions are accepted and how the files are recognised, and how `updateAll`, included in every release, installs the set from a Windows computer.
4. **Play.** Insert the card and power on the board. Loading the game takes about six seconds. Press **SELECT** to insert a coin and **START** to start a game.

***

## Screenshots

The [graphical menu](#graphical-menu) of the program:

<table>
  <tr>
    <td><img width="250" alt="The splash screen, with an arcade cabinet and the credits" src="docs/screenshots/menu-splash.png" /></td>
    <td><img width="250" alt="The settings menu over a running game" src="docs/screenshots/menu-settings.png" /></td>
    <td><img width="250" alt="The DIP switches of the game in the settings menu" src="docs/screenshots/menu-dips.png" /></td>
  </tr>
  <tr>
    <td align="center">Splash screen</td>
    <td align="center">Settings over the running game</td>
    <td align="center">DIP switches</td>
  </tr>
</table>

The game as the emulator draws it. The pictures were captured with the [host test harness](#host-test-harness), which runs the same emulation as the firmware; on the board the 320 x 240 picture fills the display. `tools/screenshots.sh` makes them again from your own ROM set.

<table>
  <tr>
    <td><img width="320" alt="RoboCop 2: the title screen of the attract mode" src="docs/screenshots/robocop2-title.png" /></td>
    <td><img width="320" alt="RoboCop 2: RoboCop and a street gang in front of a wall with graffiti, a burnt-out car in front" src="docs/screenshots/robocop2-street.png" /></td>
  </tr>
  <tr>
    <td><img width="320" alt="RoboCop 2: RoboCop between gunmen in front of a brick wall" src="docs/screenshots/robocop2-gunmen.png" /></td>
    <td><img width="320" alt="RoboCop 2: two bikers on motorcycles, one rearing up, in front of a brick wall" src="docs/screenshots/robocop2-bikers.png" /></td>
  </tr>
</table>

***

## Status and limitations

> [!NOTE]
> This is work in progress. RoboCop 2 runs with sound on the Adafruit Fruit Jam; the other boards need more testing.

Worth knowing before you start:

- **PSRAM or 16 MB of flash is required.** On a board with 8 MB of PSRAM, the game's data, about 7.4 MB, is built there each time it starts. On a board without PSRAM, it is copied into the board's flash the first time the game starts, which takes a board with 16 MB of flash. See [Boards without PSRAM](#boards-without-psram).
- **The game runs at 60 Hz**, the refresh rate of the HDMI output, one frame of the arcade board per frame of the display. The arcade board runs at 57.8 Hz, so the game runs about 3.8% faster than in the arcade. The sound chips keep their pitch: they are rendered in real time.
- **In the heaviest scenes, every other picture is drawn.** Where the 68000 and the drawing do not fit in one frame together, 30 pictures a second are shown while the game and its sound keep running at 60. Each picture is drawn behind the display's beam, so it is never shown half drawn.
- **Two players**, each with a controller.
- **No save states, and high scores are not kept.** A high score survives until the board is reset or powered off.
- **The DIP switches start at MAME's defaults.** They can be changed in the settings menu; see [DIP switches](#dip-switches).
- Development and testing take place on the host test harness and on the Adafruit Fruit Jam. The other supported boards are built by the release workflow but need more testing. Running without PSRAM has been tested on the Fruit Jam with the *Disable PSRAM* setting.

***

## Game data

One MAME set is supported, in four versions:

| Game | MAME set | SD card folder |
| --- | --- | --- |
| RoboCop 2 | `robocop2` (Euro/Asia v0.10), or its clones `robocop2u` (US v0.10), `robocop2ua` (US v0.05) and `robocop2j` (Japan v0.11) | `/roms/arcade/ROBOCOP2` |

The versions differ in the program ROMs of the 68000. The first complete one is used, in the order of the table. MAME's `robocop2.zip` takes about 3 MB on the card.

Copy the set to its folder in either form:

- **The zip as it is**: `robocop2.zip`. Merged, split and non-merged sets all work. In MAME's merged zip the clones are in subfolders of the archive; they are found there. A split clone set, such as `robocop2u.zip`, needs its parent's zip, `robocop2.zip`, in the same folder.
- **The files, unzipped.** Subfolders named after the set or its clones (`robocop2`, `robocop2u`, ...), which unzipping commonly produces, are searched as well.

Files are recognised by their size and CRC32, so a corrupt or different file is never loaded, and their names do not matter. Unzipped files under their MAME names, as updateAll installs them, are found faster: their CRC32 is checked when the game is started rather than when the board starts. The priority PROM of the set is not needed. The board creates the folder on first start.

**updateAll installs the set.** `updateAll.exe`, a program for Windows 10 and 11, is included in every release of pico-robocop2, among the files at the end of the release page. It runs on a computer with the SD card inserted: it takes `robocop2.zip` from a folder of your choice, or downloads it when it is not there, and writes the set, unzipped, into `/roms/arcade/ROBOCOP2`. It installs the Euro/Asia version v0.10, `robocop2`. It is a single file and needs no installation. The program is not signed, so Windows may show "Windows protected your PC" the first time it is started; select **More info**, then **Run anyway**.

1. Start `updateAll.exe`. It selects a removable drive by itself; under **SD card**, check that it is the card, or choose another.
2. Under **Zip folder**, choose the folder with the MAME zips you already have, if any.
3. Under **Sets to install**, untick the sets that are not wanted. updateAll also installs the sets of other applications of this family, such as pico-galagino and pico-outrun; pico-robocop2 needs only the set **RoboCop 2**. The **Status** column shows which sets are already complete on the card.
4. Select **Install**.

By default, zips that are not in the zip folder are downloaded from [ArcadeROMsDB_MiSTer](https://github.com/zakk4223/ArcadeROMsDB_MiSTer), a third-party database that is not part of this project. The user is responsible for holding the rights to the ROM sets, whether they are supplied as zips or downloaded. To use only your own zips, untick **Download missing files**.

updateAll is maintained in [pico-bootLoader](https://github.com/PicoPlus-devel/pico-bootLoader), whose SD-card archive carries it as well. The same installer is also available there as a Python script, `updateAll.py`, for Linux and macOS, and as a PowerShell script, `updateAll.ps1`. The [updateAll README](https://github.com/PicoPlus-devel/pico-bootLoader/blob/main/updateAll/README.md) describes all three and their options.

When no version is complete, the board shows a screen that names the missing files. **SELECT** opens the settings menu from that screen; its *USB drive mode* shows the SD card on a computer, so the ROM set can be copied to it without removing the card. After leaving the menu, the board restarts and looks for the set again.

***

## Supported hardware

An RP2350 board is required, and video must run over HSTX or go to the display of the [Fruit Jam Touch Deck](#fruit-jam-touch-deck). A board without PSRAM needs 16 MB of flash; see [Boards without PSRAM](#boards-without-psram). Only the eight hardware configurations below are built; the build stops with an error for RP2040 boards and for the configurations that use the bit-banged PicoDVI driver.

| HW_CONFIG | Hardware | Binary |
| --- | --- | --- |
| 2 | [Pimoroni Pico Plus 2](https://shop.pimoroni.com/products/pimoroni-pico-plus-2?variant=42092668289107) with the [Adafruit DVI Breakout](https://www.adafruit.com/product/4984) and a microSD breakout, on a breadboard or on the [PicoNES PCB](https://github.com/PicoPlus-devel/pico_shared/blob/main/PCB/README.md). A Raspberry Pi Pico 2 has no PSRAM and cannot run the game. | `picoRoboCop2_AdafruitDVISD_pico2_arm.uf2` |
| 8 | [Adafruit Fruit Jam](https://www.adafruit.com/product/6200) | `picoRoboCop2_AdafruitFruitJam_arm_piousb.uf2` |
| 13 | [Murmulator M2](https://murmulator.ru) | `picoRoboCop2_MurmulatorM2_arm.uf2` |
| 14 | [Adafruit Feather RP2350 with HSTX Port](https://www.adafruit.com/product/6130) with 8 MB PSRAM, TLV320DAC3100 I2S DAC and microSD breakout | `picoRoboCop2_AdafruitFeatherRP2350_TLV320DAC3100_arm_piousb.uf2` |
| 15 | [Olimex RP2040-PICO-PC](https://www.olimex.com/Products/MicroPython/PICO/RP2040-PICO-PC/) with a Pimoroni Pico Plus 2 | `picoRoboCop2_OlimexPicoPC_arm.uf2` |
| 17 | [Pico Computer 3](https://github.com/UKTailwind/Pico-Computer-3) | `picoRoboCop2_PicoComputer3_arm.uf2` |
| 18 | [PCB for the Waveshare RP2350-PiZero](https://github.com/PicoPlus-devel/pico-infonesPlus#pcb-with-waveshare-rp2350-pizero), with or without PSRAM | `picoRoboCop2_WaveShareRP2350PiZeroLiuPCB_arm_piousb.uf2` |
| 19 | [Adafruit Fruit Jam](https://www.adafruit.com/product/6200) with the [Fruit Jam Touch Deck 2.8"](https://www.adafruit.com/product/6562) | `picoRoboCop2_AdafruitFruitJamTouchDeck_arm_piousb.uf2` |

Notes per configuration:

- **HW_CONFIG 8**: no additional hardware is required apart from one or two USB game controllers. Button 2 switches the NeoPixel VU meter on and off.
- **HW_CONFIG 14**: the Feather RP2350 is sold [with 8 MB PSRAM onboard](https://www.adafruit.com/product/6130) and [without PSRAM](https://www.adafruit.com/product/6000); only the variant with PSRAM, or one with an 8 MB PSRAM chip soldered on, runs the game. The 8 MB of flash of the variant without PSRAM are not enough to run it from flash.
- **HW_CONFIG 15**: a board with 8 MB of PSRAM is required, with its chip select on GPIO 8 or GPIO 47. A NES or SNES controller can be connected to the UEXT connector: clock on GPIO 5, latch on GPIO 9 and data on GPIO 20.
- **HW_CONFIG 17**: the Pico Computer 3 has 8 MB of PSRAM on the board. Up to two NES or SNES controllers and a Wii Classic controller connect to its I/O header H4; see [Pico Computer 3](https://github.com/PicoPlus-devel/pico-infonesPlus#pico-computer-3) in the pico-infonesPlus readme.
- **HW_CONFIG 18**: a PCB for the [Waveshare RP2350-PiZero](https://www.waveshare.com/rp2350-pizero.htm), designed by Liu Szuping ([szuping](https://github.com/szuping)). Without PSRAM the game runs from the board's 16 MB of flash. An 8 MB PSRAM chip is optional and has to be soldered onto the RP2350-PiZero; a board that combines it with a non-Winbond flash chip needs the [flash_config fix](https://github.com/PicoPlus-devel/pico-infonesPlus#psram-with-a-non-winbond-flash-chip) first. During play, some TVs and monitors lose the picture for a few seconds at a time, while others show it without interruption. This is a limitation of the RP2350-PiZero at 384 MHz. See [PCB with Waveshare RP2350-PiZero](https://github.com/PicoPlus-devel/pico-infonesPlus#pcb-with-waveshare-rp2350-pizero) in the pico-infonesPlus readme.
- **HW_CONFIG 19**: the Adafruit Fruit Jam with the [Fruit Jam Touch Deck 2.8"](https://www.adafruit.com/product/6562) display in place of a monitor; see [Fruit Jam Touch Deck](#fruit-jam-touch-deck).
- **Audio** is sent over HDMI by default. Configurations 8, 13, 14, 17 and 18 also have an I2S audio output, selected with *External Audio* in the settings menu; on the Fruit Jam, plugging in headphones selects it automatically. Configuration 2 has HDMI audio only. Configuration 15 plays the sound through HDMI and the board's audio jack at the same time. Configuration 19 has no HDMI output and always plays the sound through the speaker or the headphone jack of the Fruit Jam.

### Boards without PSRAM

The game's data does not fit in the internal SRAM of the RP2350. On a board with PSRAM it is built there each time the game starts. On a board without PSRAM, it is copied into the board's flash memory, after the program, the first time the game is started: a screen shows the progress of the copy, the board restarts, and the game starts. Later starts use the copy and take a fraction of a second. On the Adafruit Fruit Jam, with its PSRAM switched off by the *Disable PSRAM* setting, the copy took 44 seconds, and the game ran from flash; its heaviest scenes, which drop frames with PSRAM as well, dropped a few more.

The game needs 7680 KB of flash. Without PSRAM it runs only on a board with 16 MB of flash, such as the RP2350-PiZero of configuration 18; a board with 4 MB or 8 MB of flash and no PSRAM shows a screen that names the game with the flash it needs.

Started from pico-bootLoader, the program sits 512 KB further into flash, so the room is 512 KB less. Another application that the loader writes into flash can overwrite the copy, which is then made again the next time the game starts. The loader's attract mode starts the emulator on boards without PSRAM as well, and copies the game first when it is not in flash.

For wiring and assembly instructions, see the setup sections of the [pico-infonesPlus README](https://github.com/PicoPlus-devel/pico-infonesPlus#setup). Flashing works the same for every board: hold BOOTSEL while connecting the board over USB, then copy the `.uf2` file onto the USB drive that appears.

***

## Overclocking

All eight configurations run at **384 MHz at 1.35 V**, as pico-salamander and pico-outrun do. The clock is fixed, and the *Overclock* entry of the settings menu is not shown. The 68000 and the drawing run on the first core; the second core feeds the display and runs the sound board in between, a frame behind. When a frame takes longer than the display allows, pictures are left out (see [Status and limitations](#status-and-limitations)), so the game and its sound keep their speed.

Use this software at your own risk. I am not responsible in any way for damage to your board and/or connected peripherals caused by using this software or by incorrect wiring or voltages.

***

## Fruit Jam Touch Deck

<img src="docs/images/TouchDeck.jpg" width="400" alt="The Fruit Jam Touch Deck 2.8-inch display (Rev A) on a Fruit Jam">

The [Adafruit Fruit Jam Touch Deck 2.8"](https://www.adafruit.com/product/6562) is a 320 x 240 display that plugs onto the Fruit Jam and is used instead of a monitor. There is no HDMI output. Flash `picoRoboCop2_AdafruitFruitJamTouchDeck_arm_piousb.uf2` instead of the Fruit Jam binary.

- The picture is shown as on a monitor, one pixel of the game to one pixel of the display.
- The settings menu does not offer the screen mode, the scanline type, *External Audio* or the overscan fix for the menus: the display has no scanlines and no overscan, and the sound always comes from the speaker or the headphone jack of the Fruit Jam.
- The touch screen and the buttons of the Touch Deck are not used.
- The USB-C port of the Fruit Jam appears on a computer as a serial port that carries the emulator's log messages, and in [USB drive mode](#usb-drive-mode) also as a drive.

***

## SD card setup

The SD card holds the ROM set and the settings, and is required.

1. **The ROM set.** Format the card as FAT32 (recommended) or exFAT and copy the set into `/roms/arcade/ROBOCOP2`; see [Game data](#game-data). The folder is created automatically on first start.
2. **Settings.** Screen mode, audio output and the other options of the settings menu are stored in `/settings_ARC.dat` in the root of the card. The file is shared by all arcade games of this family. The DIP switches are kept in `/SAVES/ROBOCOP2/ROBOCOP2.DIP`.

There are no save files: the game has no save states, and high scores are not written to the card.

***

## Graphical menu

<img src="docs/screenshots/graphical-menu.png" alt="The splash screen, the settings over a running game, the game's DIP switches and a message about the game files">

- The settings and the messages have the same look, with the colors selected with **Theme** in the settings menu: *Dark*, *Light* or *NES grey*. The settings open in a panel; during a game, the game remains visible around and through it.
- Changed settings are saved when the settings are closed, also when that is done with an entry such as *Reset Game*. **UNDO** takes back the changes made since the settings were opened, and **DEFAULT** restores the default values; SELECT goes to these two buttons. A change that restarts the board or the game asks for confirmation first.
- The monitor of the cabinet on the splash screen shows a title screen and a few seconds of the game, repeated for as long as the splash screen is shown.
- A short tune is played with the splash screen, and the line under the title ends in a firework on its last chord. The game then starts. The tune starts 4 seconds after the video signal, because a monitor needs a few seconds before it shows a picture. Any button closes the splash screen and ends the tune. The tune can be turned off with **Startup tune** in the settings menu. The splash screen is not shown when the emulator is started from pico-bootLoader.
- While the game is read from the SD card into PSRAM, its title and a progress bar are shown.
- With **Button clicks** in the settings menu, a short click is heard when a button is pressed in the settings. It is off by default.
- **System info** in the settings menu shows the version, the board the program was built for, a QR code that links to this repository, and the available space and size of the SD card, the flash memory, the internal SRAM and PSRAM.

***

## USB drive mode

The SD card can be handed to a computer as an ordinary USB mass storage device, so the ROM set can be copied onto it without moving the card to a card reader.

Open the settings menu (**SELECT + START** during the game, **SELECT** when the game is not on the card), select **USB drive mode**, and connect the board's USB port to a computer. The card is unmounted and appears on the computer as a removable drive. Copy or delete files, then eject the drive on the computer: the card is remounted and the game resumes.

**B** also leaves the screen. If no computer has claimed the drive within twenty seconds, it closes by itself. The entry is also available on the screen that reports missing game data; after leaving the menu from that screen, the board restarts and looks for the set again.

On the Fruit Jam with the [Touch Deck](#fruit-jam-touch-deck) (HW_CONFIG 19), the USB-C port is also the serial port for log messages. Entering and leaving USB drive mode disconnects and reconnects the port for about a second, as the drive is added to it and removed again.

***

## Controllers

| Controller | What works |
| --- | --- |
| USB gamepad (XInput, DualShock 4 / DualSense, generic HID, 8BitDo) | Everything. The *Button Layout* setting chooses the buttons; see [In-game controls](#in-game-controls). |
| USB keyboard | Everything: the arrow keys move, **Z** shoots left, **X** or **C** jumps, **V** shoots right, **S** is Start and **A** is Coin. In the menus, Enter selects and Esc goes back. |
| SNES controller on the GPIO port | Everything. |
| NES controller (USB or GPIO port) | Playable with two of the three buttons: **B** shoots left and **A** jumps. Shooting to the right is not available. |
| Wii Classic / SNES-Classic-mini pad (I2C port) | Everything, with the same button labels as the SNES controller. Player 1 only. |

The first USB controller or keyboard, the controller on the first GPIO port and the Wii Classic controller are combined into player 1; the second USB controller and the controller on the second GPIO port into player 2.

***

## In-game controls

The RoboCop 2 cabinet has an eight-way joystick and three buttons for each player: shoot to the left, jump, and shoot to the right.

On a NES controller, **B** shoots left and **A** jumps. On a controller with four face buttons (SNES, Xbox, PlayStation, Wii Classic), the *Button Layout* setting in the settings menu chooses the buttons, as in pico-infonesPlus. **NES**, the default, uses them as a NES controller: the bottom button shoots left, the right one jumps and the left one shoots right. **SNES** uses them as SNES games do: the left button shoots left, the bottom one jumps and the right one shoots right. In both layouts the top button jumps as well. All arcade games share the setting.

| Action | NES controller | Button Layout SNES | Button Layout NES | Keyboard |
| --- | --- | --- | --- | --- |
| Shoot left | B | Y | B | Z |
| Jump | A | B or X | A or X | X or C |
| Shoot right | - | A | Y | V |

The two layout columns name the buttons as on a SNES controller. On an Xbox pad, SNES Y, B, A and X are X, A, B and Y; on a PlayStation pad they are Square, Cross, Circle and Triangle.

| Action | SNES / Wii Classic | Xbox pad | PlayStation pad | Keyboard |
| --- | --- | --- | --- | --- |
| Move | D-pad | D-pad | D-pad | Arrow keys |
| 1 player start | Start | Menu | Options | S |
| 2 player start | Start on the second controller | Menu on the second controller | Options on the second controller | - |
| Insert a coin | Select (on release) | View | Share | A |
| Frame rate display on/off | Start + A | Menu + B | Options + Circle | S + X |
| Settings menu | Select + Start | View + Menu | Share + Options | A + S |

A coin is inserted when SELECT is released, and only when no other button was pressed while it was held, so opening the settings menu does not insert a coin. Each controller's SELECT feeds its own coin slot. While START is held, A switches the frame rate display (in the top left corner of the picture) on or off. Shooting to the left has a rapid fire setting, *Rapid Fire on B*, named after the NES controller's button.

**SELECT + START** opens the settings menu while the game keeps its state. It offers the screen mode (with or without scanlines) and the scanline type, the frame rate display, audio on/off, the button layout, rapid fire on B, the external audio output on boards that have one, the volume of the speaker or audio jack on the Fruit Jam, the Feather RP2350 with the TLV320DAC3100 and the Olimex RP2040-PICO-PC (a short tune plays while it is selected), the NeoPixel VU meter on the Fruit Jam, *Reset Game*, the controller test screen, [USB drive mode](#usb-drive-mode), BOOTSEL mode, the [theme, startup tune and button clicks](#graphical-menu) of the menu, *System info*, the overscan fix for the menus and the [DIP switches](#dip-switches) of the game. When started from pico-bootLoader, it also offers *Return to boot loader*. Changes are saved when the menu is closed, see [Graphical menu](#graphical-menu).

### DIP switches

While the game is running, the settings menu also lists its DIP switches, under a heading of their own. A changed switch restarts the game; the menu asks for confirmation first. **DEFAULT** selects MAME's defaults. The choices are kept per version of the game, in `/SAVES/ROBOCOP2` on the SD card.

| Setting | Choices |
| --- | --- |
| Coin A, Coin B | 3 coins 1 credit, 2 coins 1 credit, 1 coin 1 credit, up to 1 coin 6 credits |
| Lives | 1, 2, 3, 4 |
| Time | 400, 300, 200 or 100 seconds for a stage |
| Health | 17, 24, 33, 40 |
| Continues | Off, On |
| Demo sounds | Off, On |
| Bullets | Least, Less, Normal, More |
| Enemy movement | Slow, Normal, Fast, Fastest |
| Enemy strength | Less, Normal, More, Most |
| Enemy weapon speed | Normal, Fast |
| Game over message | Off, On |

The flipped picture of a cocktail table is not offered.

***

## Building from source

Requirements: the Raspberry Pi Pico SDK (`PICO_SDK_PATH`), Pico-PIO-USB (`PICO_PIO_USB_PATH`) for the configurations that use it, the `arm-none-eabi` toolchain and `picotool`.

```sh
git clone --recursive https://github.com/PicoPlus-devel/pico-robocop2.git
cd pico-robocop2
./bld.sh -c 8 -2        # one configuration: HW_CONFIG 8 (Fruit Jam)
./bld.sh -b -c 8 -2     # the same, built for pico-bootLoader (releases_bl/)
./buildAll.sh           # every supported configuration (releases/)
./bld.sh -h             # all options
```

Every configuration must be built with `-2` (RP2350). `EXTRA_CMAKE_ARGS=-DR2_FRAME_STATS=1` prints over the serial console, every five seconds, the frame rate, the pictures drawn, the time a frame takes per part (the 68000, the sound board and its chips, drawing per layer), the time left before the display needs the next frame and the HDMI audio queue. The printout itself holds the first core for about two frames, which is heard as a short gap in the sound every five seconds; the normal build has none.

Three more options are for testing the flash copy of [Boards without PSRAM](#boards-without-psram). `-DFLASH_STORE_TEST=1` runs the game from the flash copy on a board with PSRAM as well. `-DFLASH_STORE_LIMIT_KB=3072` gives the copy no more flash than a Raspberry Pi Pico 2 has. In a build for pico-bootLoader (`-b`), `-DFLASH_STORE_ATTRACT_TEST=1` makes every start from the loader's menu behave as a start by its attract mode.

Generated files are checked in, so the build does not need Python. `robocop2/musashi/m68kops.c` holds Musashi's 68000 opcode handlers with the dispatch tables of `tools/m68k_dispatch.py` in place of the jump table Musashi builds at run time; the script also marks the handlers the game runs most (`robocop2/musashi/hot_handlers.txt`, from the host harness's `--profile`) for placement in SRAM. `robocop2/r2_deco146_table.h`, the read table of the DECO 146, comes from the port table of MAME's `deco146.cpp` through `tools/mkdeco146.py`:

```sh
cd /path/to/Musashi && gcc -o m68kmake m68kmake.c && ./m68kmake . m68k_in.c && cd -
tools/m68k_dispatch.py /path/to/Musashi/m68kops.c robocop2/musashi --hot robocop2/musashi/hot_handlers.txt
tools/mkdeco146.py /path/to/mame/src/mame/dataeast/deco146.cpp > robocop2/r2_deco146_table.h
```

The built-in screensaver image (`DefaultSS444.c`, `DefaultSS555.c`) is made from the title screen by `tools/mkdefaultss.py`, the screenshots of this README by `tools/screenshots.sh`, and the menu artwork of pico-bootLoader by `tools/mkartwork.py` from the frames of `tools/capture_footage.sh`; all take the pictures from your own ROM set through the host harness. `tools/mkupdateall.py` writes the set into pico-bootLoader's `updateAll/updateAll.json` from the ROM table, `robocop2/r2_sets.c`.

The picture of the splash screen (`splash_picture.h`) is made from `assets/SplashPicture.png` with pico_shared's `tools/mkpicture8.py`. The moving picture on the cabinet's monitor is made by the same tool from frames of RoboCop 2, captured with the host harness.

### Host test harness

The emulated board in `robocop2/` is plain C without Pico dependencies, and also builds for Linux. `hosttest/build.sh` builds `hosttest/r2_host`, which runs the game on a PC, writes frames as PPM and the sound as WAV, profiles the 68000 (`--profile`) and the sound CPU (`--subprofile`), plays the sound commands one by one (`--sndcmds`) with a choice of sound chips (`--sndmask`), or plays it live in a window with SDL2 (`--live`). Run it without arguments for its usage; the options are described at the top of `hosttest/r2_host.c`. With `--store`, `r2_host` copies the game into a simulated flash, as a board without PSRAM does, checks the copy against the data built for PSRAM, and runs the game from it.

```sh
hosttest/build.sh
./hosttest/r2_host ~/roms/arcade robocop2 1200 200 out --wav out/robocop2.wav
./hosttest/r2_host ~/roms/arcade robocop2 --live
```

***

## Credits and licence

- pico-robocop2, and the [pico_shared](https://github.com/PicoPlus-devel/pico_shared) framework it is built on: [Frank Hoedemakers](https://github.com/fhoedemakers), who also maintains the sister projects listed at the top of this README.
- cninja driver and the DECO 55 tile generator: the MAME project, by Bryan McPhail. DECO 52 sprites: Bryan McPhail and David Haywood. DECO 146: David Haywood and Charles MacDonald. Interrupt controller: Dirk Best. Buffered sprite RAM: Aaron Giles. HuC6280 CPU core: Bryan McPhail. MSM6295: Mirko Buffoni and Aaron Giles. The SSG of the YM2203: Aaron Giles's ymfm, by way of pico-1943. These parts are under the BSD-3-Clause licence.
- YM2203 FM emulation: MAME's `fm.cpp` (MAME 0.229), by Jarek Burczynski and Tatsuyuki Satoh, by way of pico-robocop and pico-1943; GPL-2.0-or-later.
- YM2151 emulation: MAME's `ym2151.cpp` (MAME 0.229), by Jarek Burczynski and Ernesto Corvi, by way of pico-system16 and pico-salamander; GPL-2.0-or-later.
- 68000 CPU core: Musashi, by Karl Stenerud; MIT licence. By way of pico-robocop, pico-system16, pico-tmnt, pico-rastan and pico-salamander.
- See [robocop2/LICENSE](robocop2/LICENSE) for which file comes from where.
- The menu, HDMI driver, PSRAM allocator, SD card and controller code in pico_shared are shared with the sister projects. HSTX video driver and I2S audio: [@fliperama86](https://github.com/fliperama86) and [@frenskefrens](https://github.com/fhoedemakers). (S)NES and Wii controller support: [@PaintYourDragon](https://github.com/PaintYourDragon) and [Adafruit](https://www.adafruit.com). Olimex RP2040-PICO-PC support: [DnCraptor](https://github.com/DnCraptor). Pico Computer 3 support: [javavi](https://github.com/javavi).
- The ROM loader, the drawing in bands, the sound board on the second core and the host harness follow pico-robocop, pico-system16, pico-tmnt, pico-rastan, pico-contra, pico-ddragon, pico-salamander, pico-1943 and pico-galagino.
- miniz (inflate and CRC32): Rich Geldreich and others; see the licence text in [third_party/miniz/miniz.c](third_party/miniz/miniz.c).
- updateAll, the ROM set installer included in the releases as `updateAll.exe`: [pico-bootLoader](https://github.com/PicoPlus-devel/pico-bootLoader/tree/main/updateAll), under the GNU General Public License v3.0, built with miniz and cJSON (MIT licence). Its source is in that repository.

### Use of AI

The emulation core (the board's memory map, the video, the protection chip, the sound board and the graphics decoding), the board glue and the host harness were developed by Frank Hoedemakers with the help of [Anthropic Claude](https://www.anthropic.com/claude) (Opus 5.5).

### Licence

The project is distributed under the GNU General Public License v3.0; see [LICENSE](LICENSE).

RoboCop 2 is copyright 1991 Data East Corporation. RoboCop is a trademark of its rights holders. This project is not affiliated with its rights holders or with the MAME project.
