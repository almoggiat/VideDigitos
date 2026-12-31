# buildroot

| Path | Contents |
|---|---|
| `embproj.patch` | All our changes to Buildroot |
| `package/embproj/` | The package the patch adds, for reading without applying it |
| `make_patch.sh` | The script that made the patch |

## What the patch is based on

- Buildroot package: `rpi-buildroot-2026.08`, as received in the course
- Received from: `rpi-buildroot-2026.08.tar.gz`, provided in the course
- Configuration: `trn_raspberrypi5_defconfig`

## What the patch changes

- Adds the package `embproj`, which downloads this repository at a fixed tag,
  builds it and installs `/usr/bin/embproj`.
- The package also installs `/etc/init.d/S99embproj`, which starts the program
  at boot.
- Adds the package to the menu, in `package/Config.in`.
- In `configs/trn_raspberrypi5_defconfig`, enables the package and sets the
  root filesystem to 256M, to make room for OpenCV.

The patch leaves out `wpa_supplicant.conf`, because it can hold a Wi-Fi
password. For Wi-Fi, fill in your own file in
`board/raspberrypi5/logtel-overlay/etc/`.

## Using it

In an unchanged copy of the Buildroot package above:

    patch -p1 < /path/to/VideDigitos/buildroot/embproj.patch
    make trn_raspberrypi5_defconfig
    make

The result is `output/images/sdcard.img`.
