# CHPLAYER - iconos 2D originales, dibujados con geometria propia en Blender.
# SPDX-License-Identifier: GPL-3.0-or-later
# Uso: blender --background --factory-startup --python iconos_2d.py
# Cada icono se define en una cuadricula de 24x24 (y hacia abajo).
import bpy, math, os
import numpy as np
from mathutils import Vector
from mathutils.geometry import tessellate_polygon

OUT = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "2d")
SIZES = [20, 24, 30, 32, 40, 48, 96]
CELL, COLS = 480, 6                       # 480 es multiplo exacto de todos los tamanos
W, A, CUT = "blanco", "ambar", "recorte"
SRGB = {W: (240, 241, 245), A: (240, 168, 48)}

bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene

def material(name):
    m = bpy.data.materials.new(name); m.use_nodes = True
    n = m.node_tree; n.nodes.clear()
    o = n.nodes.new("ShaderNodeOutputMaterial")
    if name == CUT:
        s = n.nodes.new("ShaderNodeHoldout")
    else:
        s = n.nodes.new("ShaderNodeEmission")
        lin = [(c/255/12.92 if c/255 <= .04045 else ((c/255+.055)/1.055)**2.4) for c in SRGB[name]]
        s.inputs[0].default_value = (*lin, 1)
    n.links.new(s.outputs[0], o.inputs[0])
    return m
MAT = {k: material(k) for k in (W, A, CUT)}

ox = oy = 0; level = 0
def fill(pts, col=W):
    global level
    level += 1
    v = [Vector((ox+x, oy-y, level*.01)) for x, y in pts]
    me = bpy.data.meshes.new("f")
    me.from_pydata(v, [], tessellate_polygon([v]))
    me.materials.append(MAT[col])
    scene.collection.objects.link(bpy.data.objects.new("f", me))

def arc(cx, cy, r, a0, a1, ry=None, n=64):   # grados; 0 = derecha, 90 = abajo
    ry = ry or r
    return [(cx+r*math.cos(math.radians(a0+(a1-a0)*i/n)), cy+ry*math.sin(math.radians(a0+(a1-a0)*i/n))) for i in range(n+1)]
def dot(x, y, r, col=W): fill(arc(x, y, r, 0, 360)[:-1], col)
def line(pts, col=W, w=2, closed=False):
    if closed: pts = pts + pts[:1]
    for (x0, y0), (x1, y1) in zip(pts, pts[1:]):
        L = math.hypot(x1-x0, y1-y0)
        if L < 1e-6: continue
        nx, ny = -(y1-y0)/L*w/2, (x1-x0)/L*w/2
        fill([(x0+nx, y0+ny), (x1+nx, y1+ny), (x1-nx, y1-ny), (x0-nx, y0-ny)], col)
    for p in pts: dot(*p, w/2, col)
def rounded(pts, r):
    out = []
    for i, p in enumerate(pts):
        p = Vector(p); a = Vector(pts[i-1])-p; b = Vector(pts[(i+1) % len(pts)])-p
        half = a.angle(b)/2; d = min(r/math.tan(half), a.length/2, b.length/2)
        s, e = p+a.normalized()*d, p+b.normalized()*d
        for k in range(13):
            t = k/12; q = s*(1-t)**2 + p*2*t*(1-t) + e*t*t; out.append((q.x, q.y))
    return out
def rect(x0, y0, x1, y1, r=2): return rounded([(x0, y0), (x1, y0), (x1, y1), (x0, y1)], r)
def flip(pts): return [(24-x, y) for x, y in pts]

def ten():
    line([(8.5, 11.2), (9.9, 10.2), (9.9, 16)], A, 1.6)
    line(arc(14, 13.1, 1.75, 0, 360, 2.9)[:-1], A, 1.6, True)
def turn(f):
    line(f(arc(12, 13, 8.5, -90, 205)))
    fill(f(rounded([(7.2, 4.5), (12.6, .8), (12.6, 8.2)], .6)))
def speaker():
    fill(rounded([(2.5, 9), (6.5, 9), (12, 4), (12, 20), (6.5, 15), (2.5, 15)], 1))
def folder():
    line(rounded([(3, 5), (9.5, 5), (12, 7.5), (21, 7.5), (21, 19.5), (3, 19.5)], 1.6), closed=True)
def caption():
    line(rect(2.5, 5, 21.5, 19.5, 2.5), closed=True)
    line([(6.5, 12), (10, 12)], A); line([(13.5, 12), (17.5, 12)], A)
    line([(6.5, 15.7), (13, 15.7)], A); line([(16.5, 15.7), (17.5, 15.7)], A)
def corners(inward):
    for sx, sy, c in ((0, 0, W), (1, 0, A), (1, 1, W), (0, 1, A)):
        p = [(9, 4), (9, 9), (4, 9)] if inward else [(9, 4), (4, 4), (4, 9)]
        line([((24-x if sx else x), (24-y if sy else y)) for x, y in p], c)

def play(): fill(rounded([(6.5, 3), (21, 12), (6.5, 21)], 1.8), A)
def pause(): fill(rect(5.5, 4, 10, 20, 1.3), A); fill(rect(14, 4, 18.5, 20, 1.3), A)
def back10(): turn(lambda p: p); ten()
def forward10(): turn(flip); ten()
def previous(): fill(flip(rounded([(4.5, 4), (17, 12), (4.5, 20)], 1.5))); line([(5, 5), (5, 19)], A, 2.4)
def next_(): fill(rounded([(4.5, 4), (17, 12), (4.5, 20)], 1.5)); line([(19, 5), (19, 19)], A, 2.4)
def volume(): speaker(); line(arc(12, 12, 4, -48, 48), A); line(arc(12, 12, 8.3, -52, 52), A)
def volume_low(): speaker(); line(arc(12, 12, 4, -48, 48), A)
def mute(): speaker(); line([(15.8, 9), (21.8, 15)], A); line([(21.8, 9), (15.8, 15)], A)
def audio():
    for x, h, c in ((3.5, 2, W), (7.75, 5.5, W), (12, 8.5, A), (16.25, 4, W), (20.5, 1.5, W)):
        line([(x, 12-h), (x, 12+h)], c, 2.2)
def subtitles(): caption()
def subtitles_off(): caption(); line([(3, 2.5), (21, 22)], CUT, 5); line([(3, 2.5), (21, 22)])
def info(): line(arc(12, 12, 9.2, 0, 360)[:-1], closed=True); dot(12, 7.7, 1.35, A); line([(12, 11.5), (12, 16.5)], A, 2.2)
def open_():
    line(rounded([(5, 2.5), (14, 2.5), (19.5, 8), (19.5, 21.5), (5, 21.5)], 1.6), closed=True)
    fill(rounded([(9.3, 9.2), (16.2, 13.4), (9.3, 17.6)], .9), A)
def fullscreen(): corners(False)
def fullscreen_exit(): corners(True)
def library():
    line(rect(3, 4, 7, 20, .8), closed=True); line(rect(10, 4, 14, 20, .8), closed=True)
    line([(17, 5), (21, 19.5)], A, 2.6)
def movies():
    line(rect(3, 10, 21, 20.5, 1.6), closed=True)
    line([(3.2, 7.6), (20.3, 3.2)], W, 3.6)
    for x in (7, 12, 17):
        y = 7.6-(x-3.2)*4.4/17.1; line([(x-.7, y+1), (x+.7, y-1)], A, 1.5)
    fill(rounded([(10, 12.3), (15.2, 15.25), (10, 18.2)], .7), A)
def series():
    line([(8, 2.5), (12, 6.5), (16, 2.5)], A)
    line(rect(2.5, 7, 21.5, 18.5, 2.4), closed=True); line([(8, 21.7), (16, 21.7)])
def folder_(): folder(); line([(3.6, 5), (9, 5)], A)
def folder_add(): folder(); line([(12, 10.3), (12, 16.7)], A); line([(8.8, 13.5), (15.2, 13.5)], A)
def folder_remove(): folder(); line([(8.8, 13.5), (15.2, 13.5)], A)
def search(): line(arc(10, 10, 6.8, 0, 360)[:-1], closed=True); line([(15.6, 15.6), (20.7, 20.7)], A, 2.8)
def settings():
    for y, x in ((5.5, 15.5), (12, 8), (18.5, 14)):
        line([(3, y), (21, y)]); dot(x, y, 4, CUT); dot(x, y, 2.7, A)
def refresh():
    line(arc(12, 12, 8, 200, 318)); fill(rounded([(21.6, 3.4), (21.2, 10.6), (14.8, 7.6)], .5))
    line(arc(12, 12, 8, 20, 138), A); fill(rounded([(2.4, 20.6), (2.8, 13.4), (9.2, 16.4)], .5), A)
def poster():
    line(rect(4, 2.5, 20, 21.5, 2), closed=True); dot(9, 7.8, 1.7, A)
    fill(rounded([(6.3, 18.8), (13.2, 10.2), (17.7, 15.8), (17.7, 18.8)], .6), A)
def web():
    line(arc(12, 12, 9.2, 0, 360)[:-1], closed=True); line([(3, 12), (21, 12)], A, 1.7)
    line(arc(12, 12, 4, 0, 360, 9.2)[:-1], W, 1.7, True)
def external():
    line([(10.5, 5), (5.3, 5), (4, 6.3), (4, 18.7), (5.3, 20), (17.7, 20), (19, 18.7), (19, 13.5)])
    line([(11, 13), (20.3, 3.7)], A); line([(14.5, 3.5), (20.5, 3.5), (20.5, 9.5)], A)
def back(): line([(4, 12), (20.5, 12)], A); line([(11, 4.8), (3.8, 12), (11, 19.2)])
def close(): line([(5, 5), (19, 19)], W, 2.4); line([(19, 5), (5, 19)], W, 2.4)
def check(): line([(4, 12.8), (9.5, 18.3), (20.3, 6)], A, 2.8)
def warning():
    line(rounded([(12, 2.2), (22.3, 20.5), (1.7, 20.5)], 1.8), closed=True)
    line([(12, 9), (12, 13.6)], A, 2.2); dot(12, 17.2, 1.35, A)
def menu(): line([(4, 6), (20, 6)]); line([(4, 12), (20, 12)], A); line([(4, 18), (20, 18)])
def grid():
    for x, y, c in ((3.5, 3.5, A), (13.5, 3.5, W), (3.5, 13.5, W), (13.5, 13.5, W)): fill(rect(x, y, x+7, y+7, 1.5), c)
def list_():
    for y in (5.5, 12, 18.5): dot(4.5, y, 1.7, A); line([(9.5, y), (20.5, y)])
def history(): line(arc(12, 12, 9.2, 0, 360)[:-1], closed=True); line([(12, 6.8), (12, 12.3), (15.8, 14.6)], A)

ICONS = [play, pause, back10, forward10, previous, next_, volume, volume_low, mute, audio, subtitles, subtitles_off,
         info, open_, fullscreen, fullscreen_exit, library, movies, series, folder_, folder_add, folder_remove, search,
         settings, refresh, poster, web, external, back, close, check, warning, menu, grid, list_, history]
ROWS = math.ceil(len(ICONS)/COLS)
for i, f in enumerate(ICONS):
    ox, oy, level = (i % COLS)*24, -(i//COLS)*24, 0
    f()

cam = bpy.data.cameras.new("c"); cam.type = "ORTHO"; cam.ortho_scale = 24*max(COLS, ROWS)
co = bpy.data.objects.new("c", cam); scene.collection.objects.link(co); scene.camera = co
co.location = (12*COLS, -12*ROWS, 50)
r = scene.render
r.engine = "BLENDER_EEVEE"; scene.eevee.taa_render_samples = 8
r.film_transparent = True; r.resolution_x, r.resolution_y, r.resolution_percentage = CELL*COLS, CELL*ROWS, 100
r.filter_size = 0.6; r.dither_intensity = 0
scene.view_settings.view_transform = "Standard"
r.image_settings.file_format = "PNG"; r.image_settings.color_mode = "RGBA"
tmp = os.path.join(bpy.app.tempdir, "hoja.png"); r.filepath = tmp
bpy.ops.render.render(write_still=True)

def load(p):
    im = bpy.data.images.load(p); im.alpha_mode = "CHANNEL_PACKED"
    a = np.empty(im.size[0]*im.size[1]*4, np.float32); im.pixels.foreach_get(a)
    return a.reshape(im.size[1], im.size[0], 4)[::-1]
def save(a, p):
    h, w = a.shape[:2]; im = bpy.data.images.new("o", w, h, alpha=True); im.alpha_mode = "CHANNEL_PACKED"
    im.pixels.foreach_set(a[::-1].astype(np.float32).ravel()); im.filepath_raw = p; im.file_format = "PNG"; im.save()
    bpy.data.images.remove(im)
sheet = load(tmp)
for s in SIZES:
    os.makedirs(os.path.join(OUT, str(s)), exist_ok=True)
    k = CELL//s
    for i, f in enumerate(ICONS):
        y, x = (i//COLS)*CELL, (i % COLS)*CELL
        c = sheet[y:y+CELL, x:x+CELL].copy(); c[..., :3] *= c[..., 3:]
        c = c.reshape(s, k, s, k, 4).mean((1, 3))
        c[..., :3] = np.where(c[..., 3:] > 0, c[..., :3]/np.maximum(c[..., 3:], 1e-6), 0)
        save(np.clip(c, 0, 1), os.path.join(OUT, str(s), f.__name__.rstrip("_")+".png"))
print("OK", len(ICONS), "iconos")
