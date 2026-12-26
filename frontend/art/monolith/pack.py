# SPDX-License-Identifier: GPL-3.0-or-later
"""Pack the renders from slab.py for the frontend: three to a picture, the outline last.

  blender -b --factory-startup -P slab.py -- OUT bake
  python pack.py OUT
"""
import sys
from pathlib import Path

import numpy as np
from PIL import Image

LAYERS = ["key", "left", "right", "back", "core", "floor", "vein", "face"]
source, here = Path(sys.argv[1]), Path(__file__).parent
read = lambda k: np.asarray(Image.open(source / f"{k}.png").convert("RGBA")).astype(float) / 255
alpha = read("key")[..., 3]
# Light is kept as its square root, which the frontend undoes with one multiplication.
grey = [np.sqrt(np.clip(read(k)[..., :3] ** 2.2 @ [.2126, .7152, .0722], 0, 1)) for k in LAYERS]
grey[-1] = read("face")[..., 0]
grey += [alpha]
for i in range(3):
    layers = np.stack(grey[i * 3 : i * 3 + 3], -1)
    # Four bits of render noise in the shadows cost more space than they show.
    Image.fromarray((np.round(layers * 127) * 2).clip(0, 255).astype("uint8")).save(here / f"slab{i}.png", optimize=True)
