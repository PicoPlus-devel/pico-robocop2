# History of changes

## v0.1.1

- Fix: in v0.1 the game did not start. The board found the game's files but still showed "No complete ROM set found".

## v0.1

- First release: *RoboCop 2*, from MAME's ROM set, with music, sound effects and voices.
- Two players, each with a controller. The buttons are laid out by position: left shoots left, right shoots right, bottom and top jump.
- In the heaviest scenes every other picture is drawn, so the game and its sound keep their full speed.
- The DIP switches can be changed in the settings menu. Saving a change restarts the game.
- Boards without PSRAM run the game from flash when they have 16 MB of it, such as the RP2350-PiZero. The first time the game starts, its data is copied into the board's flash, with a progress screen, and the board restarts into the game. Later starts take a fraction of a second. See [Boards without PSRAM](https://github.com/PicoPlus-devel/pico-robocop2#boards-without-psram) in the readme.
- The game also runs from [pico-bootLoader](https://github.com/PicoPlus-devel/pico-bootLoader), including its attract mode.
