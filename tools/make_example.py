#!/usr/bin/env python3
"""Write examples/strata-demo.vcv, a demo patch for Strata.

Uses only Strata, Rack's Core audio module and VCV Fundamental (free).

    python3 tools/make_example.py

A Rack 2 patch is a zstd-compressed tar holding patch.json. If the Python
'zstandard' package is missing, the script writes plain JSON instead, which
Rack 2 also opens.

The patch:
- An LFO square wave at 4 Hz clocks Strata channel 1. Channels 2 and 3 pick
  the clock up through Strata's normalling.
- Channel 1 (red) runs at half speed through all 8 steps: a bass line.
  Quantised to C minor pentatonic, it plays VCO 1 through VCF 1.
- Channel 2 (green) ping-pongs over steps 3-7: a lead line on VCO 2.
- Channel 3 (blue) picks random steps at quarter speed and moves the
  cutoff of VCF 1.
- Step 4 is muted (no gate) and step 7 is skipped.
- Both voices go through VC Mixer (the ADSRs drive its CV inputs) and a
  clock-synced delay to the audio interface.
"""

import io
import json
import os
import tarfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "examples", "strata-demo.vcv")

FUND = "Fundamental"
FUND_VER = "2.0.0"

modules = []
cables = []


def module(mid, plugin, model, version, pos, params=None, data=None):
    m = {
        "id": mid,
        "plugin": plugin,
        "model": model,
        "version": version,
        "params": [{"id": k, "value": v} for k, v in sorted((params or {}).items())],
        "pos": list(pos),
    }
    if data is not None:
        m["data"] = data
    modules.append(m)
    return mid


def cable(out_mod, out_id, in_mod, in_id, color):
    cables.append({
        "id": len(cables) + 1,
        "outputModuleId": out_mod,
        "outputId": out_id,
        "inputModuleId": in_mod,
        "inputId": in_id,
        "color": color,
    })


# ---- Strata ids (src/Strata.cpp) ----
STEP, STEP_MODE, START, LENGTH, CLKDIV, RND, DIR, OUT_LVL, CLKMODE, LENRANGE = 0, 8, 16, 19, 22, 25, 28, 31, 34, 37
IN_CLK, IN_START, IN_LENGTH, IN_SCALE, IN_RESET, IN_DIR, IN_RND, IN_DIV = 0, 3, 6, 9, 12, 15, 18, 21
OUT_CV, OUT_GATE = 0, 3
MUTE, SKIP, ON = 0, 1, 2
FWD, PINGPONG, REV = 0, 1, 2


def ratio(r):
    """CLK DIV knob value: r < 0 divides by 1 - r, r > 0 multiplies by 1 + r."""
    return r / 7.0


# Step voltages (0-5 V range), chosen to give a pentatonic contour after quantising.
step_values = [0.0, 0.3, 0.55, 0.2, 0.8, 0.45, 0.7, 0.35]
step_modes = [ON, ON, ON, MUTE, ON, ON, SKIP, ON]

strata_params = {}
for i in range(8):
    strata_params[STEP + i] = step_values[i]
    strata_params[STEP_MODE + i] = step_modes[i]
for c, (start, length, div, rnd, direction, level) in enumerate([
    (0, 7, ratio(-1), 0, FWD, 0.4),        # ch 1: steps 1-8, /2, forward
    (2, 4, ratio(0), 0, PINGPONG, 0.5),    # ch 2: steps 3-7, x1, ping-pong
    (4, 3, ratio(-3), 1, FWD, 0.6),        # ch 3: steps 5-8, /4, random
]):
    strata_params[START + c] = start
    strata_params[LENGTH + c] = length
    strata_params[CLKDIV + c] = div
    strata_params[RND + c] = rnd
    strata_params[DIR + c] = direction
    strata_params[OUT_LVL + c] = level
    strata_params[CLKMODE + c] = 0
    strata_params[LENRANGE + c] = 0

C_MINOR_PENTATONIC = [i in (0, 3, 5, 7, 10) for i in range(12)]

# ---- Row 0 ----
LFO = module(1, FUND, "LFO", FUND_VER, (0, 0), {2: 2.0})  # FREQ: 2^2 = 4 Hz, unipolar
STRATA = module(2, "Nobots", "Strata", "2.0.0", (9, 0), strata_params, {"voltageRange": 0})
SCOPE = module(3, FUND, "Scope", FUND_VER, (47, 0), {0: 2.0, 2: 2.0})
AUDIO = module(4, "Core", "AudioInterface2", "2.0.0", (60, 0), {0: 0.8})

# ---- Row 1 ----
QA = module(10, FUND, "Quantizer", FUND_VER, (0, 1), {}, {"enabledNotes": C_MINOR_PENTATONIC})
VCO_A = module(11, FUND, "VCO", FUND_VER, (3, 1), {2: -24.0})  # C2
VCF_A = module(12, FUND, "VCF", FUND_VER, (12, 1), {0: 0.42, 2: 0.45, 3: 0.45})
ENV_A = module(13, FUND, "ADSR", FUND_VER, (19, 1), {0: 0.1, 1: 0.45, 2: 0.25, 3: 0.4})
QB = module(14, FUND, "Quantizer", FUND_VER, (28, 1), {}, {"enabledNotes": C_MINOR_PENTATONIC})
VCO_B = module(15, FUND, "VCO", FUND_VER, (31, 1), {2: 0.0, 5: 0.3})  # C4
ENV_B = module(16, FUND, "ADSR", FUND_VER, (40, 1), {0: 0.05, 1: 0.35, 2: 0.15, 3: 0.4})
MIXER = module(17, FUND, "VCMixer", FUND_VER, (49, 1), {0: 0.8, 1: 0.9, 2: 0.55})
DELAY = module(18, FUND, "Delay", FUND_VER, (58, 1), {1: 0.45, 2: 0.4, 3: 0.3})

RED, GREEN, BLUE, YELLOW, WHITE = "#f3374b", "#00b56e", "#3695ef", "#f9b130", "#c9c9c9"

# Clock (LFO outputs: SIN 0, TRI 1, SAW 2, SQR 3)
cable(LFO, 3, STRATA, IN_CLK + 0, YELLOW)
cable(LFO, 3, DELAY, 5, YELLOW)  # Delay CLOCK input syncs delay time

# Channel 1: bass
cable(STRATA, OUT_CV + 0, QA, 0, RED)
cable(QA, 0, VCO_A, 0, RED)              # VCO PITCH
cable(VCO_A, 2, VCF_A, 3, WHITE)         # SAW -> VCF IN
cable(VCF_A, 0, MIXER, 1, WHITE)         # LPF -> mixer ch 1
cable(STRATA, OUT_GATE + 0, ENV_A, 4, RED)   # ADSR GATE
cable(ENV_A, 0, MIXER, 5, RED)           # envelope -> mixer ch 1 CV

# Channel 2: lead
cable(STRATA, OUT_CV + 1, QB, 0, GREEN)
cable(QB, 0, VCO_B, 0, GREEN)
cable(VCO_B, 3, MIXER, 2, WHITE)         # SQR -> mixer ch 2
cable(STRATA, OUT_GATE + 1, ENV_B, 4, GREEN)
cable(ENV_B, 0, MIXER, 6, GREEN)         # envelope -> mixer ch 2 CV

# Channel 3: filter movement
cable(STRATA, OUT_CV + 2, VCF_A, 0, BLUE)    # VCF FREQ CV

# Output
cable(MIXER, 0, DELAY, 4, WHITE)         # mix -> delay IN
cable(DELAY, 0, AUDIO, 0, WHITE)
cable(DELAY, 0, AUDIO, 1, WHITE)

# Scope: channel 1 and channel 2 CV
cable(STRATA, OUT_CV + 0, SCOPE, 0, RED)
cable(STRATA, OUT_CV + 1, SCOPE, 1, GREEN)

patch = {
    "version": "2.6.4",
    "zoom": 1.0,
    "gridOffset": [0.0, 0.0],
    "modules": modules,
    "cables": cables,
}


def main():
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    body = json.dumps(patch, indent=2).encode()
    try:
        import zstandard
    except ImportError:
        with open(OUT, "wb") as fh:
            fh.write(body)
        print("wrote", OUT, "(plain JSON; install 'zstandard' for the Rack 2 archive format)")
        return
    buf = io.BytesIO()
    with tarfile.open(fileobj=buf, mode="w", format=tarfile.USTAR_FORMAT) as tar:
        info = tarfile.TarInfo("patch.json")
        info.size = len(body)
        info.mode = 0o644
        tar.addfile(info, io.BytesIO(body))
    with open(OUT, "wb") as fh:
        fh.write(zstandard.ZstdCompressor(level=19).compress(buf.getvalue()))
    print("wrote", OUT)


if __name__ == "__main__":
    main()
