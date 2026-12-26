# How scan_files/ was made: make_scan_files.py FOLDER, with pydicom, nibabel and pynrrd, so
# that our reader is held against other people's writers. x, y, z are 4, 5, 6 long, and the
# value says where it is.
import pathlib, sys
import nibabel, nrrd, numpy as np, pydicom
from pydicom.dataset import FileDataset, FileMetaDataset
from pydicom.uid import CTImageStorage, ExplicitVRLittleEndian, ImplicitVRLittleEndian, RLELossless

out = pathlib.Path(sys.argv[1]); out.mkdir(parents=True, exist_ok=True)
x, y, z = np.meshgrid(np.arange(4), np.arange(5), np.arange(6), indexing='ij')
V = 100 * x + 10 * y + z

nrrd.write(str(out / 'turned_um.nrrd'), V.astype('i2') - 300, {
    'space dimension': 3, 'space units': ['um', 'um', 'um'], 'encoding': 'gzip',
    # x is turned about z: its length is 3, and no number in it is
    'space directions': np.array([[1.8, 2.4, 0], [-2.4, 1.8, 0], [0, 0, 7.5]])})
nrrd.write(str(out / 'detached.nhdr'), V.astype('>u2'), {
    'encoding': 'raw', 'endian': 'big', 'spacings': [2.0, 2.0, 5.0]}, detached_header=True)

def nifti(name, data, zooms, unit, slope=None, dtype=None, order='<'):
    header = nibabel.Nifti1Header(endianness=order)
    header.set_data_dtype(np.dtype(dtype).newbyteorder(order))
    image = nibabel.Nifti1Image(data, np.diag([*zooms[:3], 1.0]), header)
    image.header.set_zooms(zooms[:data.ndim]); image.header.set_xyzt_units(xyz=unit)
    if slope: image.header.set_slope_inter(*slope)
    nibabel.save(image, str(out / name))
# nibabel writes the values as given when the scale is
nifti('scaled.nii.gz', V, (0.02, 0.02, 0.05), 'mm', (2, -1000), 'i2')
nifti('big_endian.nii', V.astype('f4'), (1, 1, 1), 'unknown', dtype='f4', order='>')
nifti('moving.nii', np.stack([V, V], -1).astype('i2'), (1, 1, 1, 1), 'mm', dtype='i2')

def dicom(folder, names, series, syntax=ExplicitVRLittleEndian, slope=lambda k: 1, place=lambda k: 0.05 * k,
          numbers=lambda k: k + 1, bits=16, signed=1, stored=lambda s: s):
    (out / folder).mkdir(exist_ok=True)
    for k, name in enumerate(names):
        meta = FileMetaDataset()
        meta.MediaStorageSOPClassUID = CTImageStorage
        meta.MediaStorageSOPInstanceUID = f'1.2.3.{series}.{k + 1}'
        meta.TransferSyntaxUID = ExplicitVRLittleEndian if syntax == RLELossless else syntax
        d = FileDataset(None, {}, file_meta=meta, preamble=b'\0' * 128)
        d.SOPClassUID, d.SOPInstanceUID = CTImageStorage, meta.MediaStorageSOPInstanceUID
        d.SeriesInstanceUID = f'1.2.3.{series}'
        d.InstanceNumber = numbers(k)
        # a sequence before the pixels that does not say how long it is, with a Rows of its own
        # that is not the picture's
        inner = pydicom.Dataset(); inner.Rows = 99
        d.RequestAttributesSequence = [inner]
        d['RequestAttributesSequence'].is_undefined_length = inner.is_undefined_length_sequence_item = True
        d.Rows, d.Columns, d.SamplesPerPixel, d.PhotometricInterpretation = 5, 4, 1, 'MONOCHROME2'
        d.BitsAllocated, d.BitsStored, d.HighBit, d.PixelRepresentation = 16, bits, bits - 1, signed
        d.PixelSpacing = [0.03, 0.02]                    # between rows, then between columns
        d.ImageOrientationPatient = [1, 0, 0, 0, 1, 0]
        d.ImagePositionPatient = [-7, 3, 12 + place(k)]
        d.RescaleSlope, d.RescaleIntercept = slope(k), -1024
        values = np.ascontiguousarray(V[:, :, k].T)
        d.PixelData = stored(values).astype('<u2').tobytes()
        if syntax == RLELossless:
            d.compress(RLELossless, encoding_plugin='pydicom')
        d.save_as(out / folder / name, enforce_file_format=True)

# neither the names nor the numbers follow the slices' places, as those a scanner gives often do not
dicom('slices', ['IM6', 'IM2', 'IM5', 'IM1', 'IM4', 'IM3'], 1, numbers=lambda k: 6 - k)
# twelve bits, and something else in the four above them
dicom('twelve_bits', [f'b{k}.dcm' for k in range(6)], 2, ImplicitVRLittleEndian, bits=12,
      stored=lambda s: ((s - 200) & 0xfff) | 0x5000)
dicom('each_its_scale', [f'c{k}.dcm' for k in range(6)], 3, slope=lambda k: 1 + k)
dicom('packed', ['p0.dcm', 'p1.dcm'], 4, RLELossless)
