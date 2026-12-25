# Assets de CHPLAYER

Todo está dibujado o modelado por código en Blender 5.3 para este proyecto. No usa iconos, tipografías, texturas ni modelos de terceros. Licencia: GPL-3.0-or-later, igual que el programa.

PNG RGBA de 32 bits con alfa normal (no premultiplicado). Para `AlphaBlend` hay que premultiplicar al cargar.

- `2d/<tamaño>/<nombre>.png`: 36 iconos en 20, 24, 30, 32, 40, 48 y 96 px. A 100 % de escala, 24; a 125 %, 30; a 200 %, 48.
- `boton/<tamaño>/play_normal|hover|pressed.png`: botón grande en 64, 80, 96, 128 y 192 px.
- `3d/<tamaño>/movie|series|folder|subtitles|poster.png`: ilustraciones en 64, 128, 256 y 512 px.
- `portadas/240x360` y `portadas/480x720`: `cover_movie.png` y `cover_series.png`, para títulos sin portada (opacas).
- `app/chplayer.ico`: icono del programa, de 16 a 256 px. También en PNG suelto hasta 512.
- `fuente/`: guiones que generan todo.

Para regenerarlos:

    blender --background --factory-startup --python fuente/iconos_2d.py
    blender --background --factory-startup --python fuente/iconos_3d.py

Colores: blanco 240,241,245; ámbar 240,168,48; pensados para el fondo 28,29,33.
