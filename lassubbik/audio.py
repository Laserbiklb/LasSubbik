"""Звук: распаковка в служебные файлы, форма волны, сведение дорожек и воспроизведение.

Звук каждого исходника один раз распаковывается в папку cache/audio (около 10 МБ на минуту).
Из этих файлов рисуется волна на таймлайне и играет звук — и при воспроизведении, и при перемотке.
"""
from __future__ import annotations

import hashlib
import os

import numpy as np
from PySide6.QtCore import QElapsedTimer, QObject, QTimer
from PySide6.QtMultimedia import QAudioFormat, QAudioSink, QMediaDevices

from .paths import APP_DIR
from .project import Project

RATE = 44100
FRAME_BYTES = 4               # 2 канала по 16 бит
PEAK_BLOCK = 1024             # одна точка волны на столько отсчётов (~23 мс)
PEAK_MS = PEAK_BLOCK / RATE * 1000.0
CACHE_DIR = os.path.join(APP_DIR, "cache", "audio")
AUDIO_EXT = (".mp3", ".wav", ".m4a", ".aac", ".flac", ".ogg", ".opus", ".wma")


def is_audio(path: str) -> bool:
    return path.lower().endswith(AUDIO_EXT)


def ms_to_samples(ms: float) -> int:
    return int(ms * RATE // 1000)


def cache_paths(path: str) -> tuple[str, str]:
    try:
        st = os.stat(path)
        key = f"{os.path.abspath(path)}|{st.st_size}|{int(st.st_mtime)}"
    except OSError:
        key = os.path.abspath(path)
    name = hashlib.sha1(key.encode("utf-8")).hexdigest()[:20]
    return os.path.join(CACHE_DIR, name + ".pcm"), os.path.join(CACHE_DIR, name + ".peaks.npy")


def is_cached(path: str) -> bool:
    files = cache_paths(path)
    if not all(os.path.exists(p) for p in files):
        return False
    from .paths import mark_used
    for p in files:                         # звук этого ролика нужен — не даём автоочистке счесть его давним
        mark_used(p)
    return True


def build_cache(report, paths: list[str]) -> list[str]:
    """Фоновая задача: распаковывает звук файлов, у которых ещё нет служебной копии."""
    import av

    os.makedirs(CACHE_DIR, exist_ok=True)
    todo = [p for p in dict.fromkeys(paths) if os.path.exists(p) and not is_cached(p)]
    for n, path in enumerate(todo):
        pcm_path, peaks_path = cache_paths(path)
        base, share = n / len(todo) * 100, 100 / len(todo)
        name = os.path.basename(path)
        report(int(base), f"Готовлю звук · {name}")
        tmp = pcm_path + ".tmp"
        written = 0
        with av.open(path) as container, open(tmp, "wb") as out:
            if container.streams.audio:
                stream = container.streams.audio[0]
                total = (container.duration or 0) / 1_000_000 or 1.0
                resampler = av.AudioResampler(format="s16", layout="stereo", rate=RATE)
                first = True

                def write(frames) -> None:
                    nonlocal written
                    for f in frames:
                        data = f.to_ndarray().reshape(-1, 2)
                        out.write(data.tobytes())
                        written += len(data)

                for i, frame in enumerate(container.decode(stream)):
                    if first and frame.time and 0 < frame.time < 30:   # звук в файле начинается позже видео
                        pad = np.zeros((int(frame.time * RATE), 2), dtype=np.int16)
                        out.write(pad.tobytes())
                        written += len(pad)
                    first = False
                    write(resampler.resample(frame))
                    if i % 200 == 0:
                        report(int(base + min(0.95, (frame.time or 0) / total) * share), f"Готовлю звук · {name}")
                write(resampler.resample(None))
        os.replace(tmp, pcm_path)
        # форма волны: наибольшая громкость в каждом блоке
        peaks = np.zeros(0, dtype=np.uint8)
        if written:
            data = np.memmap(pcm_path, dtype=np.int16, mode="r").reshape(-1, 2)
            parts = []
            step = PEAK_BLOCK * 2000
            for start in range(0, len(data), step):
                chunk = np.abs(data[start:start + step].astype(np.int32)).max(axis=1)
                pad = (-len(chunk)) % PEAK_BLOCK
                if pad:
                    chunk = np.concatenate([chunk, np.zeros(pad, dtype=chunk.dtype)])
                parts.append((chunk.reshape(-1, PEAK_BLOCK).max(axis=1) >> 7).astype(np.uint8))
            peaks = np.concatenate(parts)
            del data
        np.save(peaks_path + ".tmp.npy", peaks)
        os.replace(peaks_path + ".tmp.npy", peaks_path)
    report(100, "Готово")
    return todo


class AudioCache:
    """Доступ к распакованному звуку и волнам. Файлы открываются по требованию и не грузятся в память целиком."""

    def __init__(self) -> None:
        self._pcm: dict[str, np.ndarray | None] = {}
        self._peaks: dict[str, np.ndarray | None] = {}

    def forget(self) -> None:
        self._pcm.clear()
        self._peaks.clear()

    def pcm(self, path: str) -> np.ndarray | None:
        if path not in self._pcm:
            data = None
            pcm_path = cache_paths(path)[0]
            try:
                if os.path.getsize(pcm_path) >= FRAME_BYTES:
                    data = np.memmap(pcm_path, dtype=np.int16, mode="r").reshape(-1, 2)
            except OSError:
                return None                  # ещё не распакован — спросим снова позже
            self._pcm[path] = data
        return self._pcm[path]

    def peaks(self, path: str) -> np.ndarray | None:
        if path not in self._peaks:
            try:
                self._peaks[path] = np.load(cache_paths(path)[1])
            except (OSError, ValueError):
                return None
        return self._peaks[path]

    def has_sound(self, path: str) -> bool:
        return self.pcm(path) is not None


def mix(project: Project, cache: AudioCache, pos: int, count: int) -> np.ndarray:
    """Сводит все звуковые клипы в отрезок [pos, pos + count) отсчётов времени таймлайна."""
    out = np.zeros((count, 2), dtype=np.int32)
    for clip in project.audible_clips:
        start = ms_to_samples(clip.start)
        end = start + ms_to_samples(clip.duration)
        a, b = max(pos, start), min(pos + count, end)
        if a >= b:
            continue
        data = cache.pcm(clip.path)
        if data is None:
            continue
        src = ms_to_samples(clip.src_in) + (a - start)
        piece = data[src: src + (b - a)]
        if len(piece):
            out[a - pos: a - pos + len(piece)] += piece
    return np.clip(out, -32768, 32767).astype(np.int16)


class AudioEngine(QObject):
    """Играет сведённый звук. Время берёт у транспорта и подстраивается, если разошлось с картинкой."""

    DRIFT_MS = 250
    GRACE_MS = 1000              # первую секунду устройство разгоняется — не поправляем
    SCRUB_MS = 70

    def __init__(self, project: Project, cache: AudioCache, get_time, parent=None) -> None:
        super().__init__(parent)
        self.project, self.cache, self.get_time = project, cache, get_time
        self.playing = False
        self.pos = 0                 # до какого отсчёта таймлайна звук уже отдан устройству
        self._drift_ticks = 0
        self._started = QElapsedTimer()
        self._started.start()
        self.sink: QAudioSink | None = None
        self.io = None
        self.volume = 1.0
        self.rate = 1.0              # скорость предпросмотра; звук на другой скорости — без изменения тона
        from .timestretch import Stretcher
        self.stretch = Stretcher(lambda pos, count: mix(self.project, self.cache, pos, count))
        self.device_id = b""
        self._open_device()
        # Наушники вставили или вынули — Windows переключает звук на другое устройство. Идём за ним:
        # слушаем сообщение об изменении списка устройств и на всякий случай раз в 2 секунды сверяем,
        # какое устройство сейчас главное.
        self._devices = QMediaDevices(self)
        self._devices.audioOutputsChanged.connect(self._check_device)
        self._device_timer = QTimer(self)
        self._device_timer.setInterval(2000)
        self._device_timer.timeout.connect(self._check_device)
        self._device_timer.start()
        self.timer = QTimer(self)
        self.timer.setInterval(20)
        self.timer.timeout.connect(self._feed)
        # Запуск звукового устройства занимает заметное время. Держим его включённым заранее,
        # чтобы первая перемотка и начало воспроизведения не подвисали.
        QTimer.singleShot(0, self._warm_up)

    def _open_device(self) -> None:
        """Открывает главное звуковое устройство системы (то, что выбрано в Windows сейчас)."""
        try:
            device = QMediaDevices.defaultAudioOutput()
            self.device_id = bytes(device.id()) if not device.isNull() else b""
            if not device.isNull():
                fmt = QAudioFormat()
                fmt.setSampleRate(RATE)
                fmt.setChannelCount(2)
                fmt.setSampleFormat(QAudioFormat.SampleFormat.Int16)
                self.sink = QAudioSink(device, fmt, self)
                self.sink.setBufferSize(int(RATE * FRAME_BYTES * 0.2))
                self.sink.setVolume(self.volume)
        except Exception:  # noqa: BLE001 — без звукового устройства программа просто работает молча
            self.sink = None

    def _check_device(self) -> None:
        """Главное устройство вывода сменилось — переоткрываем звук на новом, не останавливая воспроизведение."""
        try:
            device = QMediaDevices.defaultAudioOutput()
        except Exception:  # noqa: BLE001
            return
        now = bytes(device.id()) if not device.isNull() else b""
        if now == self.device_id:
            return
        playing = self.playing
        if self.sink:
            self.sink.stop()
            self.sink.deleteLater()
        self.sink, self.io = None, None
        self._open_device()
        if self.sink:
            self.io = self.sink.start()
            if playing:
                self._restart(self.get_time())
                self._feed()

    def _warm_up(self) -> None:
        if self.sink and self.io is None:
            self.io = self.sink.start()

    def set_volume(self, percent: int) -> None:
        self.volume = max(0, min(100, percent)) / 100.0
        if self.sink:
            self.sink.setVolume(self.volume)

    def set_rate(self, rate: float) -> None:
        self.rate = float(rate)
        if self.playing:
            self._restart(self.get_time())

    def _restart(self, t_ms: int) -> None:
        self.pos = ms_to_samples(t_ms)
        self.stretch.reset(self.pos)
        self._drift_ticks = 0
        self._started.restart()
        if self.sink and (self.io is None or self._buffered() > 0):   # устройство уже ждёт пустым — не трогаем
            self.sink.stop()
            self.io = self.sink.start()

    def start(self, t_ms: int) -> None:
        self.playing = True
        self._restart(t_ms)
        self._feed()
        self.timer.start()

    def stop(self) -> None:
        self.playing = False
        self.timer.stop()
        if self.sink:
            self.sink.stop()                 # обрывает звук сразу
            self.io = self.sink.start()      # и снова ждёт наготове
        else:
            self.io = None

    def _buffered(self) -> int:
        return max(0, self.sink.bufferSize() - self.sink.bytesFree()) // FRAME_BYTES

    def _feed(self) -> None:
        if not self.playing or not self.sink or self.io is None:
            return
        # Звук никогда не отматывается назад — именно это давало повтор начала после «Пуска».
        # Если он отстал от часов (звуковое устройство задумалось), пропускаем кусок вперёд.
        stretched = abs(self.rate - 1.0) > 1e-3
        if stretched:                    # на другой скорости: где в звуке таймлайна сейчас то, что слышно
            self.pos = int(self.stretch.pos - (self.stretch.queued() + self._buffered()) * self.rate)
        if self._started.elapsed() > self.GRACE_MS:
            heard = self.pos - (0 if stretched else self._buffered())
            behind_ms = (ms_to_samples(self.get_time()) - heard) * 1000.0 / RATE
            if behind_ms > self.DRIFT_MS:
                self._drift_ticks += 1
                if self._drift_ticks >= 3:
                    self.pos += ms_to_samples(behind_ms)
                    if stretched:
                        self.stretch.reset(self.pos)
                    self._drift_ticks = 0
            else:
                self._drift_ticks = 0
        count = min(self.sink.bytesFree() // FRAME_BYTES, RATE // 10)
        if count > 0:
            if stretched:
                self.io.write(self.stretch.read(count, self.rate).tobytes())
            else:
                self.io.write(mix(self.project, self.cache, self.pos, count).tobytes())
                self.pos += count

    def scrub(self, t_ms: int) -> None:
        """Короткий отрывок звука в месте, куда перемотали (как в Premiere)."""
        if self.playing or not self.sink:
            return
        if self.io is None:
            self.io = self.sink.start()
        count = ms_to_samples(self.SCRUB_MS)
        if self._buffered() > count // 2 or self.sink.bytesFree() // FRAME_BYTES < count:
            return
        piece = mix(self.project, self.cache, ms_to_samples(t_ms), count).astype(np.float32)
        fade = min(220, count // 4)
        ramp = np.linspace(0.0, 1.0, fade, dtype=np.float32)[:, None]
        piece[:fade] *= ramp
        piece[-fade:] *= ramp[::-1]
        self.io.write(piece.astype(np.int16).tobytes())
