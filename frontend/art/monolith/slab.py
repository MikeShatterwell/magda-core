# SPDX-License-Identifier: GPL-3.0-or-later
# Sculpts the Monolith instrument's stone as a distance field and renders one picture per light.
#   blender -b --factory-startup -P slab.py -- OUT_FOLDER [test|bake]
import bpy, math, mathutils, os, sys
import numpy as np
import openvdb

args = sys.argv[sys.argv.index('--') + 1:]
OUT, BAKE = os.path.abspath(args[0]), len(args) > 1 and args[1] == 'bake'
os.makedirs(OUT, exist_ok=True)
STEP = .009 if BAKE else .014
LO, HI = np.array([-1.75, -1.75, -.75]), np.array([1.75, 1.85, .95])
xs, ys, zs = (np.arange(LO[i], HI[i], STEP, dtype=np.float32) for i in range(3))
X, Y, Z = np.meshgrid(xs, ys, zs, indexing='ij')

def noise(scale, seed):
    def axis(v):
        t = (v - v[0]) / scale; i = t.astype(int); f = t - i
        return i, (f * f * (3 - 2 * f)).astype(np.float32)
    (ix, fx), (iy, fy), (iz, fz) = axis(xs), axis(ys), axis(zs)
    n = np.random.default_rng(seed).uniform(-1, 1, (ix[-1] + 2, iy[-1] + 2, iz[-1] + 2)).astype(np.float32)
    a = n[ix] * (1 - fx)[:, None, None] + n[ix + 1] * fx[:, None, None]
    a = a[:, iy] * (1 - fy)[None, :, None] + a[:, iy + 1] * fy[None, :, None]
    return a[:, :, iz] * (1 - fz) + a[:, :, iz + 1] * fz

ROUGH = noise(.30, 1) * .5 + noise(.13, 2) * .3 + noise(.06, 3) * .2
def facets(at, count, size, seed):
    """A convex stone: the inside of many random planes."""
    r = np.random.default_rng(seed); d = np.full(X.shape, -9., np.float32)
    for _ in range(count):
        v = r.normal(size=3); v /= np.linalg.norm(v)
        d = np.maximum(d, (X - at[0]) * v[0] / size[0] + (Y - at[1]) * v[1] / size[1] + (Z - at[2]) * v[2] / size[2] - r.uniform(.75, 1.))
    # Too few planes can leave a stone open on one side.
    far = np.sqrt(sum(((g - c) / k) ** 2 for g, c, k in zip((X, Y, Z), at, size)))
    return np.maximum(d, far - 1.5) * min(size)

def spire(cx, foot, top, half, depth, tilt, z, seed, crown=.42):
    """A tapered slab with a broken point."""
    s, k = math.sin(tilt), math.cos(tilt)
    x, y = (X - cx) * k + (Y - foot) * s, -(X - cx) * s + (Y - foot) * k
    t = np.clip(y / (top - foot), 0, 1)
    w = half * (1 - .20 * t)
    d = np.maximum(np.abs(x) - w, np.abs(Z - z) - depth * (1 - .15 * t))
    d = np.maximum(d, (np.abs(x) + np.abs(Z - z)) * .7071 - (w + depth) * .7071 * .93)
    d = np.maximum(d, (y - (top - foot) + np.abs(x - half * .12) * crown / half * .9) * .74)
    return np.maximum(d, foot - .3 - Y)

def carve(d, at, count, size, seed):
    """Knock a faceted flake out of `d`, working only where it reaches."""
    reach = max(size) * 1.6
    part = tuple(slice(*np.searchsorted(v, (c - reach, c + reach))) for v, c in zip((xs, ys, zs), at))
    r = np.random.default_rng(seed); q = np.full(d[part].shape, -9., np.float32)
    for _ in range(count):
        v = r.normal(size=3); v /= np.linalg.norm(v)
        q = np.maximum(q, sum((g[part] - c) * k / s for g, c, k, s in zip((X, Y, Z), at, v, size)) - r.uniform(.7, 1.))
    d[part] = np.maximum(d[part], -q * min(size))

def seam(y):
    """Where the fissure runs, as an offset from the middle."""
    pts = [(-1.75, .10), (-1.15, -.07), (-.80, .06), (-.42, -.10), (-.10, .05), (.22, -.05), (.52, .09), (.86, -.04), (1.20, .05), (1.85, .02)]
    y = np.asarray(y)
    return np.interp(y, *zip(*pts)) * .8 + .022 * np.sin(y * 17 + 1) + .012 * np.sin(y * 41)

HALF, DEPTH, FOOT, TOP = .86, .25, -1.40, 1.74
slab = spire(0, FOOT, TOP, HALF, DEPTH, 0, 0, 0, crown=.50)
# The face stays flat for the runes. The rest is weathered.
flat = np.clip((np.abs(X) - .60) * 6, 0, 1) + np.clip((Y - 1.10) * 5, 0, 1) + np.clip((-1.15 - Y) * 6, 0, 1) + (Z < DEPTH * .6)
slab += ROUGH * .016 * np.clip(flat, .12, 1) + noise(.03, 4) * .0016
r = np.random.default_rng(21)
for i in range(64):  # flakes gone from its edges, more of them low down
    y = FOOT + (TOP - FOOT) * r.uniform(0, 1) ** 1.25; side = r.choice((-1, 1)); q = r.uniform(.035, .12)
    edge = min(HALF * (1 - .20 * (y - FOOT) / (TOP - FOOT)), (TOP - y) / .52 + HALF * .12)
    carve(slab, (side * (edge + q * .25), y, r.uniform(.05, .27)), 12, (q * .8, q * r.uniform(1, 2.2), q), 300 + i)
for i in range(26):  # its broken crown
    x = r.uniform(-.68, .68); q = r.uniform(.07, .17)
    carve(slab, (x, TOP - abs(x - HALF * .12) * .56 + q * .30, r.uniform(-.05, .27)), 10, (q * 1.3, q * .8, q), 400 + i)
wide = .012 + .030 * np.clip((.45 - Y) * .5, 0, 1) + .010 * noise(.10, 6)
slab = np.maximum(slab, -np.maximum(np.maximum(np.abs(X - seam(Y)) - wide * np.clip((1.52 - Y) * 3, 0, 1), -(Z - .02)), Y - 1.52))
rest = np.full(X.shape, 9., np.float32)
# Its companions stand behind and beside, so nothing crosses the face.
for i, (cx, top, half, depth, tilt, z) in enumerate([(-1.18, .66, .20, .17, .10, -.34), (1.16, .92, .22, .18, -.08, -.38), (-1.47, .02, .15, .14, .20, -.10), (1.49, .10, .15, .14, -.20, -.12), (-1.12, -.62, .13, .12, .26, .10), (1.17, -.52, .13, .12, -.24, .06)]):
    s = spire(cx, -1.45, top, half, depth, tilt, z, i, crown=.7) + ROUGH * .030
    for k in range(9):
        y = r.uniform(-1.2, top); q = r.uniform(.03, .09); a = r.choice((-1, 1))
        carve(s, (cx + a * half - tilt * (y + 1.4), y, z + r.uniform(0, .16)), 11, (q, q * 1.6, q), 500 + i * 20 + k)
    rest = np.minimum(rest, s)
for i in range(46):  # rubble, kept under the lowest runes
    x = r.uniform(-1.62, 1.62); q = r.uniform(.045, .125) * (.75 if abs(x) < .75 else 1.15)
    rest = np.minimum(rest, facets((x, -1.47 + q * .3 + r.uniform(0, .05), r.uniform(.24, .66)), 11, (q * 1.2, q * .8, q), 100 + i) + ROUGH * .012)
rest = np.minimum(rest, np.maximum(Y + 1.47 + ROUGH * .05, np.sqrt((X / 1.7) ** 2 + ((Z - .05) / .74) ** 2) * .8 - .8))

bpy.ops.wm.read_factory_settings(use_empty=True)
S = bpy.context.scene; put = bpy.context.collection.objects.link
def solid(name, d):
    g = openvdb.FloatGrid(1.); g.copyFromArray(np.clip(d, -.05, .05), tolerance=0)
    v, _, q = g.convertToPolygons(isovalue=0, adaptivity=0)
    v = v * STEP + LO; v = np.stack([v[:, 0], -v[:, 2], v[:, 1]], 1)  # up is z in Blender
    m = bpy.data.meshes.new(name); m.from_pydata(v.tolist(), [], q[:, ::-1].tolist()); m.update()
    m.polygons.foreach_set('use_smooth', np.ones(len(m.polygons), bool))
    o = bpy.data.objects.new(name, m); put(o); return o
slab, rest = solid('slab', slab), solid('rest', rest)

# Hairline cracks that branch off the fissure, clear of the runes, which the frontend cuts itself.
N = 1024; rune = np.zeros((N, N), np.float32); r = np.random.default_rng(8)
def stroke(a, b, w=5.):
    lo = np.maximum(np.minimum(a, b).astype(int) - 9, 0); hi = np.minimum(np.maximum(a, b).astype(int) + 9, N)
    yy, xx = np.mgrid[lo[1]:hi[1], lo[0]:hi[0]]; d = np.array(b, float) - a; L = d @ d + 1e-6
    t = np.clip(((xx - a[0]) * d[0] + (yy - a[1]) * d[1]) / L, 0, 1)
    k = np.hypot(xx - a[0] - t * d[0], yy - a[1] - t * d[1]); part = rune[lo[1]:hi[1], lo[0]:hi[0]]; np.maximum(part, np.clip(w - k, 0, 1), part)
unit = N / 3.6; px = lambda x, y: (N / 2 + x * unit, N / 2 + y * unit)
def crack(x, y, angle, length, w):
    while length > 0 and w > .35:
        s = r.uniform(.03, .07); a = angle + r.normal() * .55
        nx, ny = x + math.sin(a) * s, y + math.cos(a) * s
        stroke(np.array(px(x, y)), np.array(px(nx, ny)), w)
        if r.uniform() < .22: crack(nx, ny, a + r.choice((-1, 1)) * .8, length * .5, w * .7)
        x, y, length, w = nx, ny, length - s, w * .93
for y, side, length in [(1.30, 1, .34), (1.22, -1, .30), (1.42, -1, .2), (-1.10, 1, .55), (-1.13, -1, .60), (-1.22, 1, .4), (-1.25, -1, .35)]:
    crack(float(seam(y)), y, side * (1.9 if y < 0 else 1.0), length, 2.6)
img = bpy.data.images.new('rune', N, N, float_buffer=True); img.pixels.foreach_set(np.repeat(rune[..., None], 4, 2).ravel().astype(np.float32))

mat = bpy.data.materials.new('stone'); mat.use_nodes = True; slab.data.materials.append(mat); rest.data.materials.append(mat)
n, l = mat.node_tree.nodes, mat.node_tree.links; p = n['Principled BSDF']
def node(t, **k):
    q = n.new(t)
    for a, b in k.items(): (setattr(q.inputs[a], 'default_value', b) if a in q.inputs else setattr(q, a, b))
    return q
def maths(op, a, b):
    q = n.new('ShaderNodeMath'); q.operation = op
    for i, x in enumerate((a, b)): (setattr(q.inputs[i], 'default_value', x) if isinstance(x, (int, float)) else l.new(x, q.inputs[i]))
    return q.outputs[0]
def ramp(src, *stops):
    c = n.new('ShaderNodeValToRGB'); e = c.color_ramp.elements
    while len(e) < len(stops): e.new(.5)
    for s, (at, k) in zip(e, stops): s.position = at; s.color = (k, k, k, 1)
    l.new(src, c.inputs[0]); return c.outputs[0]
tc = n.new('ShaderNodeTexCoord'); sep = n.new('ShaderNodeSeparateXYZ'); l.new(tc.outputs['Object'], sep.inputs[0])
uv = n.new('ShaderNodeCombineXYZ'); l.new(maths('ADD', maths('DIVIDE', sep.outputs[0], 3.6), .5), uv.inputs[0]); l.new(maths('ADD', maths('DIVIDE', sep.outputs[2], 3.6), .5), uv.inputs[1])
tex = n.new('ShaderNodeTexImage'); tex.image = img; tex.extension = 'CLIP'; l.new(uv.outputs[0], tex.inputs[0])
front = maths('MULTIPLY', maths('LESS_THAN', sep.outputs[1], -.17), maths('LESS_THAN', maths('ABSOLUTE', sep.outputs[0], 0), .75))
runes = maths('MULTIPLY', tex.outputs['Color'], front)
grime = node('ShaderNodeTexNoise', Scale=7., Detail=10.); l.new(tc.outputs['Object'], grime.inputs['Vector'])
geo = n.new('ShaderNodeNewGeometry')
edge = ramp(geo.outputs['Pointiness'], (.46, .25), (.505, .75), (.56, 2.4))
tone = maths('MULTIPLY', ramp(grime.outputs['Fac'], (.32, .035), (.55, .085), (.75, .20)), edge)
col = n.new('ShaderNodeCombineColor'); [l.new(maths('MULTIPLY', tone, maths('SUBTRACT', 1., maths('MULTIPLY', runes, .8))), col.inputs[i]) for i in range(3)]
l.new(col.outputs[0], p.inputs['Base Color']); l.new(ramp(grime.outputs['Fac'], (.35, .26), (.70, .55)), p.inputs['Roughness'])
chip = node('ShaderNodeTexVoronoi', Scale=9.); chip.distance = 'CHEBYCHEV'; l.new(tc.outputs['Object'], chip.inputs['Vector'])
grit = node('ShaderNodeTexNoise', Scale=46., Detail=6.); l.new(tc.outputs['Object'], grit.inputs['Vector'])
bump = node('ShaderNodeBump', Strength=.55, Distance=.025); l.new(maths('ADD', maths('ADD', maths('MULTIPLY', grime.outputs['Fac'], .25), maths('ADD', maths('MULTIPLY', chip.outputs['Distance'], .42), maths('MULTIPLY', grit.outputs['Fac'], .30))), maths('MULTIPLY', runes, -1.2)), bump.inputs['Height']); l.new(bump.outputs[0], p.inputs['Normal'])
burn = n.new('ShaderNodeValue'); burn.outputs[0].default_value = 0
l.new(maths('MULTIPLY', runes, burn.outputs[0]), p.inputs['Emission Strength']); p.inputs['Emission Color'].default_value = (1, 1, 1, 1)

S.render.engine = 'CYCLES'
pr = bpy.context.preferences.addons['cycles'].preferences; pr.compute_device_type = 'OPTIX'; pr.get_devices()
for d in pr.devices: d.use = d.type == 'OPTIX'
S.cycles.device = 'GPU'; S.cycles.use_denoising = True; S.cycles.samples = 256 if BAKE else 48; S.cycles.max_bounces = 4; S.cycles.sample_clamp_indirect = 4
S.render.resolution_x, S.render.resolution_y = 896, 924; S.render.film_transparent = True
S.render.image_settings.file_format = 'PNG'; S.render.image_settings.color_mode = 'RGBA'; S.view_settings.view_transform = 'Standard'
cam = bpy.data.cameras.new('c'); co = bpy.data.objects.new('c', cam); put(co); S.camera = co
cam.sensor_width = 36; cam.lens = 36 * 9 / 3.45; co.location = (0, -9, -.35); co.rotation_euler = (math.pi / 2 + .055, 0, 0)
world = bpy.data.worlds.new('w'); S.world = world; world.use_nodes = True; world.node_tree.nodes['Background'].inputs[1].default_value = 0

def aim(d, at, look=(0, 0, 0)):
    q = bpy.data.objects.new(d.name, d); put(q); q.location = (at[0], -at[2], at[1])
    q.rotation_euler = (mathutils.Vector((look[0], -look[2], look[1])) - q.location).to_track_quat('-Z', 'Y').to_euler(); q.visible_camera = False; q.hide_render = True; return q
def area(name, at, size, power): d = bpy.data.lights.new(name, 'AREA'); d.shape = 'DISK'; d.size = size; d.energy = power; return aim(d, at)
def bulb(name, at, size, power): d = bpy.data.lights.new(name, 'POINT'); d.shadow_soft_size = size; d.energy = power; return aim(d, at)
line = bpy.data.meshes.new('core'); pts = np.linspace(-1.36, 1.36, 90)
line.from_pydata([(seam(y) + s * .10, -.045, y) for y in pts for s in (-1, 1)], [], [(2 * i, 2 * i + 1, 2 * i + 3, 2 * i + 2) for i in range(89)])
core = bpy.data.objects.new('core', line); put(core); cm = bpy.data.materials.new('core'); cm.use_nodes = True; b = cm.node_tree.nodes['Principled BSDF']
b.inputs['Base Color'].default_value = (0, 0, 0, 1); b.inputs['Emission Color'].default_value = (1, 1, 1, 1); b.inputs['Emission Strength'].default_value = 5; line.materials.append(cm); core.hide_render = True
lights = dict(key=[area('key', (-1.2, 3.6, 4.6), 1.6, 420)], left=[area('l', (-4.2, .6, .5), 1.3, 900)], right=[area('r', (4.2, .6, .5), 1.3, 900)],
              back=[area('b', (0, 4.0, -2.2), 2.2, 1100)], core=[core] + [bulb('c%d' % i, (seam(y), y, .46), .05, 3.2) for i, y in enumerate((-1.0, -.6, -.2, .2, .6, 1.0))],
              floor=[bulb('f%d' % i, (x, -1.10, .75), .15, 26) for i, x in enumerate((-1.0, 0., 1.0))], vein=[core], face=[])
def plain(o, front):
    """White on the flat of the slab and black elsewhere, to say where runes can be cut."""
    m = bpy.data.materials.new('plain'); m.use_nodes = True; n, l = m.node_tree.nodes, m.node_tree.links; b = n['Principled BSDF']
    b.inputs['Base Color'].default_value = (0, 0, 0, 1); b.inputs['Specular IOR Level'].default_value = 0; b.inputs['Emission Color'].default_value = (1, 1, 1, 1); b.inputs['Emission Strength'].default_value = 0
    if front:
        c = n.new('ShaderNodeTexCoord'); s = n.new('ShaderNodeSeparateXYZ'); l.new(c.outputs['Object'], s.inputs[0])
        k = n.new('ShaderNodeMath'); k.operation = 'LESS_THAN'; k.inputs[1].default_value = -.215; l.new(s.outputs[1], k.inputs[0]); l.new(k.outputs[0], b.inputs['Emission Strength'])
    o.data.materials.clear(); o.data.materials.append(m)
for name, group in lights.items():
    for others in lights.values():
        for x in others: x.hide_render = True
    for x in group: x.hide_render = False
    burn.outputs[0].default_value = 3 if name in ('core', 'vein') else 0
    if name == 'face':
        plain(slab, True); plain(rest, False); S.cycles.samples = 32
    S.render.filepath = os.path.join(OUT, name + '.png'); bpy.ops.render.render(write_still=True)
print('DONE')
