experimental windows and mac builds, standalone and vst3. only the linux version is properly tested, so if something breaks dm `.shiny.umbreon.` on discord

**windows** (10 or 11, 64 bit)
- standalone: unzip and run `osci.exe`. windows might say it doesnt know the app: more info > run anyway
- vst3: put the `osci.vst3` folder in `C:\Program Files\Common Files\VST3`

**mac** (11 or newer, intel and apple silicon)
- its not signed, so macos will block it at first. unzip it, then run this in terminal in that folder: `xattr -cr osci`
- standalone: `osci.app`
- vst3: put `osci.vst3` in `~/Library/Audio/Plug-Ins/VST3`
- macs cant listen to whats playing on their own, that needs [blackhole](https://github.com/ExistentialAudio/BlackHole). opening files, the mic and the vst3 work without it

recording video needs `ffmpeg` installed on both

on linux: get the source and `make install` (and `make install-vst3` with steinbergs vst3 sdk)
