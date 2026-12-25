# How volume_*.emd were made: make_volumes.py FOLDER TOMVIZ_PYTHON. The first by tomviz's own writer, the
# others laid out as tomviz/EmdFormat.cxx writes them, one trouble in each.
import importlib, sys, numpy as np, h5py
sys.path.insert(0, sys.argv[2])     # tomviz/python of a tomviz checkout
rf = importlib.import_module('tomviz.conebeam.reconstruct_file')
from types import SimpleNamespace
# tomviz's x, y, z are 4, 5, 6 long, and the value says where it is
value = lambda x, y, z: 100 * x + 10 * y + z
x, y, z = np.meshgrid(np.arange(4), np.arange(5), np.arange(6), indexing='ij')
V = value(x, y, z)
out = sys.argv[1] + '/'
rf.create_emd(out + 'volume_mm.emd', SimpleNamespace(shape=(4, 6, 5), voxel_size=(0.02, 0.02, 0.02)))
with h5py.File(out + 'volume_mm.emd', 'r+') as f: f['data/tomography/data'][...] = V.astype('f4')
def layout(name, data, steps, units, listed=False, angles=False, **extra):
    wrap = (lambda a: np.array([a], dtype=h5py.string_dtype())) if listed else (lambda a: a)
    with h5py.File(out + name, 'w') as f:
        g = f.create_group('data/tomography'); g.attrs['emd_group_type'] = np.uint32(1)
        g['data'] = data; g['data'].attrs['name'] = wrap('Density')
        for i, n in enumerate(data.shape):
            g[f'dim{i+1}'] = np.arange(n, dtype='f4') * np.float32(steps[i])
            g[f'dim{i+1}'].attrs['name'] = wrap('angles' if angles and i == 0 else 'xyz'[i])
            g[f'dim{i+1}'].attrs['units'] = wrap('[deg]' if angles and i == 0 else units)
        s = g.create_group('tomviz_scalars'); s['Density'] = h5py.SoftLink('/data/tomography/data')
        for k, v in extra.items(): s[k] = v
        if extra: g.attrs['active_scalar_name'] = list(extra)[0]
layout('volume_flat_um.emd', V.astype('u2'), (3, 3, 7.5), '[um]', listed=True)
layout('volume_no_units.emd', (V // 2).astype('u1'), (2, 2, 2), '[n_m]')
layout('volume_two_scalars.emd', np.zeros_like(V, 'i2'), (1, 1, 1), 'mm', Filtered=V.astype('f8'))
layout('volume_tilt_series.emd', V.astype('f4'), (1, 1, 1), 'mm', angles=True)
