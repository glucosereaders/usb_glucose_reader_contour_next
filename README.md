# usb_glucose_reader_contour_next

Application to read glucose measurements from Ascensia Contour Next glucose meter for Windows 10/11 and Linux using USB

Dependencies: hidapi (https://github.com/libusb/hidapi), argh (https://github.com/adishavit/argh)

## Build

Use CMake 3.22 or newer and a C++20 compiler. The build downloads hidapi and argh using Git and links them statically.

```powershell
cmake -S . -B build
cmake --build build
```


Run the executable with `--help` for the available options. Hardware compatibility depends on the meter's USB interface and has not been verified for all models.


