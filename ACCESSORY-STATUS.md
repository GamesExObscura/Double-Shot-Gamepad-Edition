# Accessory status

CemuX: the user confirmed microphone, camera (Tank! Tank! Tank!), rumble, motion, touch, digital amiibo, and physical amiibo scanning, resetting/erasing, registration and game-save write-back. AzaharX: the user confirmed physical scanning and write-back, microphone, rumble and motion. Its camera integration is included. melonDSX: the user confirmed microphone in Phantom Hourglass; existing rumble/motion and DSi camera paths are retained where supported. A new DSi physical-camera acceptance test was not performed for this release.

The physical writer acknowledges only after full tag read-back and cleanup. Both CemuX and AzaharX pause for several seconds during physical writes. Keep the figure still until completion; movement can corrupt data and require reset/re-registration.

Fit Meter IR: native Wii U transport/service integration and synthetic protocol checks are included. No physical Fit Meter was available, so optical/in-game operation is unverified. Physical 3DS Skylanders/Disney IR portals are not supported through GamePad IR; existing emulator portal functions are preserved.

Release versioning/build changes receive offline regression checks. Prior user hardware confirmations apply to the accepted functionality carried into this release; they are not a claim that the newly packaged release binaries received a fresh physical run.
