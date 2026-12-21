# Keeping a paused frame at render resolution

The GS core has two distinct uses for an image during pause. In both paths the guest still reads the original GS dimensions, format and bytes. A game can use either path without changing its save format or its settings.

## Capturing the output for a host menu

Call `Backend::vsync_capture` **instead of the regular vsync for one frame**, on the drawing thread. The frame must already exclude any guest UI that should be absent from the capture. The call publishes the picture normally and fills a caller-owned `gs::TexImage` with RGBA pixels. Its dimensions are the visible output in pixels. A shared MRP target may have additional rows past the bottom of the picture.

The device reads the visible rectangle at unit scale before publication, restores the sampling layout and waits for completion. An output larger than the GS readback buffer uses a temporary buffer. This is a synchronous operation intended for transitions. A disabled display, repeated MRP picture or failed allocation can leave the result empty. The caller can request a later frame. Backends without support publish the frame and return an empty result.

RAC2 passes the request number along with the first frame containing a full back buffer upload followed by the menu dimming strips. Earlier dimming passes may still show the gameplay HUD. Only that menu can accept the result. A successful capture ends the requests until the next opening.

## Restoring a saved GS target

MRP keeps a full-resolution copy when the game reads back a rendered target via `store`. A game using the scaled replica can opt in for a specific target with `Hooks::preserve_scaled_store`. The default is off. The device must support `copy_image` between matching positions. RAC2 opts in for the back buffer at GS block `0x1e80`.

The copy and corresponding GS bytes belong to the same render target. When the game uploads rows again, the renderer compares the affected GS pages with the saved bytes. A match restores those rows from the GPU copy. An edit takes the ordinary upload path. Replacing or dropping a target also retires its snapshot. The scaled replica only needs the rows in use. At scale 1 it needs no extra image.

## Regression checks

Use a scene with fine detail and compare the regions outside the menu to the frozen game after accounting for dimming. Test the MRP and the replica at a scale greater than one. Change menus, resume, move and pause again. Check that the second pause shows the new view. An HD capture must also match the unadorned output on the same frame. RAC2 provides these checks in `tools/test/check_hd_menus.py` and the input in `tools/test/pad_hd_opening.txt` and `tools/test/pad_hd_reopen.txt`.
