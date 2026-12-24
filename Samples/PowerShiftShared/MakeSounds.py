"""Render the original Power Shift effects. Run with Python 3, no dependencies."""
from array import array
from math import cos, exp, log10, sin, sqrt, tanh, tau
from pathlib import Path
from random import Random
import sys
import wave

RATE = 44100
OUT = Path(__file__).resolve().parent / "Audio"


class Cue:
    def __init__(self, name, duration):
        self.name = name
        self.data = [0.0] * round(RATE * duration)
        self.random = Random(name)

    def layer(self, start, length, level, attack, decay, release=0.025):
        """Smooth edges even on very short metal transients."""
        first = round(start * RATE)
        count = round(length * RATE)
        assert first + count <= len(self.data)
        for i in range(count):
            t = i / RATE
            edge = min(1, t / attack, (length - t) / release)
            gain = edge * edge * (3 - 2 * edge)
            yield first + i, t, level * gain * exp(-decay * t)

    def tone(self, start, length, level, hz, end_hz=None, *, attack=.002, decay=12,
             release=.025, wobble=0):
        # Integrate a curved pitch ramp. A small amount of gear flutter on the motor
        # keeps its upper harmonics distinct from the clean indicator sounds.
        delta = 0 if end_hz is None else end_hz - hz
        phase = 0
        for i, t, gain in self.layer(start, length, level, attack, decay, release):
            ramp = 1 - (1 - t / length) ** 3
            phase += tau / RATE * (hz + delta * ramp) * (1 + wobble * sin(97 * t))
            self.data[i] += gain * sin(phase)

    def air(self, start, length, level, hz, q, *, attack=.003, decay=12, release=.025):
        # White noise through a constant-peak-gain bandpass biquad.
        w = tau * hz / RATE
        alpha = sin(w) / (2 * q)
        b = alpha / (1 + alpha)
        a1, a2 = 2 * cos(w) / (1 + alpha), (alpha - 1) / (1 + alpha)
        x1 = x2 = y1 = y2 = 0.0
        for i, _, gain in self.layer(start, length, level, attack, decay, release):
            x = 2 * self.random.random() - 1
            y = b * (x - x2) + a1 * y1 + a2 * y2
            self.data[i] += gain * y
            x1, x2, y1, y2 = x, x1, y, y1

    def hit(self, at, level, hz):
        # Recoil of a spring latch, then short inharmonic steel resonances.
        self.tone(at, .105, level * .57, hz * 1.85, hz, decay=34)
        for ratio, amplitude, decay in ((1.0, .35, 23), (2.61, .2, 32),
                                         (4.19, .12, 49), (6.8, .06, 61)):
            self.tone(at, .155, level * amplitude, hz * ratio, decay=decay, attack=.0008)
        self.air(at, .054, level * .82, 2150, .7, attack=.0007, decay=93)
        self.air(at, .112, level * .51, 490, .85, decay=31)

    def bell(self, at, hz, level, length):
        for ratio, amplitude, damping in ((1, 1, 4.1), (2.003, .16, 6.8),
                                           (3.015, .05, 9), (4.39, .022, 14)):
            self.tone(at, length, level * amplitude, hz * ratio,
                      attack=.009, decay=damping / length, release=.04)

    def write(self, peak_db):
        # Early reflections from the test cell. Filter before the reflections so
        # the ambient layer remains quieter and darker than the dry transient.
        dark = []
        low = dc = 0
        for x in self.data:
            low += .205 * (x - low)
            dark.append(low)
        master = []
        for i, dry in enumerate(self.data):
            wet = sum(g * dark[i - j] for j, g in
                      ((581, .17), (1109, -.12), (1693, .09), (2617, .054), (4091, .03))
                      if i >= j)
            x = dry + wet
            dc += .0045 * (x - dc)
            fade = min(1, (len(self.data) - i - 1) / (RATE * .032))
            master.append(tanh((x - dc) * 1.16) * fade)
        scale = 32767 * 10 ** (peak_db / 20) / max(map(abs, master))
        pcm = array('h', (round(scale * v) for v in master))
        if sys.byteorder == "big":
            pcm.byteswap()
        path = OUT / (self.name + ".wav")
        with wave.open(str(path), "wb") as f:
            f.setparams((1, 2, RATE, len(master), "NONE", "not compressed"))
            f.writeframes(pcm.tobytes())
        verify(path, len(master), peak_db)


def verify(path, count, target):
    with wave.open(str(path), "rb") as f:
        assert f.getparams()[:4] == (1, 2, RATE, count)
        pcm = array('h', f.readframes(count))
    if sys.byteorder == "big":
        pcm.byteswap()
    peak = 20 * log10(max(map(abs, pcm)) / 32768)
    rms = 20 * log10(sqrt(sum(v * v for v in pcm) / count) / 32768)
    assert abs(peak - target) < .01 and pcm[0] == pcm[-1] == 0
    print(f"{path.name:14s} {count/RATE:.3f} s   peak {peak:5.1f}   rms {rms:5.1f} dBFS")


def gate(up):
    c = Cue("GateUp" if up else "GateDown", .83)
    c.hit(.000, .48 if up else .31, 178 if up else 141)
    c.air(.014, .186, .37, 2360, .89, decay=17)
    c.air(.012, .515, .81, 275, .72, attack=.085, decay=.18, release=.11)
    c.air(.037, .473, .24, 1420, 1.18, attack=.09, decay=.66, release=.125)
    start, end = (63, 118) if up else (112, 59)
    for ratio, amp in ((1, .132), (2, .103), (3.03, .05), (6.02, .024)):
        c.tone(.022, .503, amp, ratio * start, ratio * end,
               attack=.09, decay=.15, release=.103, wobble=.012)
    if up:
        c.bell(.038, 659.26, .082, .215)
    c.hit(.497, .43 if up else .74, 119 if up else 88)
    c.hit(.526, .18 if up else .25, 238 if up else 184)
    c.tone(.501, .218, .18 if up else .31, 96, 62, decay=15)
    c.write(-9 if up else -8)


def switch():
    c = Cue("Switch", .43)
    c.hit(0, .40, 374)
    c.hit(.029, .70, 218)
    c.bell(.038, 659.26, .225, .18)
    c.bell(.102, 987.77, .144, .24)
    c.write(-11)


def plate(on):
    c = Cue("PlateOn" if on else "PlateOff", .46)
    c.air(0, .145, .50, 715, .96, decay=13)
    c.tone(.003, .119, .26, 181 if on else 87, 73 if on else 163, decay=7)
    c.hit(.015, .59 if on else .33, 112 if on else 173)
    c.hit(.067, .39 if on else .48, 176 if on else 272)
    c.bell(.078, 493.88 if on else 369.99, .135, .23)
    c.bell(.134, 659.26 if on else 246.94, .119, .22)
    c.write(-10 if on else -11)


def grab():
    c = Cue("Grab", .35)
    c.air(.000, .173, .59, 840, .94, attack=.048, decay=7)
    c.tone(.001, .157, .19, 121, 329.63, attack=.023, decay=5, release=.047)
    c.hit(.083, .47, 308)
    c.hit(.099, .32, 187)
    c.write(-12)


def land():
    c = Cue("Land", .49)
    c.tone(0, .24, .63, 99, 52, attack=.003, decay=19)
    c.air(0, .19, .89, 170, .59, decay=16)
    c.hit(.002, .71, 128)
    c.hit(.023, .28, 216)
    c.hit(.093, .12, 134)
    c.write(-9)


def complete():
    c = Cue("Complete", 1.94)
    # E add9. Reuse the fifth of the switch cue as the high resolving note.
    for at, hz, amp in ((0, 329.63, .28), (.133, 493.88, .23),
                        (.275, 739.99, .20), (.472, 830.61, .17),
                        (.642, 987.77, .175)):
        c.bell(at, hz, amp, 1.15)
    c.tone(.16, 1.554, .103, 164.81, attack=.32, decay=1.4, release=.48)
    c.tone(.31, 1.398, .068, 246.94, attack=.34, decay=1.5, release=.49)
    c.write(-11)


if __name__ == "__main__":
    OUT.mkdir(exist_ok=True)
    gate(True)
    gate(False)
    switch()
    plate(True)
    plate(False)
    grab()
    land()
    complete()
