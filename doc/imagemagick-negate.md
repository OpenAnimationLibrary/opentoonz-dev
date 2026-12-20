# ImageMagick Negate in OT-Dev

Use a separate writable copy of the portable Windows build from PR #318. This experiment requires a trusted local installation of ImageMagick 7. The package does not include ImageMagick.

## Check the integration

Close OT-Dev. In PowerShell, from the folder containing OpenToonz.exe, supply your own absolute path to magick.exe.

```powershell
$magick = 'C:\Program Files\ImageMagick-7.x\magick.exe'
& $magick -version
.\external_fx_test.exe $magick
$LASTEXITCODE
```

A successful test returns 0. The test creates a temporary definition, connects an 8 × 8 source to the External Program FX factory and expects RGB (18, 52, 86) to become (237, 203, 169). It checks the FX again after saving and loading its data and cloning it. This test does not open a full scene.

## Enable the effect in this portable copy

```powershell
.\external_fx_test.exe $magick --install
```

This repeats the checks before registering the menu entry. It refuses to overwrite an existing definition or backup. It creates `plugins/externFxs/ImageMagickNegate.xml` and backs up `portablestuff/profiles/layouts/fxs/fxs.lst` with the suffix `.before-negate`. The effect uses the installed executable and the fixed argument template `$src -channel RGB -negate +channel PNG32:$out`. An external process starts for each tile. Use a small test scene.

1. Start the portable copy and create a small 8-bit scene with an opaque color card. Use RGB (18, 52, 86) and full opacity.
2. In the FX Schematic, insert the entry under **External** with ID `_ext_ImageMagickNegate` between the card and output. Confirm Preview shows the inverted color. Bypass the node and confirm the source returns.
3. Save, close and reopen the scene. Render a PNG with the Viewer render command and TComposer under identical color settings. Compare the opaque center pixel in each output.
4. With the application closed, temporarily move the definition outside the plug-in folder. Reopen and verify the effect is blocked. Restore the definition before further testing.

The draft uses exact executable-path matching on reload. A different path on a second machine may block an otherwise identical definition. This is a compatibility test, not a deployment recommendation.

## Remove the experiment

Close OT-Dev, remove only the generated ImageMagickNegate.xml and remove the new External section from fxs.lst. If no other menu edits were made, restore fxs.lst.before-negate instead. The portable test folder can also be discarded.
