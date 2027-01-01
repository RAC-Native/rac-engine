# Make a RAC1 skin

You can play with your full painting and also contribute a colour recipe. Keep the original, painted PNG, mod and comparison pictures on your machine.

1. **Get the texture.** Run RAC1 setup with your own disc image. Start the skin maker from the engine folder with `python3 tools/skin/skin_tool.py` on Linux or `py -3 tools/skin/skin_tool.py` on Windows. Use Python 3.9 or newer with Tk 8.6 (often `python3-tk` on Linux, “tcl/tk and IDLE” in the Windows installer). Choose **Assets folder** and select the game's `assets` folder containing `generated/mrp/moby`. The tool finds the textures of the US and European discs, and your skin works on each of them (on the European 2.00 disc from the RAC1 build after 0.9.2).
2. **Pick a surface.** Select Ratchet (body, gear or belt) or Clank (back or playable). **Save original PNG** writes a new painting reference. Clank on Ratchet's back uses a different image from playable and Giant Clank. For both, save both originals and paint each in turn.
3. **Paint a copy.** Keep the layout and transparency. For a recipe, use the same dimensions or enlarge both sides by the same whole number, up to 8 times. Other sizes up to 2048 × 2048 work as local mods. Export an 8-bit RGB or RGBA PNG without interlacing. Choose **Open painting** for the matching surface. Switch parts to add more paintings. Check the selected parts below the pictures. Enter a skin name and author. For Clank, an optional colour such as `#36d5ff` sets the peak of his eye pulse.
4. **Play with every detail.** Choose **Save local mod** and select the game's `mods` folder beside `assets` (create it if needed). The tool makes a new folder named after your skin. Use a distinct name for each version. Enable it in **Options > Mods**, restart, then pick it in **Options > Skins** with the modern renderer.
5. **Compare the recipe.** A recipe applies one colour change to each area of the original. Wear marks, metal shine and fine lines can disappear. The number averages the difference across red, green and blue, from 0 (match) to 255. Black in **Difference** means a match. Brighter spots show larger changes, including opacity. The recipe keeps the original opacity. To split areas differently, choose **Custom mask** and supply an opaque grayscale PNG the size of your painting. Draw plain shapes on the layout with a hard brush, using up to 32 distinct grey values. Black leaves an area alone. Never trace shading.
6. **Contribute if you like.** Choose **Export recipe** and pick a separate empty folder outside the game. Review the new skin folder. Send only `skin.json` and the flat `.mask.png` files to the project maintainers, with your credit and permission to use them. Mention any custom shapes. Your full painting stays available as your local mod.

### Command line

From the engine folder, with the game's assets path substituted, run these as separate commands. On Windows replace `python3` with `py -3`.

```sh
python3 tools/skin/skin_tool.py --assets ../rac1-native-game/assets --character clank --part back --original-out back.png
python3 tools/skin/skin_tool.py --assets ../rac1-native-game/assets --character clank --part back --painted copper.png --name Copper --author Alex --preview pictures --mod ../rac1-native-game/mods/copper --recipe contributions/copper
```

Use new output folders. Repeat `--part playable --painted second.png` on the second command to include both. For custom masks give one `--mask` per painting in order, using `--mask -` for a built-in mask. Use `--help` for all options. The command line needs only Python.
