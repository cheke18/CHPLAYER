# CHPLAYER 0.6.1

Reproductor local de video para Windows de 64 bits (Windows 10 1607 o posterior), escrito en C.
No se conecta a internet. Si buscas una portada o un subtítulo, abre la página en tu navegador.

## Uso

`libmpv-2.dll`, el motor de video, debe estar en la misma carpeta que `chplayer.exe`. Viene en el paquete `mpv-dev` (ver
"Compilar").

Abre `chplayer.exe` y arrastra un video, o usa **Abrir**.

| Tecla | Acción |
|---|---|
| Espacio, o clic derecho en el video | Pausar o seguir |
| Izquierda / Derecha | Retroceder o avanzar 10 s |
| Arriba / Abajo, o rueda sobre la película | Volumen, hasta 200 % (por encima de 100 % se amplifica y puede distorsionar) |
| F, F11 o doble clic | Pantalla completa (Esc para salir) |
| A / S | Siguiente pista de audio / subtítulos |
| Re Pág / Av Pág | Archivo anterior / siguiente, si soltaste varios |
| M / I / O | Silencio / información del archivo / abrir |
| C / P | Bocinas de CHSR / siguiente perfil de CHSR |
| B / Retroceso | Volver a la biblioteca (o el botón redondo sobre el video) |
| Ctrl+F | Buscar por título en la biblioteca |

## Biblioteca

La primera vez, elige una o varias carpetas (hasta 6). Se cambian después en **Carpetas**.

- Películas: cada una en su propia carpeta, o todas juntas. Series: una carpeta por serie, con sus temporadas dentro.
- Nombra las películas con título completo, año y calidad: `Coco.2017.1080p.mkv`, `Coco (2017) [1080p].mkv`...
- Episodios: `1x02`, `S01E02`, `Cap.102`, o `01 - Título` dentro de `Temporada 1`.
- Los cambios en las carpetas se detectan solos. La calidad mostrada es la real del archivo.

Las portadas y los subtítulos son opcionales. Los subtítulos se enlazan por título, año y episodio aunque cambien los
separadores. Se buscan junto al video, en subcarpetas como `Subs` y en la carpeta que elijas. Las portadas pueden ser
`poster.jpg` junto al video, una imagen con el título en la carpeta que elijas, o una elegida con clic derecho.
Sin portada se usa una imagen del propio video.

Arriba aparece lo último que estabas viendo, para seguir donde lo dejaste. Si no lo vas a terminar, clic derecho y
"Marcar como visto". Más abajo están la fila de películas (rueda con Mayús, o las flechas) y las series.

**Apoyar CHPLAYER**, arriba a la derecha, muestra una tarjeta con el enlace a la página de donaciones del autor en
GitHub Sponsors. Es voluntario y solo aparece si lo pulsas.

CHPLAYER no modifica tus archivos. Sus datos están en `%LOCALAPPDATA%\CHPLAYER`.

Si algo falla, define la variable de entorno `CHPLAYER_LOG` con la ruta de un archivo de texto y vuelve a abrir el programa: ahí quedará el registro.

### Navegador

La primera vez que buscas una portada o un subtítulo, CHPLAYER pregunta en qué navegador hacerlo
y recuerda la respuesta. Se cambia en la pantalla "Carpetas", en "Navegador para buscar".

## CHSR (programa adicional, opcional)

[CHSR - Audio Control](https://github.com/cheke18/CHSR) es un programa aparte, del mismo autor, para ajustar cada bocina
de Windows. Está a la venta en [itch.io](https://cheke18.itch.io/chsr), donde tú eliges el precio.
CHPLAYER no lo necesita ni lo incluye. Si lo tienes, el botón de audio incluye "Bocinas (CHSR)" (tecla C).
Sin CHSR no aparece, y el reproductor funciona igual.

- Arrastra la barra de cada bocina, o usa la rueda (1 dB). Un clic en su nombre la silencia. "General" es el volumen total.
- Arriba está la lista de perfiles de CHSR; el botón de al lado, o la tecla P, pasa al siguiente.
- Los cambios afectan a todo el sonido de Windows, no solo a la película.
- Hace falta una versión de CHSR con la conexión "CHSR-control". Con las anteriores hay botones − y +, sin niveles ni perfiles.

## Compilar

Con MSYS2 (UCRT64) o MinGW-w64. Descarga `mpv-dev-x86_64` de
<https://sourceforge.net/projects/mpv-player-windows/files/libmpv/>, descomprímelo en `mpv-dev` y ejecuta
`make CROSS=` (en Linux, `make`).

Compilado y probado desde Linux con MinGW-w64. Con MSYS2 debería funcionar igual, pero todavía no se ha probado.

## Licencias

- CHPLAYER, con sus iconos e imágenes (`assets/`): GPL v3 o posterior (`LICENSE`).
- `libmpv-2.dll`: compilación sin modificar `mpv-dev-x86_64-20261108-git-55d3feb45c`, de la página anterior.
  Incluye mpv (GPL v2 o posterior, <https://github.com/mpv-player/mpv>) y FFmpeg (<https://ffmpeg.org>).
  SHA-256: `cd99c0f06abd0090a4d216f24755aefa2d7cc594b623959dce961dc52333cd46`
