# Lyric Flip

A Resolume **blend mode** for lyric NDI feeds (ProPresenter, etc.). Your lyric graphic sends a
**box** plus a **lyric line**; Lyric Flip uses the box as a window onto whatever is behind it
(mirrored, darkened and blurred, like frosted glass) and drops the lyric line into the box.
Everything outside the box passes through untouched.

One layer replaces a Video Router + mask layer + lyric layer stack.

## What your NDI source should look like

A transparent frame (NDI with alpha) containing:

- a **lyric line** near the top, and
- a **solid box** (any color, opaque) lower down.

```
 ┌──────────────────────────────┐
 │   Amazing grace how sweet    │  ← lyric line (above Split)
 │ ─ ─ ─ ─ ─ Split ─ ─ ─ ─ ─ ─  │
 │ ┌──────────────────────────┐ │
 │ │                          │ │  ← box: becomes the frosted window
 │ └──────────────────────────┘ │
 └──────────────────────────────┘
```

## Setup in Arena

1. Install with the Resolume Effects installer (or the portable zip) and restart Resolume.
2. Put your lyric NDI source on a layer at the **top of the composition, outside any group**.
   A blend mode only sees what's below it *inside its own group*, so inside a group it won't see
   your main content.
3. Set that layer's (or clip's) **Blend Mode** to **Lyric Flip**.
4. Tune **Split** and **Lyric Offset** (below) for your graphic.

## Controls

| Control | Default | What it does |
|---|---|---|
| Split | 180 | Pixels from the top of the NDI frame where the box area starts. The lyric line must be above it, the box below. |
| Lyric Offset | 271 | How far down (px) the lyric line is moved. Set it to roughly *box center − lyric center*. |
| Darken | 0.25 | How much darker the window is (0 = none, 1 = black). |
| Blur | 40 | Blur radius in pixels. 0 = sharp. |
| Flip Horizontal | on | Mirror left↔right. |
| Flip Vertical | off | Mirror top↔bottom. |
| Show Lyric | on | Draw the moved lyric line inside the box. |

The layer's opacity fades the whole effect.

### Finding Split and Lyric Offset

Open your NDI source in Resolume's preview, or a screenshot of it at full resolution, and note
(in pixels from the top):

- where the lyric line's bottom edge is (**A**),
- where the box's top edge is (**B**). Set **Split** anywhere between A and B.
- **Lyric Offset** = (box top + box bottom) / 2 − (lyric top + lyric bottom) / 2.
