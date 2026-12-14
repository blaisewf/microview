#!/usr/bin/env python3
"""MicroView — visor mínimo a pantalla completa para microscopios USB (V4L2).

- Arranca a pantalla completa con la resolución máxima de la cámara.
- Ctrl + rueda: zoom centrado en el cursor.
- Arrastrar con el botón izquierdo: mover la imagen ampliada.
- Doble clic: restablecer zoom.  F11: pantalla completa.  Esc: salir.  Q: cerrar.
"""

from __future__ import annotations

import os
import re
import sys
import time
from pathlib import Path

import cv2
from PySide6.QtCore import QMutex, QPointF, QRectF, Qt, QThread, QTimer, Signal

# El pool de hilos de OpenCV se queda girando y consume CPU sin necesidad:
# para 640×480 la conversión es más rápida en un solo hilo.
cv2.setNumThreads(1)
from PySide6.QtGui import QColor, QFont, QImage, QKeySequence, QPainter, QShortcut
from PySide6.QtWidgets import QApplication, QWidget

MAX_ZOOM = 8.0


def list_capture_devices() -> list[str]:
    return [str(p) for p in sorted(Path("/dev").glob("video*"))]


def max_resolution(device: str) -> tuple[int, int]:
    sizes: set[tuple[int, int]] = set()
    try:
        import subprocess

        out = subprocess.run(
            ["v4l2-ctl", "-d", device, "--list-formats-ext"],
            capture_output=True,
            text=True,
            timeout=4,
        ).stdout
        for m in re.finditer(r"Size:\s+Discrete\s+(\d+)x(\d+)", out):
            sizes.add((int(m.group(1)), int(m.group(2))))
    except Exception:
        pass
    if not sizes:
        return (640, 480)
    return max(sizes, key=lambda s: s[0] * s[1])


def pick_camera() -> tuple[str | None, tuple[int, int]]:
    """Primer /dev/video* que entregue imagen, probando la resolución máxima."""
    for dev in list_capture_devices():
        w, h = max_resolution(dev)
        idx = int(re.sub(r"\D", "", dev) or 0)
        cap = cv2.VideoCapture(idx, cv2.CAP_V4L2)
        if not cap.isOpened():
            cap.release()
            continue
        cap.set(cv2.CAP_PROP_FOURCC, cv2.VideoWriter_fourcc(*"YUYV"))
        cap.set(cv2.CAP_PROP_FRAME_WIDTH, w)
        cap.set(cv2.CAP_PROP_FRAME_HEIGHT, h)
        cap.set(cv2.CAP_PROP_FPS, 30)
        ok, _ = cap.read()
        cap.release()
        if ok:
            return dev, (w, h)
    return None, (640, 480)


class CameraThread(QThread):
    frame_ready = Signal(object)
    opened = Signal(int, int)

    def __init__(self, device: str, width: int, height: int):
        super().__init__()
        self.device = device
        self.width = width
        self.height = height
        self._running = True
        self._mutex = QMutex()

    def stop(self) -> None:
        self._running = False

    def _open(self):
        idx = int(re.sub(r"\D", "", self.device) or 0)
        cap = cv2.VideoCapture(idx, cv2.CAP_V4L2)
        # YUYV es el formato sin compresión: máxima calidad del sensor.
        cap.set(cv2.CAP_PROP_FOURCC, cv2.VideoWriter_fourcc(*"YUYV"))
        cap.set(cv2.CAP_PROP_FRAME_WIDTH, self.width)
        cap.set(cv2.CAP_PROP_FRAME_HEIGHT, self.height)
        cap.set(cv2.CAP_PROP_FPS, 30)
        cap.set(cv2.CAP_PROP_BUFFERSIZE, 1)
        return cap

    def run(self) -> None:
        cap = self._open()
        while self._running:
            ok, frame = cap.read()
            if not ok:
                cap.release()
                time.sleep(0.7)
                if not self._running:
                    break
                cap = self._open()
                continue
            self.frame_ready.emit(frame)
        cap.release()


class Viewer(QWidget):
    def __init__(self, device: str, size: tuple[int, int]):
        super().__init__()
        self.setWindowTitle("MicroView")
        self.setStyleSheet("background:#0b0b0d;")
        self.setMouseTracking(True)
        self.setFocusPolicy(Qt.FocusPolicy.StrongFocus)
        self.setCursor(Qt.CursorShape.BlankCursor)

        self.image: QImage | None = None
        self.video_size = (0, 0)
        self.zoom = 1.0
        self.pan = QPointF(0, 0)
        self._pan_start: QPointF | None = None
        self._pan_origin = QPointF(0, 0)
        self._hint_until = time.time() + 6.0
        self._show_info = False
        self._fps = 0.0
        self._frames = 0
        self._last_fps = time.time()
        self._debug = bool(os.environ.get("MICROVIEW_DEBUG"))
        self._t_convert = 0.0
        self._t_paint = 0.0
        self._n_convert = 0
        self._n_paint = 0
        self._cursor_timer = QTimer(self)
        self._cursor_timer.setSingleShot(True)
        self._cursor_timer.timeout.connect(self._hide_cursor)

        if self._debug:
            self._dbg_timer = QTimer(self)
            self._dbg_timer.timeout.connect(self._report_debug)
            self._dbg_timer.start(2000)

        self.thread = CameraThread(device, *size)
        self.thread.frame_ready.connect(self.on_frame)
        self.thread.start()

        self.hint_timer = QTimer(self)
        self.hint_timer.timeout.connect(self.update)
        self.hint_timer.start(250)

    # --- imagen --------------------------------------------------------------
    def on_frame(self, frame) -> None:
        t0 = time.perf_counter()
        rgb = cv2.cvtColor(frame, cv2.COLOR_BGR2RGB)
        h, w, _ = rgb.shape
        qimg = QImage(rgb.data, w, h, rgb.strides[0], QImage.Format.Format_RGB888).copy()
        self.image = qimg
        self.video_size = (w, h)
        self._frames += 1
        now = time.time()
        if now - self._last_fps >= 1.0:
            self._fps = self._frames / (now - self._last_fps)
            self._frames = 0
            self._last_fps = now
        self._t_convert += time.perf_counter() - t0
        self._n_convert += 1
        self.update()

    # --- transformación ------------------------------------------------------
    def _fit_scale(self) -> float:
        vw, vh = self.video_size
        if not vw or not vh:
            return 1.0
        return min(self.width() / vw, self.height() / vh)

    def _scale(self) -> float:
        return self._fit_scale() * self.zoom

    def _origin(self) -> tuple[float, float]:
        vw, vh = self.video_size
        s = self._scale()
        return (
            (self.width() - vw * s) / 2 + self.pan.x(),
            (self.height() - vh * s) / 2 + self.pan.y(),
        )

    def _to_video(self, pos: QPointF) -> tuple[float, float]:
        s = self._scale()
        ox, oy = self._origin()
        return (pos.x() - ox) / s, (pos.y() - oy) / s

    def _clamp_pan(self) -> None:
        vw, vh = self.video_size
        s = self._scale()
        tw, th = vw * s, vh * s
        if tw <= self.width():
            self.pan.setX(0)
        else:
            lim = (tw - self.width()) / 2
            self.pan.setX(max(-lim, min(lim, self.pan.x())))
        if th <= self.height():
            self.pan.setY(0)
        else:
            lim = (th - self.height()) / 2
            self.pan.setY(max(-lim, min(lim, self.pan.y())))

    # --- pintura -------------------------------------------------------------
    def paintEvent(self, event) -> None:
        t0 = time.perf_counter()
        p = QPainter(self)
        p.fillRect(self.rect(), QColor(11, 11, 13))
        if self.image is None:
            p.setPen(QColor(150, 160, 170))
            p.setFont(QFont(self.font().family(), 16))
            p.drawText(self.rect(), Qt.AlignmentFlag.AlignCenter, "Conectando con el microscopio…")
            self._t_paint += time.perf_counter() - t0
            self._n_paint += 1
            return

        vw, vh = self.video_size
        s = self._scale()
        ox, oy = self._origin()
        target = QRectF(ox, oy, vw * s, vh * s)
        p.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform, True)
        p.drawImage(target, self.image)

        now = time.time()
        if now < self._hint_until or self._show_info:
            alpha = 230
            if now >= self._hint_until and self._show_info:
                alpha = 200
            p.setPen(QColor(235, 240, 245, alpha))
            p.setFont(QFont(self.font().family(), 11))
            info = f"{vw}×{vh}  ·  {self._fps:.0f} fps  ·  {self.zoom:.2f}×"
            p.drawText(18, 28, info)
            if now < self._hint_until:
                p.setPen(QColor(200, 210, 220, 190))
                p.drawText(
                    18,
                    self.height() - 18,
                    "Ctrl + rueda: zoom en el cursor   ·   Arrastrar: mover   ·   Doble clic: reiniciar   ·   F11 / Esc",
                )

        self._t_paint += time.perf_counter() - t0
        self._n_paint += 1

    # --- interacción ---------------------------------------------------------
    def wheelEvent(self, event) -> None:
        if not (event.modifiers() & Qt.KeyboardModifier.ControlModifier):
            return
        if self.image is None:
            return
        pos = event.position()
        vx, vy = self._to_video(pos)
        factor = 1.15 if event.angleDelta().y() > 0 else 1 / 1.15
        new_zoom = max(1.0, min(MAX_ZOOM, self.zoom * factor))
        if abs(new_zoom - self.zoom) < 1e-6:
            return
        self.zoom = new_zoom
        s = self._scale()
        vw, vh = self.video_size
        # mantener el punto bajo el cursor fijo en pantalla
        self.pan = QPointF(
            pos.x() - vx * s - (self.width() - vw * s) / 2,
            pos.y() - vy * s - (self.height() - vh * s) / 2,
        )
        self._clamp_pan()
        self.update()

    def mousePressEvent(self, event) -> None:
        if event.button() == Qt.MouseButton.LeftButton and self.zoom > 1.0:
            self._pan_start = event.position()
            self._pan_origin = QPointF(self.pan)
            self.setCursor(Qt.CursorShape.ClosedHandCursor)
        else:
            self._show_cursor()

    def mouseMoveEvent(self, event) -> None:
        if self._pan_start is not None:
            self.pan = self._pan_origin + (event.position() - self._pan_start)
            self._clamp_pan()
            self.update()
            return
        self._show_cursor()

    def mouseReleaseEvent(self, event) -> None:
        if self._pan_start is not None:
            self._pan_start = None
            self.setCursor(Qt.CursorShape.ArrowCursor)
            self._cursor_timer.start(1800)

    def mouseDoubleClickEvent(self, event) -> None:
        if event.button() == Qt.MouseButton.LeftButton:
            self.zoom = 1.0
            self.pan = QPointF(0, 0)
            self.update()

    def _show_cursor(self) -> None:
        self.setCursor(Qt.CursorShape.ArrowCursor)
        self._cursor_timer.start(1800)

    def _hide_cursor(self) -> None:
        if self._pan_start is None:
            self.setCursor(Qt.CursorShape.BlankCursor)

    def keyPressEvent(self, event) -> None:
        key = event.key()
        if key == Qt.Key.Key_F11:
            if self.window().isFullScreen():
                self.window().showNormal()
            else:
                self.window().showFullScreen()
        elif key == Qt.Key.Key_Escape:
            if self.window().isFullScreen():
                self.window().showNormal()
            else:
                self.window().close()
        elif key == Qt.Key.Key_Q:
            self.window().close()
        elif key == Qt.Key.Key_H:
            self._show_info = not self._show_info
            self.update()
        elif key == Qt.Key.Key_0:
            self.zoom = 1.0
            self.pan = QPointF(0, 0)
            self.update()

    def _report_debug(self) -> None:
        conv = (self._t_convert / self._n_convert * 1000) if self._n_convert else 0.0
        paint = (self._t_paint / self._n_paint * 1000) if self._n_paint else 0.0
        print(
            f"[dbg] fps={self._fps:.1f}  frames={self._n_convert / 2:.1f}/s  conv={conv:.2f} ms"
            f"  paints={self._n_paint / 2:.1f}/s  paint={paint:.2f} ms",
            file=sys.stderr,
            flush=True,
        )
        self._t_convert = self._t_paint = 0.0
        self._n_convert = self._n_paint = 0

    def closeEvent(self, event) -> None:
        self.thread.stop()
        self.thread.wait(2500)
        event.accept()


def main() -> int:
    app = QApplication(sys.argv)
    app.setApplicationName("MicroView")
    device, size = pick_camera()
    win = Viewer(device or "/dev/video0", size)
    win.setWindowTitle("MicroView")
    win.resize(1280, 820)
    if os.environ.get("MICROVIEW_WINDOWED"):
        win.show()
    else:
        win.showFullScreen()
    return app.exec()


if __name__ == "__main__":
    sys.exit(main())
