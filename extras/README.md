# Solopass Custom TTYDRecomp Setup

This fork (`Solopass/ttydrecomp`) is linked directly to [`gminustwo/ttydrecomp`](https://github.com/gminustwo/ttydrecomp):

- **`feat/pouch-stacking`**: Clean PR branch for [PR #19](https://github.com/gminustwo/ttydrecomp/pull/19) (both `pouch_20_start` and `item_stacking` off by default).
- **`main`**: Personal daily-driver branch with `pouch_20_start` and `item_stacking` enabled by default, plus [`extras/solopass-intro/`](solopass-intro/) assets and builder script.

## Included Customizations
1. **Built-in Inventory QoL** (`Settings > Gameplay`):
   - `20-slot pouch from start` (`pouch_20_start`)
   - `Stack consumable items (1 slot/type)` (`item_stacking`, 20 cap -> 99 with Strange Sack, per-save `pouch_stacks.bin`)
2. **Solopass Intro Mod** (`extras/solopass-intro/`):
   - Custom `1920x1080` logo texture (`tex_840x200_5703f8e71142efb3.png`) and `build_intro.py` to resize `IS_Logo.bfres.zst` to full-screen `1920x1080` and prepend the Solopass intro `.mp4` to `opening.webm` using your own local game files.
3. **Recommended Local Mods** (kept locally in `mods/`, not tracked in Git):
   - `00 Solopass Intro` (priority #1)
   - `FasterYoshi - Speed 2.0`
   - `Retextured Edition`, `TTYD Omega`, `GameCube Buttons`, `Valve Booting Intros`, etc.

## Syncing Future Upstream Updates
```bash
git fetch upstream
git rebase upstream/main   # or merge upstream/main
make -j16
```
