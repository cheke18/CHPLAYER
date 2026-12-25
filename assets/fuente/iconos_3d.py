# CHPLAYER - iconos 3D, boton, icono del programa y portadas, modelados por codigo en Blender (Cycles).
# SPDX-License-Identifier: GPL-3.0-or-later
# Uso: blender --background --factory-startup --python iconos_3d.py [-- nombre ...]
import bpy, math, os, struct, sys
import numpy as np
from mathutils import Vector

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ONLY = sys.argv[sys.argv.index("--")+1:] if "--" in sys.argv else []
bpy.ops.wm.read_factory_settings(use_empty=True)
import addon_utils; addon_utils.enable("cycles")
sc = bpy.context.scene; r = sc.render
r.engine = "CYCLES"; sc.cycles.samples = 64; sc.cycles.use_denoising = True; sc.cycles.max_bounces = 5
sc.cycles.device = "CPU"
pref = bpy.context.preferences.addons["cycles"].preferences      # usa la grafica si Cycles la admite
for kind in ("OPTIX", "CUDA", "HIP", "ONEAPI"):
    try: pref.compute_device_type = kind
    except TypeError: continue
    pref.refresh_devices(); gpus = [d for d in pref.devices if d.type == kind]
    if gpus:
        for d in pref.devices: d.use = d.type == kind
        sc.cycles.device = "GPU"; print("GPU:", gpus[0].name); break
r.threads_mode = "FIXED"; r.threads = int(os.environ.get("HILOS") or max(1, (os.cpu_count() or 4)-2))
r.image_settings.file_format = "PNG"; r.image_settings.color_mode = "RGBA"
sc.view_settings.view_transform = "Standard"
w = bpy.data.worlds.new("w"); sc.world = w; w.use_nodes = True
w.node_tree.nodes["Background"].inputs[0].default_value = (.5, .55, .7, 1)
w.node_tree.nodes["Background"].inputs[1].default_value = .45

def mat(name, rgb, rough=.35, emit=0):
    m = bpy.data.materials.new(name); m.use_nodes = True; b = m.node_tree.nodes["Principled BSDF"]
    b.inputs["Base Color"].default_value = (*rgb, 1); b.inputs["Roughness"].default_value = rough
    b.inputs["Coat Weight"].default_value = .3; b.inputs["Coat Roughness"].default_value = .15
    if emit:
        b.inputs["Emission Color"].default_value = (*rgb, 1); b.inputs["Emission Strength"].default_value = emit
    return m
AMBER = mat("ambar", (.87, .36, .025)); GLOW = mat("ambar_luz", (1, .45, .04), .3, .45)
DEEP = mat("ambar_oscuro", (.5, .17, .01)); WHITE = mat("blanco", (.8, .81, .85), .4)
DARK = mat("grafito", (.035, .038, .05), .3); MID = mat("gris", (.10, .11, .14), .35); BLACK = mat("negro", (.008, .009, .013), .2)

FONDO = mat("fondo", (.03, .033, .045), .95); FONDO.node_tree.nodes["Principled BSDF"].inputs["Coat Weight"].default_value = 0
FONDO.node_tree.nodes["Principled BSDF"].inputs["Specular IOR Level"].default_value = .1
root = None
def start(rx=0, ry=0, scale=1, dy=0):
    global root
    for o in list(sc.collection.objects): bpy.data.objects.remove(o)
    root = bpy.data.objects.new("raiz", None); sc.collection.objects.link(root)
    root.rotation_euler = (math.radians(rx), math.radians(ry), 0); root.scale = (scale,)*3; root.location = (0, dy, 0)
    for loc, size, power in (((-3, 4, 6), 3, 330), ((5, 1, 4), 3, 90), ((1, -5, 3), 3, 60)):
        l = bpy.data.lights.new("l", "AREA"); l.size = size; l.energy = power
        o = bpy.data.objects.new("l", l); o.location = loc
        o.rotation_euler = (-Vector(loc)).to_track_quat("-Z", "Y").to_euler(); sc.collection.objects.link(o)
def solid(outlines, z, depth, m, bevel=.04, rot=0, at=(0, 0)):
    """Contornos en XY (el primero es exterior, los demas agujeros); z es la cara trasera."""
    c = bpy.data.curves.new("s", "CURVE"); c.dimensions = "2D"; c.fill_mode = "BOTH"
    for pts in outlines:
        s = c.splines.new("POLY"); s.points.add(len(pts)-1); s.use_cyclic_u = True
        for p, (x, y) in zip(s.points, pts): p.co = (x, y, 0, 1)
    c.extrude = max(depth/2-bevel, 0); c.bevel_depth = bevel; c.offset = -bevel; c.bevel_resolution = 4
    c.materials.append(m); o = bpy.data.objects.new("s", c); o.parent = root
    o.location = (*at, z+depth/2); o.rotation_euler[2] = math.radians(rot); sc.collection.objects.link(o)
def rounded(pts, rad, n=10):
    out = []
    for i, p in enumerate(pts):
        p = Vector(p); a = Vector(pts[i-1])-p; b = Vector(pts[(i+1) % len(pts)])-p
        d = min(rad/math.tan(a.angle(b)/2), a.length/2, b.length/2)
        s, e = p+a.normalized()*d, p+b.normalized()*d
        for k in range(n+1): t = k/n; q = s*(1-t)**2+p*2*t*(1-t)+e*t*t; out.append((q.x, q.y))
    return out
def box(x0, y0, x1, y1, rad=.1): return rounded([(x0, y0), (x1, y0), (x1, y1), (x0, y1)], rad)
def circle(x, y, rad, n=96): return [(x+rad*math.cos(2*math.pi*i/n), y+rad*math.sin(2*math.pi*i/n)) for i in range(n)]
def tri(x, y, s, rad=.12): return rounded([(x-.5*s, y-.62*s), (x+.62*s, y), (x-.5*s, y+.62*s)], rad)

def render(path, wpx, hpx, span=2.6, opaque=False):
    cam = bpy.data.cameras.new("c"); cam.lens = 85; cam.sensor_width = 36; cam.sensor_fit = "HORIZONTAL"
    o = bpy.data.objects.new("c", cam); sc.collection.objects.link(o); sc.camera = o; o.location = (0, 0, span*85/36)
    r.film_transparent = not opaque; r.resolution_x, r.resolution_y, r.resolution_percentage = wpx, hpx, 100
    os.makedirs(os.path.dirname(path), exist_ok=True); r.filepath = path; bpy.ops.render.render(write_still=True)
def load(p):
    im = bpy.data.images.load(p); im.alpha_mode = "CHANNEL_PACKED"
    a = np.empty(im.size[0]*im.size[1]*4, np.float32); im.pixels.foreach_get(a); a = a.reshape(im.size[1], im.size[0], 4)[::-1].copy()
    bpy.data.images.remove(im); return a
def save(a, p):
    os.makedirs(os.path.dirname(p), exist_ok=True); h, wd = a.shape[:2]
    im = bpy.data.images.new("o", wd, h, alpha=True); im.alpha_mode = "CHANNEL_PACKED"
    im.pixels.foreach_set(a[::-1].astype(np.float32).ravel()); im.filepath_raw = p; im.file_format = "PNG"; im.save(); bpy.data.images.remove(im)
def shrink(a, s):      # media por areas con alfa premultiplicado, tambien para razones no enteras
    def m(n):
        k = np.zeros((s, n), np.float32); f = n/s
        for i in range(s):
            for j in range(int(i*f), min(n, math.ceil((i+1)*f-1e-6))): k[i, j] = min(j+1, (i+1)*f)-max(j, i*f)
        return k/f
    a = a.copy(); a[..., :3] *= a[..., 3:]; k = m(a.shape[0]); a = np.einsum("lk,ikc->ilc", k, np.einsum("ij,jkc->ikc", k, a))
    a[..., :3] = np.where(a[..., 3:] > 0, a[..., :3]/np.maximum(a[..., 3:], 1e-6), 0); return np.clip(a, 0, 1)
TMP = bpy.app.tempdir

# ---------- Modelos ----------
def clapper():
    solid([box(-1, -.95, 1, .3, .14)], -.15, .3, WHITE, .05)
    solid([tri(0, -.33, .62, .08)], .12, .14, AMBER, .04)
    solid([box(-1, .36, 1, .66, .08)], -.15, .3, MID, .04)
    for x in (-.62, -.12, .38, .88): solid([[(x-.2, .4), (x, .4), (x-.06, .62), (x-.26, .62)]], .12, .06, AMBER, .012)
    a = math.radians(14); ca, sa = math.cos(a), math.sin(a)
    solid([box(0, 0, 2, .3, .08)], -.15, .3, MID, .04, 14, (-1, .71))
    for x in (.38, .88, 1.38, 1.88):
        q = [(x-.26, .04), (x-.06, .04), (x, .26), (x-.2, .26)]
        solid([[(-1+u*ca-v*sa, .71+u*sa+v*ca) for u, v in q]], .12, .06, AMBER, .012)
def tv():
    solid([box(-1.1, -.75, 1.1, .7, .28)], -.25, .45, AMBER, .08)
    solid([box(-.9, -.56, .9, .51, .18)], .16, .08, BLACK, .03)
    solid([tri(0, -.02, .55, .07)], .2, .12, WHITE, .035)
    for s in (-1, 1):
        solid([box(-.045, 0, .045, .62, .04)], -.1, .09, WHITE, .035, -s*35, (s*.05, .66))
        solid([circle(s*.41, 1.17, .09)], -.145, .18, AMBER, .07)
        solid([box(s*.6-.16, -.95, s*.6+.16, -.7, .06)], -.15, .25, MID, .04)
def folder():
    solid([rounded([(-1.05, -.8), (1.05, -.8), (1.05, .62), (-.05, .62), (-.25, .85), (-1.05, .85)], .12)], -.3, .16, DEEP, .05)
    solid([box(-.85, -.6, .85, .72, .06)], -.12, .06, WHITE, .02)
    solid([box(-1.1, -.85, 1.1, .4, .14)], -.02, .2, AMBER, .06)
    solid([tri(0, -.22, .5, .07)], .16, .1, WHITE, .03)
def subtitles():
    solid([rounded([(-1.1, -.6), (-.55, -.6), (-.55, -1), (-.05, -.6), (1.1, -.6), (1.1, .85), (-1.1, .85)], .18)], -.15, .3, WHITE, .06)
    for x0, x1, y, m in ((-.8, -.1, .32, MID), (.1, .8, .32, AMBER), (-.8, .2, -.08, AMBER), (.4, .8, -.08, MID)):
        solid([box(x0, y-.1, x1, y+.1, .1)], .12, .12, m, .04)
def poster():
    solid([box(-.8, -1.1, .8, 1.1, .14), box(-.63, -.93, .63, .93, .06)[::-1]], -.12, .3, WHITE, .04)
    solid([box(-.7, -1, .7, 1, .08)], -.1, .08, BLACK, .02)
    solid([circle(-.25, .42, .2)], -.03, .12, AMBER, .04)
    solid([rounded([(-.2, -.88), (.6, -.88), (.6, -.15), (.3, .12)], .05)], -.03, .08, DEEP, .03)
    solid([rounded([(-.6, -.88), (.42, -.88), (-.18, -.02)], .05)], -.01, .13, AMBER, .03)
def tile(detail):
    holes = [box(s*.84-.085, y-.085, s*.84+.085, y+.085, .04)[::-1] for s in (-1, 1) for y in (-.6, -.2, .2, .6)] if detail else []
    solid([box(-1.1, -1.1, 1.1, 1.1, .5)]+holes, -.2, .36, DARK, .05 if detail else .09)
    if detail: solid([box(-.98, -.75, .98, .75, .1)], -.12, .1, GLOW, .02)
    solid([tri(.0, 0, 1.02 if detail else 1.3, .14)], .12, .26, AMBER, .08)
def button(state):
    k = {"normal": 1, "hover": 1.03, "pressed": .95}[state]
    solid([circle(0, 0, 1.13*k), circle(0, 0, .96*k)[::-1]], -.1, .26, {"normal": AMBER, "hover": GLOW, "pressed": DEEP}[state], .06)
    solid([circle(0, 0, 1.0*k)], -.15, .2, MID if state == "hover" else DARK, .03)
    solid([tri(.03, 0, .92*k, .12)], -.02 if state == "pressed" else .04, .12 if state == "pressed" else .24,
          {"normal": WHITE, "hover": GLOW, "pressed": AMBER}[state], .045 if state == "pressed" else .07)

SHIFT = {"movie": -.27, "series": -.14}   # centra los modelos altos
def want(n): return not ONLY or n in ONLY
for name, f in (("movie", clapper), ("series", tv), ("folder", folder), ("subtitles", subtitles), ("poster", poster)):
    if not want(name): continue
    start(-16, -24, .94, SHIFT.get(name, 0)); f(); p = os.path.join(TMP, name+".png"); render(p, 512, 512, 2.85); a = load(p)
    for s in (512, 256, 128, 64): save(a if s == 512 else shrink(a, s), os.path.join(ROOT, "3d", str(s), name+".png"))
if want("button"):
    for st in ("normal", "hover", "pressed"):
        start(); button(st); p = os.path.join(TMP, "b.png"); render(p, 384, 384, 2.55); a = load(p)
        for s in (64, 80, 96, 128, 192): save(shrink(a, s), os.path.join(ROOT, "boton", str(s), "play_"+st+".png"))
for name, f in (("cover_movie", clapper), ("cover_series", tv)):
    if not want(name): continue
    start(-12, -20, .8, SHIFT[name[6:]]); f()
    root = bpy.data.objects.new("fondo", None); sc.collection.objects.link(root)
    solid([[(-4, -4), (4, -4), (4, 4), (-4, 4)]], -1.1, .1, FONDO, .01)
    for s in (-1, 1):
        for i in range(-5, 6): solid([box(s*1.2-.07, i*.34-.1, s*1.2+.07, i*.34+.1, .04)], -1, .03, DEEP, .012)
    p = os.path.join(ROOT, "portadas", "480x720", name+".png"); render(p, 480, 720, 2.55, True); a = load(p); a[..., 3] = 1
    save(a, p); save(a.reshape(360, 2, 240, 2, 4).mean((1, 3)), os.path.join(ROOT, "portadas", "240x360", name+".png"))
if want("app"):
    big, small = os.path.join(TMP, "g.png"), os.path.join(TMP, "p.png")
    start(-8, -14); tile(True); render(big, 1024, 1024, 2.55)
    start(); tile(False); render(small, 512, 512, 2.3)
    big, small = load(big), load(small); d = os.path.join(ROOT, "app"); entries = []
    for s in (16, 20, 24, 32, 40, 48, 64, 128, 256, 512):
        a = shrink(small if s <= 40 else big, s); p = os.path.join(d, f"chplayer_{s}.png"); save(a, p)
        if s == 256: entries.append((s, open(p, "rb").read()))
        elif s < 256:      # DIB de 32 bits: compatible con cualquier compilador de recursos
            px = np.rint(a[::-1]*255).astype(np.uint8); bits = px[..., [2, 1, 0, 3]].tobytes(); mask = b""
            for row in px[..., 3] == 0:
                b = np.packbits(row).tobytes(); mask += b+b"\0"*(-len(b) % 4)
            entries.append((s, struct.pack("<IiiHHIIiiII", 40, s, s*2, 1, 32, 0, len(bits)+len(mask), 0, 0, 0, 0)+bits+mask))
    off = 6+16*len(entries); head = struct.pack("<HHH", 0, 1, len(entries)); body = b""
    for s, data in entries:
        head += struct.pack("<BBBBHHII", s % 256, s % 256, 0, 0, 1, 32, len(data), off+len(body)); body += data
    open(os.path.join(d, "chplayer.ico"), "wb").write(head+body)
print("OK")
