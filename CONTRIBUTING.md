# Contributing to SurView DIC

SurView measures how a surface, or the inside of a specimen, moved and
stretched, from photographs or CT scans. You can help without writing any code.

## The most useful things

- **Photographs or scans it measured badly**, or could not open.
  [Open an issue](https://github.com/katalystnord/SurView/issues/new), say what
  you expected, and attach the report from the log. If you may share the images,
  two are often enough: the reference and the one that went wrong. Issues are
  public, and an image may become a test.
- **A comparison** with an extensometer, a strain gauge, another program or a
  known movement. One that agrees is worth as much as one that does not. Most
  of SurView has been checked on simulated and published images, and tests in
  real laboratories are what it needs most, above all ones that run for months.
- **Published images** with a known answer and a license that allows their use.
- **Something on screen that was hard to understand.** That is a defect too.

## Building it

SurView is built against a fixed commit of its engine, which it looks for
beside itself. On Ubuntu 26.04:

```bash
sudo apt install git ninja-build cmake g++ qt6-base-dev qt6-base-dev-tools \
  libgl1-mesa-dev libvtk9-dev libvtk9-qt-dev libopencv-dev libeigen3-dev \
  libnanoflann-dev libomp-dev xvfb mesa-vulkan-drivers
git clone https://github.com/katalystnord/SurView
. SurView/cmake/opencorr.pin
git clone https://github.com/katalystnord/OpenCorr
git -C OpenCorr checkout "$SURVIEW_OPENCORR_PIN"
cmake -S SurView -B SurView/build-ninja -G Ninja
cmake --build SurView/build-ninja
SurView/tools/run-tests.sh
```

`run-tests.sh` runs everything, the engine's tests included, on a display of its
own, so no window opens on your desktop.

## Changing the code

Once per clone:

```bash
git config core.hooksPath tools/git-hooks
```

The hook builds and tests each commit that touches the code.

1. **Say what you plan in an issue first** if it is more than a small fix. The
   [roadmap](ROADMAP.md) shows what is open and what was tried and left.
2. **Write a failing test first**, named for the case it is about.
3. **Then the code**, and the whole suite.
4. **Show that the test can fail.** Break the code on purpose, see the test turn
   red, and note it in the test file, along with anything it did not catch.
5. **Open a pull request** against `main`. GitHub builds and tests it.

What to keep to. [CLAUDE.md](CLAUDE.md) has the reasons:

- The images are never altered. What is worked out from them says how sure it is.
- A point that could not be measured is never shown or written as zero.
- What is measured stays apart from what is drawn: `src/core` has no windows.
- The engine is a project of its own. Changes to how a subset is matched go to
  [katalystnord/OpenCorr](https://github.com/katalystnord/OpenCorr), and small
  general fixes to [OpenCorr](https://github.com/vincentjzy/OpenCorr) itself.
- Changes to a file format start in its contract under [docs/specs](docs/specs/).
- Other programs are reached through files only.
- No library under the GPL, which rules out Qt Charts and FFTW. VTK draws the
  charts.
- Test images need a source, a license and a property checked by other means
  than SurView itself.
- American spelling, and no em-dashes or en-dashes: the hook refuses them.

SurView is written with the help of an AI, Claude, and its commits say so. You
may use such tools too. Say so in the commit, and send only what you have read,
understood and tested yourself.

## License

SurView is under the GNU LGPL, version 2.1 or later, and so is what you
contribute. You keep your copyright.
