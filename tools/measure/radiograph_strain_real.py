#!/usr/bin/env python3
"""Stretch between two CT states from the first scan and two radiographs of the later one, on
real photographs: NIST's two printed IN718 bars pulled in steps (https://doi.org/10.18434/mds2-3127,
from a Zeiss Versa). The thought and its simulated trial are in
radiograph_strain.py.

    radiograph_strain_real.py prepare SPECIMEN_FOLDER WORK_FOLDER 10     Specimen_1: 10; Specimen_2: 10, 20 or 30
    radiograph_strain_real.py measure WORK_FOLDER 10,29 [17]    two of the 41 radiographs kept; followed at 17 heights, or 9
    radiograph_strain_real.py nothing WORK_FOLDER 10,29         the loaded scan against its own: 0 is right
    radiograph_strain_real.py known SPECIMEN_FOLDER WORK_FOLDER 0.0005,0      then measure WORK_FOLDER/known 0,1 or 2,3 or 4,5

`prepare` cuts the bar out of both scans, takes 41 radiographs of the loaded one, and finds where
the scanner's axis stood by laying the first scan's shadows on its own radiographs. `measure`
sees nothing of the loaded scan but the two radiographs, as at a visit where no scan is made.
`known` shortens the first scan by a strain, so that its own radiographs show it stretched by as
much; the second number takes other radiographs, so many pictures on.
Nine heights cut the corners of an uneven stretch, seventeen are noisier: 9 for creep.
Needs numpy, scipy, tifffile, olefile, 8 GB and about five minutes for each.
"""
import pathlib, sys, time
from concurrent.futures import ThreadPoolExecutor

import numpy as np
from scipy.ndimage import gaussian_filter, map_coordinates

SCANS = {("Specimen_1", 0): ("0_strain/p1_a_0_strain_recon_Export", "P1_A_0N/p1_a_0N/p1_a_0N"),
         ("Specimen_1", 10): ("10_strain/p1_a_10_strain_recon_Export", "P1_A_194N/p1_a_194N/p1_a_194N"),
         ("Specimen_2", 0): ("0_strain/P2R1_init_Export", "P2R1_0/P2R1_0/P2R1_0")}
SCANS |= {("Specimen_2", n): (f"{n}_strain/P2R1_{n}_Export", f"P2R1_{n}/P2R1_{n}/P2R1_{n}_P2R1_{n}") for n in (10, 20, 30)}
far = 0                                 # from the source to the axis, in voxels
CORNER = (0, 350, 340)                  # of the piece cut out: z, y, x
MIDDLE = (496.0, 504.5 - 350, 490.0 - 340)
KINDS, STEP, HELD = 5, np.array([1, 1, 1, .01, .01]), np.array([.02, .02, .02, .6, .6])
NODES = np.linspace(60, 940, int(sys.argv.pop()) if sys.argv[1:2] in (["measure"], ["nothing"]) and len(sys.argv) == 5 else 9)
                                        # heights: along, y, x, and the change of width in y and x at each
pool = ThreadPoolExecutor(6)


def sharp(a, s):
    return gaussian_filter(a, 0.7) - gaussian_filter(a, s)


def matter(v):
    """The scan with its air taken for nothing: a quarter of the way up to the metal, halos and all."""
    air = np.median(v[::20, :8])
    metal = np.median(v[::20][v[::20] > (air + np.percentile(v[::20], 99.5)) / 2])
    return np.clip(v.astype(np.float32) - (air + 0.25 * (metal - air)), 0, None)


def prepare(folder, work, state):
    global far
    import tifffile
    for k, name in enumerate((0, state)):
        scan = tifffile.imread(folder / f"XCT_data/{SCANS[folder.name, name][0]}.tiff")[:993, 350:670, 340:600]
        np.save(work / f"scan{k}.npy", scan)
        v = matter(scan) if k == 0 else v

    pictures, turn, across, along, far = taken(folder, 0, 21)
    rows = np.arange(300, 700, 2.)

    def off(i):
        return shift(shadow(v, turn[i], (0, 0, 0, 0), None, rows, rows), pictures[i][300:700:2, 300:700:2])

    found = np.array(list(pool.map(off, range(len(turn)))))
    m = np.c_[np.ones_like(turn), np.cos(turn), np.sin(turn)]
    y = found[:, 1] + across
    axis = np.linalg.lstsq(m, y, rcond=None)[0]
    up = float((found[:, 0] + along).mean())
    print("the axis: %.2f px across the detector, %.2f and %.2f in the scan; left over %.2f px across, %.2f along"
          % (*axis, (y - m @ axis).std(), (found[:, 0] + along).std()))
    pictures, turn, across, along, _ = taken(folder, state, 41)
    np.savez(work / "radiographs.npz", pictures=pictures, turn=turn, across=across, along=along, axis=axis, up=up, far=far)


def taken(folder, name, which):
    """So many radiographs spread over a scan, or those nearest the angles given: a list, and how many to go on."""
    import olefile
    raw = olefile.OleFileIO(folder / f"XCT_data/raw_data/{SCANS[folder.name, name][1]}.txrm")
    get = lambda name, kind="<f4": np.frombuffer(raw.openstream(name).read(), kind)
    flat, angles = get("ReferenceData/Image").reshape(1009, 1009), get("ImageInfo/Angles")
    if isinstance(which, int):
        keep = np.linspace(0, len(angles) - 1, which).astype(int)
    else:
        keep = [int(np.argmin(abs(angles - a))) + which[1] for a in which[0]]
    pictures = np.float32([-np.log(get(f"ImageData{i // 100 + 1}/Image{i + 1}", "<u2").reshape(1009, 1009) / flat) for i in keep])
    return pictures, np.radians(-angles[keep]), get("Alignment/X-Shifts")[keep], get("Alignment/Y-Shifts")[keep], \
        -1000 * get("ImageInfo/StoRADistance")[0] / get("ImageInfo/PixelSize")[0]


def known(folder, work, strain, on):
    to, d, v = work / "known", np.load(work / "radiographs.npz"), np.load(work / "scan0.npy").astype(np.float32)
    to.mkdir(exist_ok=True)
    if strain:
        out = np.empty_like(v)
        for z in range(len(v)):
            s = 496 + (z - 496) * (1 + strain)
            k, f = int(s // 1), s % 1
            c = (-f * (1 - f) ** 2 / 2, (2 - 5 * f * f + 3 * f ** 3) / 2, f * (1 + 4 * f - 3 * f * f) / 2, -f * f * (1 - f) / 2)
            out[z] = sum(q * v[min(max(k + j - 1, 0), len(v) - 1)] for j, q in enumerate(c))
        v = np.clip(out, 0, 65535).round()
    np.save(to / "scan0.npy", v.astype(np.uint16))
    pictures, turn, across, along, _ = taken(folder, 0, ((-48, 44, -80, 12, -15, 77), on))
    np.savez(to / "radiographs.npz", pictures=pictures, turn=turn, across=across, along=along, axis=d["axis"], up=d["up"], far=d["far"])


def shift(a, b):
    a, b = sharp(a, 12), sharp(b, 12)
    f = np.fft.irfft2(np.fft.rfft2(b - b.mean()) * np.conj(np.fft.rfft2(a - a.mean())), a.shape)
    k, out = np.unravel_index(f.argmax(), f.shape), []
    for ax in (0, 1):
        q = [f[tuple((k[j] + (e if j == ax else 0)) % f.shape[j] for j in (0, 1))] for e in (-1, 0, 1)]
        p, n = k[ax] + (q[0] - q[2]) / (2 * (q[0] - 2 * q[1] + q[2])), f.shape[ax]
        out.append(2 * (p if p < n / 2 else p - n))
    return out


def shadow(v, turn, place, change, rows, cols, lean=None):
    """The shadow of `v`; `place` is what is added across and along the detector, and the axis in the scan."""
    u0, w0, ax, ay = place
    s, w, u = np.meshgrid(np.arange(-120, 120, 3.), rows - 504 - w0, cols - 504 - u0, indexing="ij")
    m, a, b = 1 + s / far, np.cos(turn), np.sin(turn)
    # ⚑ The axis belongs in the scan, not in the shadow alone: 10 voxels nearer the source is 0.1 % of false stretch.
    x, y, z = MIDDLE[2] - ax + a * u * m - b * s, MIDDLE[1] - ay + b * u * m + a * s, MIDDLE[0] + w * m
    if change is not None:
        f = [np.interp(z, NODES, q).astype(np.float32) for q in change.reshape(-1, KINDS).T]
        if lean is not None:    # its cross-sections stay square to a bar that bends, so one side is carried further
            f[0] = f[0] - sum((q - g - c) * np.interp(z, NODES, s).astype(np.float32) for q, g, c, s in zip((y, x), f[1:3], lean[0], lean[1:]))
        z, y, x = z - f[0], y - f[1] - f[3] * (y - 150), x - f[2] - f[4] * (x - 125)
    return map_coordinates(v, [z, y, x], order=1, cval=0, prefilter=False).sum(0)


def measure(work, pair, against):
    global far
    begun, k9 = time.time(), len(NODES)
    v = matter(np.load(work / f"scan{against}.npy"))
    d = np.load(work / "radiographs.npz")
    far = float(d["far"])
    rows, cols, tall = np.arange(60, 940, 2.), np.arange(370, 640, 2.), np.arange(-240, 1240, 2.)
    place = lambda i: (d["axis"][0] - d["across"][i], d["up"] - d["along"][i], d["axis"][1], d["axis"][2])
    see = lambda i, p, r=rows: shadow(v, d["turn"][i], place(i), p, r, cols, lean)
    seen = [d["pictures"][i][60:940:2, 370:640:2] for i in pair]
    lean, metal = None, np.argwhere(v[100:900:50] > np.percentile(v[100:900:50], 99.5) / 2)
    middle = metal[:, 1:].mean(0)
    first = list(pool.map(lambda i: see(i, None, tall), pair))

    def band(n, j):     # ninety rows of a radiograph looked for in the first scan's shadow
        g, a = sharp(seen[j], 8), sharp(first[j], 8)
        r = int(np.argmin(abs(rows - NODES[n])))
        lo, hi = max(0, r - 45), min(len(rows), r + 45)
        g, best = g[lo:hi, 22:-22] - g[lo:hi, 22:-22].mean(), []
        for dz in range(-100, 101):
            for dx in range(-20, 21):
                c = a[lo + 150 - dz:hi + 150 - dz, 22 - dx:len(cols) - 22 - dx]
                c = c - c.mean()
                best.append(((c * g).sum() / np.sqrt((c * c).sum() * (g * g).sum()), 2 * dz, 2 * dx))
        return max(best)

    found = np.array([list(pool.map(lambda n: band(n, j), range(k9))) for j in (0, 1)])
    good = found[:, :, 0].min(0) >= 0.5
    print("angles %s, %d of %d heights found" % (np.degrees(d["turn"][pair]).round(1), good.sum(), k9), flush=True)
    print("  along", found[:, :, 1].astype(int).tolist(), "match", found[:, :, 0].min(0).round(2).tolist())
    if good.mean() < 0.75:
        sys.exit("The first scan was not found again at enough heights, so there is no stretch.")
    xy = np.linalg.solve([[np.cos(d["turn"][i]), np.sin(d["turn"][i])] for i in pair], found[:, :, 2])
    p = np.zeros((k9, KINDS))
    for k, q in enumerate((found[:, :, 1].mean(0), xy[1], xy[0])):
        p[:, k] = np.interp(NODES, NODES[good], q[good])
    p, steps, inner = p.ravel(), np.tile(STEP, k9), (slice(6, -6), slice(6, -6))
    for s in (8, 6, 5, 5, 5):
        lean = (middle, *np.gradient(p.reshape(k9, KINDS)[:, 1:3], NODES, axis=0).T)
        def slope(job):         # a node reaches only its neighbors, so every third is moved at once
            j, k, o = job
            e = np.zeros((k9, KINDS))
            e[o::3, k] = STEP[k]
            return (see(pair[j], p + e.ravel()) - see(pair[j], p - e.ravel())) / 2
        jobs = [(j, k, o) for j in (0, 1) for k in range(KINDS) for o in range(3)]
        now, slopes = list(pool.map(lambda i: see(i, p), pair)), dict(zip(jobs, pool.map(slope, jobs)))
        h, g, match = np.zeros((len(p),) * 2), np.zeros(len(p)), []
        for j in (0, 1):
            a, b = sharp(now[j], s)[inner], sharp(seen[j], s)[inner]
            gain = (a * b).sum() / (a * a).sum()
            r = b - gain * a
            weight = 1 / (1 + (r / (2.96 * np.median(abs(r)))) ** 2)
            match.append((a * b).sum() / np.sqrt((a * a).sum() * (b * b).sum()))
            near = [(abs(rows[6:-6] - z) < 1.02 * (NODES[1] - NODES[0]))[:, None] for z in NODES]
            lines = np.array([(gain * sharp(slopes[j, k, n % 3], s)[inner] * near[n]).ravel() for n in range(k9) for k in range(KINDS)])
            h += (lines * weight.ravel()) @ lines.T
            g += (lines * weight.ravel()) @ r.ravel()
        bend = np.diff(np.eye(k9), 2, axis=0)
        size = np.trace(h) / len(h) * 0.002
        held = np.kron(bend.T @ bend, np.diag(HELD)) * size
        dx = np.clip(np.linalg.solve(h + held + 1e-6 * size * np.eye(len(h)), g - held @ (p / steps)), -8, 8)
        p = p + dx * steps
        print("match %.3f %.3f, largest step %.2f, %.0f s" % (*match, abs(dx).max(), time.time() - begun), flush=True)
    p = p.reshape(k9, KINDS)
    # p says how far the material now at a height has come; the stretch is over the first length
    was = NODES - p[:, 0]
    for z, q in zip(NODES, p):
        print("height %4.0f  along %7.2f  y %6.2f  x %6.2f voxels" % (z, *q[:3]))
    # over one piece of the bar, whatever the pair: it stretched twice as much at one end
    piece = np.linspace(115, 885, 15)
    print("stretch %.3f %% between heights 115 and 885 of the first scan" % (100 * np.polyfit(piece, np.interp(piece, was, p[:, 0]), 1)[0]))


if __name__ == "__main__":
    if len(sys.argv) != 4 + (sys.argv[1:2] in (["known"], ["prepare"])) or sys.argv[1] not in ("prepare", "measure", "nothing", "known"):
        sys.exit(__doc__)
    if sys.argv[1] == "known":
        strain, on = sys.argv[4].split(",")
        known(pathlib.Path(sys.argv[2]), pathlib.Path(sys.argv[3]), float(strain), int(on))
        sys.exit()
    if sys.argv[1] == "prepare":
        work = pathlib.Path(sys.argv[3])
        work.mkdir(parents=True, exist_ok=True)
        prepare(pathlib.Path(sys.argv[2]), work, int(sys.argv[4]))
    else:
        measure(pathlib.Path(sys.argv[2]), [int(k) for k in sys.argv[3].split(",")], int(sys.argv[1] == "nothing"))
