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
| Position Y | 0 | 0 = the key window (with the lyric in it) is centred on the frame. Moves the whole effect up (+) or down (−), in px of the layer's frame. Use this instead of moving the clip: the blend can't see the clip's Transform, so keep the clip centred. |
| Lyric Nudge | 0 | Extra px to move the lyric down (negative = up) on top of the automatic half-height drop. |
| Darken | 0.25 | How much darker the window is (0 = none, 1 = black). |
| Blur | 40 | Blur radius in pixels. 0 = sharp. |
| Flip Horizontal | on | Mirror left↔right. |
| Flip Vertical | off | Mirror top↔bottom. |
| Show Lyric | on | Draw the moved lyric line inside the box. |

The layer's opacity fades the whole effect.

### Finding Source Height

Resolume hands the blend mode the layer's frame, not the raw source. If the layer and source have the
same aspect ratio, leave Source Height at 0. Otherwise use the source's height after Resolume fits it:
source height × (layer width ÷ source width) for a width fit, times the clip's Scale if you changed it.
