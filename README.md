# Capturadora

App para ver la capturadora **Elgato HD60 S** en Omarchy, con imagen y sonido y lo más cerca posible del tiempo real. Se abre y ya ves y oyes la consola: no tiene opciones.

Sustituye a lo que había antes: mpv para la imagen, `pw-loopback` para el sonido y un script aparte para poder cerrarla.

## Atajos

| Tecla | Qué hace |
|---|---|
| `Super + Shift + C` | Abrir (o ir a ella si ya está abierta) |
| `Super + F` | Pantalla completa sí o no (el atajo normal de Omarchy) |
| `Super + W` o `Q` | Cerrar |
| `↑` `↓` | Volumen, con el mismo aviso de volumen de Omarchy (se recuerda para la próxima vez) |
| `M` | Silenciar |
| `I` | Ver fotogramas por segundo y retraso |
| `?` | Ver los atajos |

Las teclas sin `Super` solo funcionan con la ventana activa, así que no chocan con ningún atajo de Omarchy.

## Cómo consigue tan poco retraso

- **Imagen:** lee la capturadora directamente, sin mpv ni ffmpeg. Si hay varios fotogramas esperando, muestra solo el más nuevo y descarta los demás, así el retraso nunca se acumula.
- **Sin copias:** la gráfica lee cada fotograma de la misma memoria donde lo deja la capturadora (DMABUF) y convierte el color ella misma. Si alguna vez no pudiera, la app sube la imagen y la convierte con su propio programa de color (la tecla `I` dice cuál usa).
- **Pantalla:** no espera el permiso de Hyprland para pintar cada fotograma, así que gana hasta un refresco. Por eso tampoco se congela al volver de otro escritorio.
- **Sonido:** usa el mismo puente de PipeWire que `pw-loopback`, pero dentro de la app y con saltos de unos 5 ms en vez de 15. Si desconectas la capturadora se queda en silencio: nunca conecta otra entrada (como el micrófono) a los altavoces.
- **Cambios de resolución:** si la consola cambia de resolución, la app se adapta sola. Si no hay señal o desconectas la capturadora, lo dice en pantalla y vuelve sola cuando regresa.

Medido en este equipo con la Switch a 1080p60 y la ventana abierta (versión 0.3): 60 fotogramas por segundo fijos, menos de 1 ms desde que la capturadora entrega el fotograma hasta que la app lo manda a la pantalla, ~12 % de un núcleo (mpv gastaba ~16 %), 165 MB de memoria y la NVIDIA sin tocar. La gráfica Intel lee cada fotograma directo de la memoria de la capturadora y convierte el color ella misma; comparado píxel a píxel con ffmpeg, el color es el mismo (diferencia media 0,24 de 255).

Para medirlo tú: `CAPTURADORA_STATS=1 capturadora` escribe cada segundo los fotogramas que llegan a la pantalla y su retraso. `CAPTURADORA_VSYNC=1` hace que espere a Hyprland antes de pintar; se probó y rinde igual, así que no se usa.

## Carpetas

| | |
|---|---|
| `src/capture.*`, `src/frame.h` | La imagen: lee la capturadora y entrega el fotograma más nuevo |
| `src/captureview.*` | El dibujado: la gráfica lee el fotograma directo y lo pinta |
| `src/audio.*` | El sonido: puente de PipeWire, volumen y silencio |
| `src/Main.qml` | La ventana: imagen, avisos, volumen y atajos |
| `src/theme.*`, `src/translator.*` | Color del tema e idioma de Omarchy (de la plantilla oficial) |
| `src/i18n/es.json` | Los textos en español |
| `tests/` | Pruebas automáticas (`bin/test`) |
| `pkgbuild/` | El paquete, el icono y el lanzador |

## Construir e instalar

```sh
bin/build      # compila en build/capturadora
bin/test       # pruebas
bin/install    # instala el paquete: aparece en el lanzador, la rejilla de apps y el dock
```

Necesita el driver `hd60s` de la capturadora. Su copia y los pasos para reinstalarlo están en `../capturadora-respaldo/`.
