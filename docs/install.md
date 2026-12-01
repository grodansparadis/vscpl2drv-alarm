# Install and build

## Packages

Packages for Debian, Ubuntu and Raspberry Pi OS (64 and 32 bit), macOS and Windows are on the [releases page](https://github.com/grodansparadis/vscpl2drv-alarm/releases).

```bash
sudo apt install ./vscpl2drv-alarm_26.12.0_amd64.deb
```

installs

| File | What |
| --- | --- |
| `/var/lib/vscp/drivers/level2/libvscpl2drv-alarm.so` | The driver |
| `/usr/share/vscpl2drv-alarm/vscpl2drv-alarm.json` | A sample configuration with every channel type |

## Build

The driver needs a C++17 compiler, CMake 3.16 or later, and the development files of **libcurl**, **OpenSSL** and **expat**. The VSCP sources and the header-only libraries (nlohmann/json, spdlog) are downloaded by CMake.

### Linux and Raspberry Pi

```bash
sudo apt install build-essential cmake pkg-config libcurl4-openssl-dev libssl-dev libexpat1-dev
git clone https://github.com/grodansparadis/vscpl2drv-alarm.git
cd vscpl2drv-alarm
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DVSCPL2DRV_ALARM_BUILD_TESTS=ON
cmake --build build
(cd build && ctest --output-on-failure)
sudo cmake --install build
```

### macOS

```bash
brew install cmake curl openssl@3 expat
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH="$(brew --prefix curl);$(brew --prefix openssl@3);$(brew --prefix expat)"
cmake --build build
```

### Windows

With [vcpkg](https://vcpkg.io):

```bat
vcpkg install curl openssl expat pthreads --triplet x64-windows
cmake -S . -B build -A x64 -DCMAKE_TOOLCHAIN_FILE=C:\vcpkg\scripts\buildsystems\vcpkg.cmake -DVCPKG_TARGET_TRIPLET=x64-windows
cmake --build build --config Release
```

The driver is `build\Release\libvscpl2drv-alarm.dll`. `cmake --install` puts the DLLs it needs next to it.

## Build options

| Option | Default | What |
| --- | --- | --- |
| `VSCPL2DRV_ALARM_BUILD_TESTS` | OFF | Build the tests (`ctest`). The channel tests use local mock servers and a fake GSM modem, no network |
| `FETCHCONTENT_SOURCE_DIR_VSCP_SOURCES` | | A local vscp checkout instead of the pinned download |
