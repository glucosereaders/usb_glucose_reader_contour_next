# usb_glucose_reader_contour_next

Application to read glucose measurements from Ascensia Contour Next glucose meter for Windows 10/11 and Linux using USB

## Build

Use CMake 3.22 or newer and a C++20 compiler. The build downloads hidapi and argh using Git.

```powershell
cmake -S . -B build
cmake --build build
```


Run the executable with `--help` for the available options. Hardware compatibility depends on the meter's USB interface and has not been verified for all models.


