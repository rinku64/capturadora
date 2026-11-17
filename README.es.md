# Capturadora

🇬🇧 [Read in English](README.md)

App de escritorio para ver la capturadora **Elgato HD60 S** en
[Omarchy](https://omarchy.org/), con imagen y sonido y lo más cerca posible del
tiempo real. Se abre y ya ves y oyes la consola: no tiene opciones.

![Jugando, con el panel de información abierto (tecla I)](screenshots/playing.jpg)

Si la consola está apagada o el cable no está conectado, lo dice en pantalla y
vuelve sola cuando regresa la imagen:

![Pantalla sin señal](screenshots/no-signal.png)

## Por qué lo hice

Juego mis consolas en la laptop a través de la capturadora. Antes de esta app
usaba `mpv` para la imagen, `pw-loopback` para el sonido y un script aparte para
cerrarlos. Funcionaba, pero tenía más retraso y la imagen se congelaba al volver
de otro escritorio. Quería una sola app sencilla que se sintiera parte de
Omarchy.

## Atajos

| Tecla | Qué hace |
|---|---|
| `Super + Shift + C` | Abrir, o ir a ella si ya está abierta (este atajo lo añades tú, ver abajo) |
| `Super + F` | Pantalla completa sí o no (el atajo normal de Omarchy) |
| `Super + W` o `Q` | Cerrar |
| `↑` `↓` | Volumen, con el mismo aviso de volumen de Omarchy (se recuerda para la próxima vez) |
| `M` | Silenciar |
| `I` | Ver fotogramas por segundo y retraso |
| `?` | Ver los atajos |

Las teclas sin `Super` solo funcionan con la ventana activa, así que no chocan
con ningún atajo de Omarchy.

## Cómo consigue tan poco retraso

- **Imagen:** lee la capturadora directamente, sin mpv ni ffmpeg. Si hay varios
  fotogramas esperando, muestra solo el más nuevo y descarta los demás, así el
  retraso nunca se acumula.
- **Sin copias:** la gráfica lee cada fotograma de la misma memoria donde lo
  deja la capturadora (DMABUF) y convierte el color ella misma. Si alguna vez no
  pudiera, la app sube la imagen y la convierte con su propio programa de color
  (la tecla `I` dice cuál usa).
- **Pantalla:** no espera el permiso de Hyprland para pintar cada fotograma, así
  que gana hasta un refresco. Por eso tampoco se congela al volver de otro
  escritorio.
- **Sonido:** usa el mismo puente de PipeWire que `pw-loopback`, pero dentro de
  la app y con saltos de unos 5 ms en vez de 15. Si desconectas la capturadora
  se queda en silencio: nunca conecta otra entrada (como el micrófono) a los
  altavoces.
- **Cambios de resolución:** si la consola cambia de resolución, la app se
  adapta sola.

**Medido** en mi laptop con una Nintendo Switch a 1080p60 y la ventana abierta:
60 fotogramas por segundo, unos 1–2 ms desde que la capturadora entrega el
fotograma hasta que la app lo manda a la pantalla, ~12 % de un núcleo (mpv
gastaba ~16 %) y 165 MB de memoria. Comparado píxel a píxel con ffmpeg, el color
es el mismo (diferencia media 0,24 de 255). Pulsa `I` en la app para verlo tú.

## Requisitos

- Omarchy (Arch Linux + Hyprland).
- Una **Elgato HD60 S** y su driver de Linux, que no viene en Linux ni en Arch:
  [dougg3/hd60s-linux-driver](https://github.com/dougg3/hd60s-linux-driver), de
  Doug Brown. Instálalo siguiendo su README.

## Instalación

```sh
git clone https://github.com/rinku64/capturadora.git
cd capturadora
bin/install
```

`bin/install` compila la app y la instala como paquete de Arch, así aparece en
el lanzador de apps. Para quitarla: `sudo pacman -R capturadora`.

Atajo opcional: añade esta línea al final de `~/.config/hypr/bindings.lua`:

```lua
o.bind("SUPER + SHIFT + C", "Capturadora", "omarchy-launch-or-focus capturadora")
```

Conecta la capturadora y abre la app. Si sale «Capturadora no conectada»,
comprueba el driver con `v4l2-ctl --list-devices`.

La app sigue el idioma elegido en Omarchy (inglés o español).

## Compilar y probar

```sh
bin/build      # compila en build/capturadora
bin/test       # pruebas automáticas
bin/install    # instala el paquete
```

Hecha con C++ y Qt 6 (Qt Quick), V4L2 para la imagen, OpenGL ES para dibujar y
PipeWire para el sonido.

## Carpetas

| | |
|---|---|
| `src/capture.*`, `src/frame.h` | La imagen: lee la capturadora y entrega el fotograma más nuevo |
| `src/captureview.*` | El dibujado: la gráfica lee el fotograma directo y lo pinta |
| `src/audio.*` | El sonido: puente de PipeWire, volumen y silencio |
| `src/Main.qml` | La ventana: imagen, avisos, volumen y atajos |
| `src/theme.*`, `src/translator.*` | Color del tema e idioma de Omarchy (de la plantilla oficial de apps de Omarchy) |
| `src/i18n/es.json` | Los textos en español |
| `tests/` | Pruebas automáticas (`bin/test`) |
| `pkgbuild/` | El paquete, el icono y el lanzador |

## Seguridad

- **No pide permisos especiales.** Lee la capturadora como cualquier programa de
  vídeo de tu usuario y no abre otras cámaras (encuentra la capturadora por su
  nombre en el sistema, sin abrir nada más).
- **Sin internet y sin comandos de fuera.** El único programa que lanza es
  `omarchy-osd` (el aviso de volumen de Omarchy), con argumentos fijos.
- **El sonido nunca se conecta a otra entrada:** si la capturadora desaparece, la
  app se queda en silencio en vez de pasar el micrófono a los altavoces.
- **Solo guarda el volumen y el silencio**, en `~/.config/omarchy/capturadora.conf`.

Para avisar de un fallo de seguridad, mira [SECURITY.md](SECURITY.md) (en inglés).

## Créditos

- Las clases de tema e idioma y la estructura del proyecto siguen las apps
  oficiales de Omarchy (Omacut, Monologue; MIT, David Heinemeier Hansson).
- El driver de la capturadora es
  [hd60s-linux-driver](https://github.com/dougg3/hd60s-linux-driver), de Doug
  Brown (GPL-2.0). No forma parte de este repositorio.

Sin relación con Elgato ni Corsair.

## Licencia

[MIT](LICENSE)
