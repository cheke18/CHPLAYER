# CHPLAYER 0.7.1

Reproductor local de video para Windows de 64 bits (Windows 10 1607 o posterior), escrito en C.
No se conecta a internet. Si buscas una portada o un subtítulo, abre la página en tu navegador.

**Descargar:** [Releases](https://github.com/cheke18/CHPLAYER/releases/latest) o [itch.io](https://cheke18.itch.io/chplayer) · [English](#english)

![Biblioteca de CHPLAYER, con películas de muestra](docs/biblioteca.png)

| Reproductor | Serie |
|---|---|
| ![Reproductor con subtítulos](docs/reproductor.png) | ![Temporadas y episodios de una serie](docs/serie.png) |

Las películas y la serie de las imágenes son inventadas.

## Instalación

No hace falta compilar nada. Se hace una sola vez:

1. Descarga `CHPLAYER-0.7.1-win64.zip` de [Releases](https://github.com/cheke18/CHPLAYER/releases/latest) o de
   [itch.io](https://cheke18.itch.io/chplayer) y descomprímelo en una carpeta, por ejemplo `C:\CHPLAYER`.
2. Descarga el motor de video (31 MB):
   [mpv-dev-x86_64-20261108-git-55d3feb45c.7z](https://sourceforge.net/projects/mpv-player-windows/files/libmpv/mpv-dev-x86_64-20261108-git-55d3feb45c.7z/download).
3. Abre ese archivo con [7-Zip](https://www.7-zip.org/) (Windows 11 actualizado también puede abrirlo) y copia **solo
   `libmpv-2.dll`** junto a `chplayer.exe`.
4. Abre `chplayer.exe`.

El programa no está firmado, así que Windows puede avisar la primera vez: "Más información" y "Ejecutar de todas formas".
Si aparece un aviso de que falta `libmpv-2.dll`, repite el paso 3: los dos archivos deben estar en la misma carpeta.

Para actualizar, cierra CHPLAYER y reemplaza `chplayer.exe`. Para desinstalar, borra su carpeta y, si quieres borrar
también tu biblioteca y tus ajustes, `%LOCALAPPDATA%\CHPLAYER`.

## Uso

Arrastra un video a la ventana, o usa **Abrir**. Para tener tus películas y series ordenadas, elige tus carpetas en la
biblioteca (ver más abajo).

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
| Supr / Mayús+Supr | En la biblioteca: enviar a la Papelera / eliminar definitivamente lo seleccionado |

En pantalla completa, la barra aparece sobre el video al mover el ratón y se oculta sola al dejarlo quieto.
"Cargar archivo de subtítulos" se abre en la carpeta del video.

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

Para eliminar una película o un episodio, clic derecho: "Eliminar definitivamente" (no se puede deshacer) o "Enviar a la
Papelera". Siempre pide confirmación. Solo se borra el video; los subtítulos, la portada y la carpeta se quedan.

CHPLAYER no modifica tus archivos, y solo elimina los que tú le pidas. Sus datos están en `%LOCALAPPDATA%\CHPLAYER`.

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

## English

CHPLAYER is a lightweight, local movie and TV show player for 64-bit Windows (Windows 10 1607 or later), written in C with
libmpv. It organizes your own files in a library with covers, matches local subtitles, and remembers where you left off. It
does not connect to the internet. The interface is in Spanish only.

To install it:

1. Download `CHPLAYER-0.7.1-win64.zip` from [Releases](https://github.com/cheke18/CHPLAYER/releases/latest) or
   [itch.io](https://cheke18.itch.io/chplayer) and extract it.
2. Download the [video engine](https://sourceforge.net/projects/mpv-player-windows/files/libmpv/mpv-dev-x86_64-20261108-git-55d3feb45c.7z/download) (31 MB).
3. Open it with [7-Zip](https://www.7-zip.org/) and copy only `libmpv-2.dll` next to `chplayer.exe`.
4. Open `chplayer.exe`. It is not code-signed, so Windows may warn you: "More info", then "Run anyway".

## Autor y licencias

**CHPLAYER** — © 2026 **Ezequiel Guzman (cheke18)**.

- CHPLAYER, con sus iconos e imágenes (`assets/`): GPL v3 o posterior (`LICENSE`).
- `libmpv-2.dll`: compilación sin modificar `mpv-dev-x86_64-20261108-git-55d3feb45c`, de la página anterior.
  Incluye mpv (GPL v2 o posterior, <https://github.com/mpv-player/mpv>) y FFmpeg (<https://ffmpeg.org>).
  SHA-256: `cd99c0f06abd0090a4d216f24755aefa2d7cc594b623959dce961dc52333cd46`
