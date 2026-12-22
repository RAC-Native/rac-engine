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

## Rendering the interface at display resolution

A game can reuse the same buffer for 3D and for a complete 2D screen
which is later copied onto the display. With native MRP 2D enabled,
`Hooks::starts_ui_pass` can identify the first primitive over a newly
uploaded full background. The default is false. Record the decision
when parsing the upload and carry it with the primitive so a queued
draw never reads a newer frame's menu state.

Only this intermediate uses the display scale on both axes. It retains
the existing vertical stretch compensation. The next 3D draw into that
buffer restores the configured 3D scale. When the dimensions change on
entry, a matching saved picture can still be restored from its GPU
snapshot after a single resize. Keep the override off for subimages,
world effects, partial updates, and interfaces already drawn directly
onto the display. Setting the game's `MRP_RT_SCALE` environment variable
selects the previous intermediate path for comparison.
