# Four Swords Adventures: Reunited

*The Legend of Zelda: Four Swords Adventures* on the GameCube is hard to play: you need four people, four Game Boy Advances and four link cables. It was hard enough to do 15-20 years ago. This gets it running on a Wii U with none of that.

**New in 1.2.0: Tetra's Trackers is in!** The third game mode only ever came out in Japan. Now you can start it from the game's own menu, and it's in English on the US and PAL versions. Those two also need an ISO of your own Japanese copy.

![Four players in Tetra's Trackers](docs/pictures/tetras-trackers.jpg)

The game is on the left of the TV, with each player's GBA screen next to it. When someone walks into a house or a cave, they show
up on their own little screen, like they did on a real GBA. If player 1 uses the GamePad, their GBA screen is on the GamePad. These screens will also adjust size as needed. If only 1 person is inside, their GBA screen grows in size!

You can use the GamePad, Wii Remotes (and Nunchuk), Classic and Pro Controllers, or GameCube controllers with a USB adapter, and mix them. Only the GBAs are emulated. The Wii Remotes and the GamePad also play the GBA sounds on their speakers (not perfect but at least adjustable on the Wii Remotes), and there's rumble (for the controllers that can).

3DS, N3DS and 2DS support has been added!

By pressing down on the right stick (gamepad), or - & + (wiimote), or z & start (gamecube), or start & select (3DS) you can open the menu for extra options.

<details>

<summary> Extra Menu </summary>

The game pauses while the menu is open, don't mind the fps drop.
  
![Menu Screen](docs/pictures/Menu.jpg)
  
</details>



<details>
<summary> Sharpness Comparison</summary>

| Before | After |
| ------------- | ------------- |
| ![Before Sharpness](docs/pictures/Original_Graphics.jpg) | ![After Sharpness](docs/pictures/Sharpened_graphics.jpg)  |

</details>

A Nintendo 3DS works as a controller too, with the Companion app. It shows the game on its upper screen and your own GBA on the lower one, like the GameCube and GBA did together. The [player's guide](docs/playing.md#playing-with-a-nintendo-3ds) says how.

You need:

- a Wii U with Aroma
- an ISO of your own US, PAL or Japanese copy of the game
- your own GBA bios
- if you like, an ISO of your own Japanese copy too: it has a third game, Tetra's Trackers, which you can then play in English on the US and PAL versions

None of those are included here, and you shouldn't ask for them.

To play, download `four-swords-setup.html` from the [latest release](../../releases/latest) and open it in a browser. The
[player's guide](docs/playing.md) has the setup steps.

This method has only been tested on my own Wii U, and with Firefox and Brave so please let me know if there is any trouble. This was also done with Linux Mint 27, but I doubt the OS would matter.

<details>
<summary> More Screenshots </summary>

![Four players in Shadow Battle](docs/pictures/shadow-battle.jpg)

![Waterfall](docs/pictures/Waterfall-stability.jpg)

![Grass on fire](docs/pictures/Fire-big.jpg)

![Reading a sign in a cave](docs/pictures/Cave.jpg)

![One player in a cave](docs/pictures/One-in-a-cave.jpg)

</details>


| Folder | What's in it |
| --- | --- |
| `app/` | The Wii U app: what stands in for the GameCube around the game |
| `gba/` | The GBA emulator, as one library |
| `handheld/` | The Companion app for the 3DS |
| `setup/` | Prepares the game's code for the app, and makes the setup page that players use |
| `docs/` | Guides |
| `private/` | Your own disc, its code, saves and test results. **Never share this folder** |

- [How it works](docs/how-it-works.md)
- [What changed in each version](CHANGELOG.md)


## Other versions

ArnoldDeRuiter is making a version for [PC, Switch and Switch 2](https://github.com/ArnoldDeRuiter/Four-Swords-Adventures-Reunited/tree/switch-android), with an Android phone as your GBA, and one for [LG TVs](https://github.com/ArnoldDeRuiter/Four-Swords-Adventures-Reunited/tree/webos). They're separate projects, so please ask about them there. You need your own copy of the game for those too.

## License

GNU General Public License, version 3 or later. See [LICENSE](LICENSE), and [credits](docs/credits.md) for whose work this uses.


- [Whose work it's based on, and licenses](docs/credits.md)
