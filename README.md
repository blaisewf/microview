# MicroView (prototipo Python)

Prototipo funcional del visor, escrito en Python + PySide6 + OpenCV.
Se conserva como referencia; la versión principal y multiplataforma es la
rama **`main`**, escrita en C con SDL3.

## Funciones

- Pantalla completa desde el arranque.
- Resolución máxima de la cámara y formato YUYV sin compresión.
- **Ctrl + rueda**: zoom anclado al cursor.
- Arrastrar para mover, doble clic o `0` para reiniciar.
- `F11` pantalla completa, `Esc` salir, `Q` cerrar.
- Reconexión automática de la cámara.

## Instalar

```sh
./install.sh
```

Crea un entorno virtual en `~/.local/share/MicroView` y un lanzador
`microview-python` en `~/.local/bin`.

## Ejecutar sin instalar

```sh
python3 -m venv .venv
.venv/bin/pip install -r requirements.txt
.venv/bin/python microview.py
```

## Licencia

MIT.
