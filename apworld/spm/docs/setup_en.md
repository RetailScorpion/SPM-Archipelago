# Super Paper Mario: setup

## You need
- A Super Paper Mario (USA) revision 0 disc image (game ID R8PE01).
- Dolphin, Archipelago 0.6.7 or newer (tested on 0.6.7), and this APworld installed (double-click `spm.apworld`).

## Steps
1. In Dolphin, right-click Super Paper Mario > Properties > Filesystem > right-click the disc > **Extract Entire Disc**, into an empty folder.
2. In the Archipelago Launcher, open **Super Paper Mario Patcher** and pick that folder. It patches it in place (the original files are kept as `.orig`). Run it again after updating the APworld.
3. In Dolphin, File > Open > `sys/main.dol` in the patched folder (inside `DATA/` if there is one).
4. In the Launcher, open **Super Paper Mario Client** and connect to your room.
5. Start or load your file. A new file asks whether it's an Archipelago or a Vanilla file; a new Archipelago file waits until the client has connected once.

## Custom music (optional)
With **Music shuffle** on (in the game's Options menu), your own songs can play alongside the game's.
1. In the Launcher, open **Super Paper Mario Custom Music** and click **Add songs...** to pick MP3s (or M4A, WAV, FLAC...). It converts each one for the game, with loop points found from the music, and keeps them in the `Super Paper Mario Custom Songs` folder in your Archipelago folder. That takes about a minute per song.
2. With **Shuffle fanfares** on, your own jingles can play in place of the game's fanfares: click **Add fanfares...**. They play once, whole (pick short ones: the game waits for some fanfares to end), and are kept in the `Super Paper Mario Custom Fanfares` folder.
3. When it's done, let it re-patch your game. The songs and fanfares go in when the game is patched, so re-patch after adding or removing any (the Patcher adds them too).

## Known limits
- The logic is a work in progress (`logic: wip_logic`): most checks are close to fully mapped, but tattle checks are the most likely to need something it doesn't say. Use the Return Pipe to leave rooms you can't get out of.
- The Pit Keys, the Old Key, the Random House Key, the Helmet, ? blocks, shops and the Pit rewards are still vanilla.
- If you have no Pixls yet, Squirps briefly disappears during the short scene in sp1_02 (4-1), and the scene looks frozen for a long time. It isn't: wait and it carries on.
- Gecko cheat codes can't be used with the patched game.
