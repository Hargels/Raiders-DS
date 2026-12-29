# Star Fox (0400E88025B1A000): the rewriter's patches of this game's own builds. dm/tools/patch_nso.py loads every profile's patches.py and applies those of a module's NSO build ID; CUTS as
# described there ("Registered patches")
#
# The engine's frame throttle (docs/reference/frame-rate.md "A frame throttle steered by the layer's flips"). Each frame it sleeps (main+0xba3b0f0: from the last frame's time, a period, the
# most lateness to carry over in x4) for the frame time it wants, 16.67 or 33.33 ms, plus the predictive delta of main+0xba3cfc0. Two things made its average longer than that on a phone:
#   the delta grows with every gap in the pipeline, the GPU's queue among them: 0.2 ms a frame at 8 ms of GPU work, 1 ms at 14, whatever flips the host reports. It only trades frame time for
#   latency, which the host's present pacing bounds already: 0 here;
#   a frame late by more than 1 ms (x4 = 1,000,000 ns) loses the rest for good: up to 8 ms are paid back by the frames after it.
# In both places that run it: the output stage and the simulation's own loop
_DELTA = 'frame throttle: no predictive delta (bl main+0xba3cfc0 → movi d0, #0)'
_PAY = 'frame throttle: up to 8 ms of a late frame paid back, not 1 (x4 = 8,000,000 ns)'
CUTS = {
  # v131072 main
  'a7730d0f74d168d90422354c8317f76f': [
    (0xb447230, '64d71794', '00e4002f', _DELTA + ', output stage'),
    (0xb44724c, '04488852', '04408252', _PAY + ', output stage: mov w4, #0x1200'),
    (0xb447258, 'e401a072', '440fa072', _PAY + ', output stage: movk w4, #0x7a, lsl #16'),
    (0xb5467cc, 'fdd91394', '00e4002f', _DELTA + ', simulation'),
    (0xb5467f0, '04488852', '04408252', _PAY + ', simulation: mov w4, #0x1200'),
    (0xb546800, 'e401a072', '440fa072', _PAY + ', simulation: movk w4, #0x7a, lsl #16'),
  ],
}

# How general each patch is and could be (dm/tools/docs_patches.py "Binding", listed in docs/agents/game-patches.md): what, its binding now, the loosest it could have (goal),
# purpose, why; blocked or kept: why the gap stays open (cannot close yet, or left open on purpose); checked: what was checked on game files (else a judgement)
BINDING = [
    {'what': 'frame throttle: no predictive delta', 'now': 'build', 'goal': 'game', 'purpose': 'frame rate',
     'why': "the engine's own latency control; a function-matched rule could carry it over the game's updates",
     'checked': 'read in the v131072 main; no other build is on hand'},
    {'what': 'frame throttle: up to 8 ms of a late frame paid back, not 1', 'now': 'build', 'goal': 'game', 'purpose': 'frame rate',
     'why': "the engine's own limiter; a function-matched rule could carry it over the game's updates",
     'checked': 'read in the v131072 main; no other build is on hand'},
]
