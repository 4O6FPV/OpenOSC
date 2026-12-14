# Contributing to OpenOSC

Thank you for your interest in OpenOSC. Bug reports, hardware test results, documentation fixes and
code are all welcome.

This project follows the [Code of Conduct](CODE_OF_CONDUCT.md). By taking part, you agree to it.

## Where to go

| You want to | Use |
| --- | --- |
| Ask a question or get help with installation | [Discussions](https://github.com/bve/OpenOSC/discussions) |
| Report a bug | [New issue → Bug report](https://github.com/bve/OpenOSC/issues/new/choose) |
| Suggest a feature | [New issue → Feature request](https://github.com/bve/OpenOSC/issues/new/choose) |
| Report a security problem | Privately, as described in the [Security policy](SECURITY.md) |

Before opening an issue, search the existing issues and discussions.

## Reporting bugs

A good bug report lets someone else see the same problem. Please include:

- the device model (ZT703S or ZT706S);
- the firmware version from **Settings → About**, or the release you installed;
- the performance profile (200/100, 280/140 or 360/90);
- what you did, what you expected and what happened instead;
- a screenshot if the problem is visible on screen (PNG screenshots are saved on the device in
  `/openosc/SCREENSHOTS/`);
- for USB problems: the operating system, the PC software and whether a USB hub is used.

Do not attach your factory block backup (`FACTORY_BOOT_08000000.bin`). It contains your unit's own
calibration and is not needed for bug reports.

## Testing on ZT706S

The ZT706S build runs on users' devices, but the maintainer does not own one and many features are
untested on that model. If you own a ZT706S, test reports are especially valuable. You can back up
the factory block first (optional, see the [README](README.md#optional-back-up-the-factory-block))
and open an issue with your results, even if everything works.

## Building

Install [PlatformIO](https://platformio.org/), then run:

```sh
pio run
```

This builds Recovery and the firmware for both devices. See [Building](README.md#building) for the
output files. To build one device only, run `pio run -e recovery -e firmware` (ZT703S).

The board definitions live in `config/boards/*.json`. After changing one, regenerate the derived
files:

```sh
python3 scripts/generate_board_config.py
```

The build stops with an error if the generated files are out of date.

## Running tests

Host unit tests for hardware-independent code (protocol decoders, DMM packets and ranges) live in
`test/`, one folder per suite. They use [Unity](https://github.com/ThrowTheSwitch/Unity) and run
on your computer, without a device:

```sh
pio test -e native
```

A host C++ compiler (GCC or Clang) is needed. `pio run` does not build the tests. To add a suite,
create `test/test_<name>/`, and add the sources it needs to `build_src_filter` in `[env:native]`
in `platformio.ini`.

## Pull requests

1. Find or [open an issue](https://github.com/bve/OpenOSC/issues/new/choose) for the change, even
   for a small fix. Reference it in the pull request description as described below.
2. Keep each pull request focused on one change.
3. Make sure `pio run` builds all four environments without new warnings.
4. Test on hardware when the change affects the device behaviour, and say which model you used.
   If you could not test, say so.
5. Follow the style of the surrounding code: C++17, no exceptions, no RTTI and no heap
   allocation outside LVGL.
6. Do not modify the code in `vendor/`, except to update a third-party component as a whole.
7. Do not add code that writes to the factory block (`0x08000000`–`0x0801FFFF`).

### Required issue reference

Every new pull request targeting `main` needs a reference to an existing issue in
`bve/OpenOSC`. Under **Related issue**, replace the template comment with one of these lines,
using the actual issue number.

- `Fixes #123` closes the issue when the pull request is merged.
- `Refs #123` keeps the issue open, for example when the change addresses only part of it.

The required **Linked issue (verified)** check runs again when you edit the description.
Another pull request, an issue in a different repository or an example left in a comment
or code block does not count. Reviewers check that the change addresses the referenced issue.
Pull requests opened before this rule took effect (up to and including #585) are exempt.

## Contribution Licensing

OpenOSC is licensed under the [GNU General Public License v3.0](LICENSE) (GPL-3.0).

By submitting a new contribution to this project, you agree to license the original material
in your contribution under the [MIT License](https://opensource.org/license/mit).
This permits its use in both open-source and proprietary software, subject to the terms of the
MIT License.

Check the MIT contribution agreement in the pull request description. GitHub requires this check
before merging into `main`. Editing the description runs the check again.

You retain copyright ownership of your contribution and confirm that you have the necessary
rights to grant this license. Third-party material must be identified and must not be
relicensed without the necessary permissions.

The public OpenOSC project will continue to be distributed under GPL-3.0. These terms apply to
new contributions and do not retroactively change the licensing of previously submitted contributions.
