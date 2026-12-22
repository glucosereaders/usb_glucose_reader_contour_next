# usb_glucose_reader_contour_next_windows

Application to read glucose measurements from Ascensia Contour Next glucose meter for Windows 10/11 using USB

## Build

Use CMake 3.22 or newer and a C++20 compiler. The build downloads libusb and argh using Git.

```powershell
cmake -S . -B build
cmake --build build
```

## Device access

The meter must be accessible through a libusb-compatible Windows driver. Replacing a device's driver can affect other applications; consult the libusb Windows documentation before changing it. The reader requires a HID interface with interrupt IN and OUT endpoints and an unnumbered report descriptor.

Run the executable with `--help` for the available options. Hardware compatibility depends on the meter's USB interface and has not been verified for all models.


