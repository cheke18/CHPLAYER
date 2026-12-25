# Compone PNG sobre el fondo de la barra para revisarlos: blender -b --factory-startup --python hoja_muestra.py -- salida.png columnas escala archivos...
import bpy, os, sys, numpy as np
out, cols, k, *files = sys.argv[sys.argv.index("--")+1:]
cols, k = int(cols), int(k); ims = []
for p in files:
    im = bpy.data.images.load(os.path.abspath(p)); im.alpha_mode = "CHANNEL_PACKED"
    a = np.empty(im.size[0]*im.size[1]*4, np.float32); im.pixels.foreach_get(a)
    ims.append(a.reshape(im.size[1], im.size[0], 4)[::-1].repeat(k, 0).repeat(k, 1))
g = 12; h = max(i.shape[0] for i in ims)+g; w = max(i.shape[1] for i in ims)+g
rows = -(-len(ims)//cols); s = np.ones((rows*h+g, cols*w+g, 4), np.float32); s[..., :3] = (28/255, 29/255, 33/255)
for n, a in enumerate(ims):
    y, x = n//cols*h+g+(h-g-a.shape[0])//2, n % cols*w+g+(w-g-a.shape[1])//2; q = s[y:y+a.shape[0], x:x+a.shape[1]]
    q[..., :3] = q[..., :3]*(1-a[..., 3:])+a[..., :3]*a[..., 3:]
o = bpy.data.images.new("o", s.shape[1], s.shape[0]); o.pixels.foreach_set(s[::-1].ravel()); o.filepath_raw = os.path.abspath(out); o.file_format = "PNG"; o.save()
