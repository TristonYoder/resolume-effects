# Lyric Flip

A Resolume **blend mode** for lyric NDI feeds (ProPresenter, etc.). Your lyric graphic sends a
**box** plus a **lyric line**; Lyric Flip uses the box as a window onto whatever is behind it
(mirrored, darkened and blurred, like frosted glass) and drops the lyric line into the box.
Everything outside the box passes through untouched.

One layer replaces a Video Router + mask layer + lyric layer stack.

## What your source should look like

Any size of transparent frame (NDI with alpha) split exactly in half:

- the **top 50%** is the lyric, and
- the **bottom 50%** is the key: a solid shape (any color, opaque) where the window should be.

The top half is dropped by half the source height, so a lyric drawn at a given spot in the top half
lands on the same spot in the box.

```
 ┌──────────────────────────────┐
 │   Amazing grace how sweet    │  ← top half: lyric
 ├──────────── 50% ─────────────┤
 │ ┌──────────────────────────┐ │
 │ │                          │ │  ← bottom half: key, becomes the frosted window
 │ └──────────────────────────┘ │
 └──────────────────────────────┘
```

## Setup in Arena

1. Install with the Resolume Effects installer (or the portable zip) and restart Resolume.
2. Put your lyric NDI source on a layer at the **top of the composition, outside any group**.
   A blend mode only sees what's below it *inside its own group*, so inside a group it won't see
   your main content.
3. Set that layer's (or clip's) **Blend Mode** to **Lyric Flip**.
4. If the source is shorter than the layer (see **Source Height** below), set Source Height.

## Controls

| Control | Default | What it does |
|---|---|---|
| Source Height | 0 | Height (px) of the source as it sits in the layer's frame. 0 = the source fills the frame. Set it when a short strip is fitted into a taller layer, e.g. a 2592×246 source in a 2592×1536 layer → 246. The strip is assumed to be centred vertically. |
| Source Width | 0 | Width (px) of the source as it sits in the layer's frame, like Source Height. 0 = the frame's width. Set it when the source is narrower than the layer, e.g. a 2592-wide lyric at Original size in a 5664-wide layer → 2592, so the fit uses the lyric's real width. |
| Position Y | 0 | 0 = the key window (with the lyric in it) is centred on the frame. Moves the whole effect up (+) or down (−), in px of the layer's frame. Use this instead of moving the clip: the blend can't see the clip's Transform, so keep the clip centred. |
| Lyric Nudge | 0 | Extra px to move the lyric down (negative = up) on top of the automatic half-height drop. |
| Darken | 0.25 | How much darker the window is (0 = none, 1 = black). |
| Blur | 40 | Blur radius in pixels. 0 = sharp. |
| Flip Horizontal | on | Mirror left↔right. |
| Flip Vertical | off | Mirror top↔bottom. |
| Show Lyric | on | Draw the moved lyric line inside the box. |
| Use AO Slices | off | Draw into your Advanced Output slices instead of the single window. See below. |
| Merge Touching | on | Within a slot, treat slices that touch or overlap as one region, so a screen cut into several slices gets one lyric. |
| AO 1–8 Match | (empty) | Which Advanced Output slices this slot uses: exact slice names, comma-separated. Empty = slot off. See **Matching** below. |
| AO 1–8 Size % | 100 | Scales the window in this slot's regions, on top of AO Fit. Up to 400; anything bigger than the region is cut off at its edges. |
| AO 1–8 Pos Y % | 0 | Window position in this slot's regions: 0 = centred, 100 = against the top edge, −100 = against the bottom. |
| AO Fit | Pixel Perfect | How each window is scaled into its region. **Pixel Perfect**: 1:1, shrunk only if it doesn't fit (a side wall narrower than the lyric). **Max Width**: scaled up or down to fill the region's width (or its height, if that runs out first). |

The layer's opacity fades the whole effect.

### Advanced Output slices

Turn on **Use AO Slices** and Lyric Flip puts a lyric window in the Advanced Output slices you pick,
instead of the single window at Position Y. There are 8 **slots** (AO 1 … AO 8). Each slot picks slices
by name and has its own **Size %** and **Pos Y %**, so e.g. the IMAG walls and the center wall can be
sized and placed differently:

| Slot | Match | Size % | Pos Y % |
|---|---|---|---|
| AO 1 | `IMAG L Full` | 100 | −60 |
| AO 2 | `IMAG R Full` | 100 | −60 |
| AO 3 | `Center` | 80 | −80 |

In each region, the window:

- is scaled by **AO Fit** (keeping its shape) and centred left-to-right, then sized by Size % and moved up
  or down by Pos Y %;
- is cut off at the region's edges; and
- mirrors the background **within its region**, not across the whole composition.

With **Merge Touching** on, a slot's slices that touch become one region. For example, `IMAG Left 1`, `2`
and `3`, which together cover one side screen, get one lyric across all three instead of one squeezed into
each. Turn it off to give every slice its own lyric. Darken, Blur, Flip, Show Lyric and Lyric Nudge apply
to every slot. Later slots draw over earlier ones where they overlap.

#### Fit and Source Width

The fit needs to know how big the lyric really is. Lyric Flip sees the layer's frame (normally the whole
composition), not your source, so set **Source Height** and **Source Width** to the source's size in that
frame. On CG3 the 2592×246 lyric sits at Original size in a 5664-wide composition: Source Width 2592,
Source Height 246. Then, with **Pixel Perfect**, a lyric that is exactly the Center wall's width shows 1:1 on
the Center wall and is shrunk to fit only on the narrower IMAG walls. With Source Width left at 0, the fit
thinks the lyric is the whole composition wide and shrinks it everywhere.

#### Matching

A slot's Match is a comma-separated list of **exact slice names**, as they appear in Advanced Output (not
case-sensitive, quotes optional): `IMAG L Full`, or `IMAG Left 1, IMAG Left 2, IMAG Left 3`. `*` matches
every slice.

Names must match whole: `IMAG L` matches nothing, and `Center` matches the `Center` slice but not
`Broadcast Center`. Screen names aren't matched. This keeps a slot from picking up a second slice with a
similar name, which would draw a second, offset copy of the lyric.

Disabled slices are used too: Lyric Flip only uses where a slice sits in the composition, so a disabled
slice that covers a whole screen (e.g. `IMAG L Full`, kept for reference) is a handy target. A slice picked
by two slots gets a window from each.

#### How it finds the slices, and what that means

FFGL plugins can't ask Resolume for its slices (Resolume's own Slice Transform is built in, so it can), and
a plugin has to declare all its controls when it loads, which is why there is a fixed number of slots.
Lyric Flip reads the files Resolume writes instead:

- `Documents/Resolume Arena/Preferences/AdvancedOutput.xml` names the active preset, and
- `Documents/Resolume Arena/Presets/Advanced Output/<preset>.xml` holds its screens and slices.

(`Resolume Avenue` when running in Avenue.) So:

- **Changes show up once Resolume writes them to disk.** Lyric Flip checks the files about once a second
  and picks up changes without a restart, but slice edits that Resolume hasn't written to the preset file
  yet (e.g. while you are still editing in Advanced Output) won't move the lyric until it does. Saving the
  preset writes them.
- **Only the input side is used.** A slice's position in the composition (its input rectangle) decides
  where the window goes. Output mapping, warping, soft edges and the slice's own flip don't matter.
- **Rotated or non-rectangular slices** use their bounding box.
- **Only slices.** Polygons, masks and crops are ignored. A slice's enabled switch is ignored too.
- **Everything is in composition pixels.** The layer is assumed to fill the composition, which is the
  normal case for a top-of-composition layer.
- **If nothing appears**, check that the slot's Match is spelled exactly like the slice's name and that
  the Advanced Output preset has been saved. If the files can't be found or nothing
  matches, the layer passes the background through untouched.
- **8 slots, 64 regions.** At most 64 regions (after merging) are drawn across all slots; the rest are
  ignored.
- For testing, the environment variable `LYRICFLIP_AO_FILE` can point to a different preferences file
  (or to a preset file directly).

### Finding Source Height

Resolume hands the blend mode the layer's frame, not the raw source. If the layer and source have the
same aspect ratio, leave Source Height at 0. Otherwise use the source's height after Resolume fits it:
source height × (layer width ÷ source width) for a width fit, times the clip's Scale if you changed it.
