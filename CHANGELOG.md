# pico-robocop2

**v1.0** adds a graphical menu, with settings that open over the running game, three color themes and a splash screen with a tune.

An emulator of the arcade game RoboCop 2 (Data East, 1991), for RP2350 boards with HDMI output. Besides HDMI, LCD screens are supported, starting with the Fruit Jam Touch Deck.

# General Info

[Binaries for each configuration are at the end of this page](#downloads___).

[See the readme for the supported boards, the game data and the controls](https://github.com/PicoPlus-devel/pico-robocop2#readme)

> [!IMPORTANT]
> An **RP2350** board with HSTX video output **and 8 MB of PSRAM, or 16 MB of flash**, is required: the Adafruit Fruit Jam, a Pimoroni Pico Plus 2, the Murmulator M2, the Adafruit Feather RP2350 with HSTX port and PSRAM, the Olimex RP2040-PICO-PC with a Pico Plus 2, the Pico Computer 3 or the PCB for the Waveshare RP2350-PiZero. Without PSRAM, a board with 16 MB of flash, such as the RP2350-PiZero, runs the game from flash. The original RP2040 (Pico 1) and boards with less flash and no PSRAM, such as the Raspberry Pi Pico 2, are not supported.

# Changelog

## v1.0

<img src="https://github.com/PicoPlus-devel/pico-robocop2/raw/main/docs/screenshots/graphical-menu.png" alt="The splash screen, the settings over a running game, the game's DIP switches and a message about the game files">

- **Settings.** The settings open in a panel, and the game stays visible behind it. The DIP switches of the game have a group of their own. The controller test and USB drive mode have a new look as well, and *System info* shows the version, the board and the free space. Changes are saved when the settings are closed, and the menu asks first when a change restarts the game.
- **Select button.** When the game is not on the SD card, Select now opens the settings, where you find USB drive mode. During the game, Select+Start still opens them.
- **Themes.** Choose Dark, Light or NES grey with *Theme* in the settings menu.
- **Splash screen.** A new splash screen, with a game playing on the arcade cabinet, a short 8-bit tune and a small firework. *Startup tune* in the settings menu turns it off.
- **Button clicks.** With *Button clicks* in the settings menu, a short click is heard when a button is pressed in the settings. It is off by default.
- **Loading.** While the game is read from the SD card, its title and a progress bar are shown. The screens shown while the game is looked for or copied into flash have a new look.
- **SD card.** When the board was reset while it read the SD card, the card was sometimes not found until the next reset.

See [Graphical menu](https://github.com/PicoPlus-devel/pico-robocop2#graphical-menu).

## v0.2

- **Adafruit Fruit Jam Touch Deck.** The game now runs on an Adafruit Fruit Jam with the [Fruit Jam Touch Deck 2.8"](https://www.adafruit.com/product/6562) display instead of a monitor, with sound from the speaker or the headphone jack of the Fruit Jam. See [Fruit Jam Touch Deck](https://github.com/PicoPlus-devel/pico-robocop2#fruit-jam-touch-deck) in the readme.
- **USB controllers.** A USB controller that briefly stopped responding stayed unresponsive until it was plugged in again. It now recovers by itself.
- **Button layout.** A NES controller now shoots left with B and jumps with A. Controllers with four face buttons follow the new *Button Layout* setting, as in pico-infonesPlus. NES, the default, shoots left with the bottom button and jumps with the right one. SNES shoots left with Y, jumps with B and shoots right with A. Rapid fire now applies to shooting left instead of right and is called *Rapid Fire on B*.
- **Volume.** *Fruit Jam Volume Control* in the settings menu is now called *Volume* and also sets the level of the Feather RP2350 with the TLV320DAC3100 and the audio jack of the Olimex RP2040-PICO-PC. A short tune plays while it is selected, so you can hear the level.
- **Faster start.** The game starts much faster when its ROM files are unzipped, as updateAll installs them.

## previous changes

See [HISTORY.md](https://github.com/PicoPlus-devel/pico-robocop2/blob/main/HISTORY.md)

<a name="downloads___"></a>
## Downloads by configuration

The ROM set installer for Windows: [updateAll.exe](https://github.com/PicoPlus-devel/pico-robocop2/releases/latest/download/updateAll.exe)

Binaries for each configuration are listed below. Only RP2350-based boards with HSTX video output and PSRAM are supported.

Wiring and assembly are the same as for the NES emulator; see the [pico-infonesPlus documentation](https://github.com/PicoPlus-devel/pico-infonesPlus#setup) for the RP2350 boards listed below.

### Standalone boards

| Board | Binary |
|:--|:--|
| Adafruit Fruit Jam | [picoRoboCop2_AdafruitFruitJam_arm_piousb.uf2](https://github.com/PicoPlus-devel/pico-robocop2/releases/latest/download/picoRoboCop2_AdafruitFruitJam_arm_piousb.uf2) |
| Adafruit Fruit Jam with the Fruit Jam Touch Deck | [picoRoboCop2_AdafruitFruitJamTouchDeck_arm_piousb.uf2](https://github.com/PicoPlus-devel/pico-robocop2/releases/latest/download/picoRoboCop2_AdafruitFruitJamTouchDeck_arm_piousb.uf2) |
| Adafruit Feather RP2350 with TLV320DAC3100 | [picoRoboCop2_AdafruitFeatherRP2350_TLV320DAC3100_arm_piousb.uf2](https://github.com/PicoPlus-devel/pico-robocop2/releases/latest/download/picoRoboCop2_AdafruitFeatherRP2350_TLV320DAC3100_arm_piousb.uf2) |

### Breadboard

| Board | Binary |
|:--|:--|
| Pimoroni Pico Plus 2 (a Raspberry Pi Pico 2 has no PSRAM) | [picoRoboCop2_AdafruitDVISD_pico2_arm.uf2](https://github.com/PicoPlus-devel/pico-robocop2/releases/latest/download/picoRoboCop2_AdafruitDVISD_pico2_arm.uf2) |

### PicoNES PCB (PCB required)

| Board | Binary |
|:--|:--|
| Pimoroni Pico Plus 2 (a Raspberry Pi Pico 2 has no PSRAM) | [picoRoboCop2_AdafruitDVISD_pico2_arm.uf2](https://github.com/PicoPlus-devel/pico-robocop2/releases/latest/download/picoRoboCop2_AdafruitDVISD_pico2_arm.uf2) |

PCB: [pico_nesPCB_v2.6.zip](https://github.com/PicoPlus-devel/pico-infonesPlus/releases/latest/download/pico_nesPCB_v2.6.zip). [Readme](https://github.com/PicoPlus-devel/pico-infonesPlus#pcb-with-raspberry-pi-pico-or-pico-2-and-pimoroni-pico-plus-2)

3D-printed case: [thingiverse.com/thing:6689537](https://www.thingiverse.com/thing:6689537). When the board is fitted on male headers, use the latest top cover; the older covers assume a Pico soldered flat and leave no room for the USB cable.

### Murmulator M2

| Board | Binary |
|:--|:--|
| Murmulator M2 | [picoRoboCop2_MurmulatorM2_arm.uf2](https://github.com/PicoPlus-devel/pico-robocop2/releases/latest/download/picoRoboCop2_MurmulatorM2_arm.uf2) |

### Olimex RP2040-PICO-PC

| Board | Binary |
|:--|:--|
| Olimex RP2040-PICO-PC with a Pimoroni Pico Plus 2 | [picoRoboCop2_OlimexPicoPC_arm.uf2](https://github.com/PicoPlus-devel/pico-robocop2/releases/latest/download/picoRoboCop2_OlimexPicoPC_arm.uf2) |

### Pico Computer 3

For more info about the Pico Computer 3 see https://github.com/UKTailwind/Pico-Computer-3

| Board | Binary |
|:--|:--|
| Pico Computer 3 (PC3) | [picoRoboCop2_PicoComputer3_arm.uf2](https://github.com/PicoPlus-devel/pico-robocop2/releases/latest/download/picoRoboCop2_PicoComputer3_arm.uf2) |

### PCB Waveshare RP2350-PiZero

For more info about this PCB, designed by Liu Szuping, see [PCB with Waveshare RP2350-PiZero](https://github.com/PicoPlus-devel/pico-infonesPlus#pcb-with-waveshare-rp2350-pizero). The PCB design is not yet available.

| Board | Binary |
|:--|:--|
| Waveshare RP2350-PiZero (*) | [picoRoboCop2_WaveShareRP2350PiZeroLiuPCB_arm_piousb.uf2](https://github.com/PicoPlus-devel/pico-robocop2/releases/latest/download/picoRoboCop2_WaveShareRP2350PiZeroLiuPCB_arm_piousb.uf2) |

This binary is only for the RP2350-PiZero on this PCB.

(*) If you fitted this board with PSRAM and it has a non-Winbond flash chip, apply the [flash_config fix](https://github.com/PicoPlus-devel/pico-infonesPlus#psram-with-a-non-winbond-flash-chip) before flashing the emulator.
