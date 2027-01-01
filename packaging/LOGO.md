# The logo

A block of material whose top is the strain field: cool at the edges, hot at the peak. Chosen by David, 2027-01-01.

Flat faces with open gaps between them: no gradients, shadows, outlines or tile behind. It is the same on light
and dark ground. MatterSense's and GridForge's logos belong to the same family, and MatterSense's blues are these.

| Color | Value |
|---|---|
| Blue, side faces | `#2374b5` |
| Blue, top and lit faces | `#3fa0dc` |
| Teal | `#25a598` |
| Green | `#5fb55c` |
| Light green | `#9fc63d` |
| Yellow | `#f9b748` |
| Orange | `#e46b3f` |
| Red | `#c94149` |

The fields on top take their color from this row by their height, so some lie between two of them.

To change it, edit `tools/make-logo.py`, then:

```bash
tools/make-logo.py                              # packaging/surview.svg, the original of all the others
tools/make-icon.sh                              # the window, Windows, the Mac and its disk image
cp packaging/surview.svg docs/assets/           # the web pages
python3 tools/manual/build.py                   # the manual's pages
```
