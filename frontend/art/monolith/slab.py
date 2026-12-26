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
    return d * min(size)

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

def seam(y):
    """Where the fissure runs, as an offset from the middle."""
    pts = [(-1.75, .10), (-1.15, -.07), (-.80, .06), (-.42, -.10), (-.10, .05), (.22, -.05), (.52, .09), (.86, -.04), (1.20, .05), (1.85, .02)]
    y = np.asarray(y)
    return np.interp(y, *zip(*pts)) * .8 + .022 * np.sin(y * 17 + 1) + .012 * np.sin(y * 41)

slab = spire(0, -1.35, 1.72, .74, .24, 0, 0, 0)
slab += (ROUGH * .030 + noise(.03, 4) * .003) * np.clip(1.3 - np.maximum(0, -slab) * 8, .35, 1)
chips = noise(.22, 9)
slab = np.maximum(slab, -(np.abs(slab) - .055 - .02 * chips) * np.where((np.abs(X) > .54) & (chips > .42), 1, -9) - .02)  # knocked off its edges
wide = .018 + .028 * np.clip((.25 - Y) * .55, 0, 1) + .012 * noise(.10, 6)
slab = np.maximum(slab, -np.maximum(np.maximum(np.abs(X - seam(Y)) - wide * np.clip((1.42 - Y) * 3, 0, 1), -(Z - .02)), Y - 1.42))
stone = slab
for i, (cx, top, half, depth, tilt, z) in enumerate([(-.98, .55, .24, .20, .13, -.12), (1.00, .82, .26, .20, -.11, -.16), (-1.36, -.18, .18, .17, .24, .02), (1.40, -.02, .19, .16, -.22, -.02), (.90, -.62, .13, .12, -.20, .30), (-.92, -.74, .13, .12, .22, .30)]):
    s = spire(cx, -1.4, top, half, depth, tilt, z, i)
    stone = np.minimum(stone, s + ROUGH * .035)
r = np.random.default_rng(11)
for i in range(34):
    x = r.uniform(-1.6, 1.6); q = r.uniform(.06, .15)
    stone = np.minimum(stone, facets((x, -1.42 + q * .3 + r.uniform(0, .10), r.uniform(.10, .62)), 11, (q, q * .8, q), 100 + i) + ROUGH * .02)
stone = np.minimum(stone, np.maximum(Y + 1.42 + ROUGH * .05, np.sqrt((X / 1.7) ** 2 + ((Z - .05) / .72) ** 2) * .8 - .8))

g = openvdb.FloatGrid(1.); g.copyFromArray(np.clip(stone, -.05, .05), tolerance=0)
v, _, q = g.convertToPolygons(isovalue=0, adaptivity=0)
v = v * STEP + LO; v = np.stack([v[:, 0], -v[:, 2], v[:, 1]], 1)  # up is z in Blender

bpy.ops.wm.read_factory_settings(use_empty=True)
S = bpy.context.scene; put = bpy.context.collection.objects.link
m = bpy.data.meshes.new('stone'); m.from_pydata(v.tolist(), [], q[:, ::-1].tolist()); m.update()
m.polygons.foreach_set('use_smooth', np.ones(len(m.polygons), bool))
o = bpy.data.objects.new('stone', m); put(o)

# Runes are cut into the face from a drawing, so they can burn on their own layer.
N = 1024; rune = np.zeros((N, N), np.float32); r = np.random.default_rng(4)
def stroke(a, b, w=5.):
    yy, xx = np.mgrid[0:N, 0:N]; d = np.array(b, float) - a; L = d @ d + 1e-6
    t = np.clip(((xx - a[0]) * d[0] + (yy - a[1]) * d[1]) / L, 0, 1)
    k = np.hypot(xx - a[0] - t * d[0], yy - a[1] - t * d[1]); np.maximum(rune, np.clip(w - k, 0, 1), rune)
FORMS = [[(0, 0, 0, 4), (0, 4, 2, 3), (0, 2.6, 2, 1.6)], [(0, 0, 0, 4), (2, 0, 2, 4), (0, 2.8, 2, 1.4)], [(1, 0, 1, 4), (1, 4, 0, 2.8), (1, 4, 2, 2.8)], [(0, 0, 0, 4), (0, 4, 2, 2.9), (2, 2.9, 0, 1.9), (0, 1.9, 2, 0)],
         [(0, 0, 2, 4), (2, 0, 0, 4), (1, 0, 1, 4)], [(0, 4, 0, 1.6), (0, 1.6, 2, 2.6), (2, 2.6, 2, 0)], [(0, 0, 0, 4), (0, 4, 1, 2.8), (1, 2.8, 2, 4), (2, 4, 2, 0)], [(1, 0, 1, 4), (0, 1.4, 2, 2.6)], [(0, 0, 1, 2), (1, 2, 0, 4), (2, 0, 1, 2), (1, 2, 2, 4)], [(0, 0, 0, 4), (0, 3.2, 2, 2.2), (2, 2.2, 0, 1.2)]]
unit = N / 3.6; px = lambda x, y: (N / 2 + x * unit, N / 2 + y * unit)
for row, y in enumerate(np.arange(-1.02, 1.05, .215)):
    for side in (-1, 1):
        for col in range(2 if y > .78 else 3):
            x = side * (.215 + col * .145); u = .031
            for a in FORMS[r.integers(len(FORMS))]:
                stroke(px(x + (a[0] - 1) * u, y + (a[1] - 2) * u), px(x + (a[2] - 1) * u, y + (a[3] - 2) * u), 3.1)
img = bpy.data.images.new('rune', N, N, float_buffer=True); img.pixels.foreach_set(np.repeat(rune[..., None], 4, 2).ravel().astype(np.float32))

mat = bpy.data.materials.new('stone'); mat.use_nodes = True; o.data.materials.append(mat)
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
front = maths('MULTIPLY', maths('LESS_THAN', sep.outputs[1], -.19), maths('LESS_THAN', maths('ABSOLUTE', sep.outputs[0], 0), .63))
runes = maths('MULTIPLY', tex.outputs['Color'], front)
grime = node('ShaderNodeTexNoise', Scale=7., Detail=10.); l.new(tc.outputs['Object'], grime.inputs['Vector'])
geo = n.new('ShaderNodeNewGeometry')
edge = ramp(geo.outputs['Pointiness'], (.46, .25), (.505, .75), (.56, 2.4))
tone = maths('MULTIPLY', ramp(grime.outputs['Fac'], (.32, .035), (.55, .085), (.75, .20)), edge)
col = n.new('ShaderNodeCombineColor'); [l.new(maths('MULTIPLY', tone, maths('SUBTRACT', 1., maths('MULTIPLY', runes, .8))), col.inputs[i]) for i in range(3)]
l.new(col.outputs[0], p.inputs['Base Color']); l.new(ramp(grime.outputs['Fac'], (.35, .26), (.70, .55)), p.inputs['Roughness'])
bump = node('ShaderNodeBump', Strength=.55, Distance=.025); l.new(maths('ADD', maths('MULTIPLY', grime.outputs['Fac'], .55), maths('MULTIPLY', runes, -1.2)), bump.inputs['Height']); l.new(bump.outputs[0], p.inputs['Normal'])
burn = n.new('ShaderNodeValue'); burn.outputs[0].default_value = 0
l.new(maths('MULTIPLY', runes, burn.outputs[0]), p.inputs['Emission Strength']); p.inputs['Emission Color'].default_value = (1, 1, 1, 1)

S.render.engine = 'CYCLES'
pr = bpy.context.preferences.addons['cycles'].preferences; pr.compute_device_type = 'OPTIX'; pr.get_devices()
for d in pr.devices: d.use = d.type == 'OPTIX'
S.cycles.device = 'GPU'; S.cycles.use_denoising = True; S.cycles.samples = 256 if BAKE else 48; S.cycles.max_bounces = 4; S.cycles.sample_clamp_indirect = 4
S.render.resolution_x, S.render.resolution_y = 640, 660; S.render.film_transparent = True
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
line.from_pydata([(seam(y) + s * .06, -.045, y) for y in pts for s in (-1, 1)], [], [(2 * i, 2 * i + 1, 2 * i + 3, 2 * i + 2) for i in range(89)])
core = bpy.data.objects.new('core', line); put(core); cm = bpy.data.materials.new('core'); cm.use_nodes = True; b = cm.node_tree.nodes['Principled BSDF']
b.inputs['Base Color'].default_value = (0, 0, 0, 1); b.inputs['Emission Color'].default_value = (1, 1, 1, 1); b.inputs['Emission Strength'].default_value = 5; line.materials.append(cm); core.hide_render = True
lights = dict(key=[area('key', (-1.2, 3.6, 4.6), 1.6, 420)], left=[area('l', (-4.2, .6, .5), 1.3, 900)], right=[area('r', (4.2, .6, .5), 1.3, 900)],
              back=[area('b', (0, 4.0, -2.2), 2.2, 1100)], core=[core] + [bulb('c%d' % i, (seam(y), y, .46), .05, 3.2) for i, y in enumerate((-1.0, -.6, -.2, .2, .6, 1.0))],
              floor=[bulb('f%d' % i, (x, -1.10, .75), .15, 26) for i, x in enumerate((-1.0, 0., 1.0))], runes=[])
for name, group in lights.items():
    for others in lights.values():
        for x in others: x.hide_render = True
    for x in group: x.hide_render = False
    burn.outputs[0].default_value = 3 if name == 'runes' else 0
    S.render.filepath = os.path.join(OUT, name + '.png'); bpy.ops.render.render(write_still=True)
print('DONE')
