# DoubleShot GamePad Edition component notices

This is a modified distribution. Keep the upstream copyright notices, this modification notice, the matching sources and the component licenses when redistributing it. Toffee is GPL-3.0; renaming the edition does not remove those obligations.

| Component | License and source |
| --- | --- |
| DoubleShot Windows receiver | GPL-2.0-only. Source in `app`; original notices retained. |
| New pairing UI and shared host policies | MIT where marked in their source headers. |
| USB worker and Toffee protocol/encoder adaptations | GPL-3.0-only. Based on Gavin Walsh's [Toffee](https://github.com/Gavwalsh15/toffee_wiiu); sources in `backend`, `protocol` and `encoder`. |
| ESP32-C5 firmware | Toffee GPL-3.0, modified for DoubleShot's blue splash, accepted transport/accessories and saved country confirmation. Source in `firmware`; ESP-IDF patches included. |
| drc-x264 | GPL-2.0-or-later. [opencma/drc-x264](https://github.com/opencma/drc-x264), with Toffee's GamePad changes and the accepted packet-budget patch. Complete modified source in `encoder/third_party/drc-x264`. |
| SDL2 | zlib license; license text included. Dynamically linked Windows runtime with source headers in the source package. |
| ESP-IDF | Apache-2.0 and component licenses. Pinned revision and build instructions in `BUILD.md`; available component license texts included in `licenses/esp-idf`. |
| esptool 4.14.0 | GPL-2.0-or-later. Complete Python uploader source and license metadata in `uploader-source` and the release's Python site-packages. |
| CPython 3.12.14 and uploader dependencies | PSF and individual component licenses. Python's `LICENSE.txt` and distribution metadata/license files are included under `tools/python`. Version inventory in `tools/PYTHON-DEPENDENCIES.json`. |

The app, USB worker and encoder are separate executable programs. Each retains its own license. Their aggregation here does not replace those component licenses with one blanket license. Upstream firmware notices are preserved as historical attribution; this edition does not ship Toffee's Qt application, ViGEmBus installer or virtual display driver.

The unmodified Handheld PC release and its source remain separate. Protocol references include libdrc (Mema Hacking and contributors) and vanilla, as credited in the retained upstream notices. No Nintendo system software, SDK, ROMs, pairing keys or user data are part of this package. Nintendo trademarks belong to their owners; this project is not affiliated with Nintendo.

Changes in this edition include a native graphical pairing window, emulator Double Shot > Set up/Pair entry points, portable application discovery, a self-contained firmware installer, and the accepted private GamePad pipeline and emulator fixes. Physical amiibo read/write was confirmed by the user in CemuX and AzaharX. Physical Fit Meter IR remains unverified; see ACCESSORY-STATUS.md.
