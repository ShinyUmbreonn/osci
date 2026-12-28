standalone and vst3 for linux, windows and mac. windows and mac are experimental, only the linux version is properly tested, so if something breaks dm `.shiny.umbreon.` on discord

**new in 0.5**

linux build, and also builds for mac and win

**linux** (x86_64, and aarch64 for arm)
- standalone: download the `.AppImage`, make it executable (`chmod +x`) and run it. needs pipewire and a system from about 2023 or newer
- vst3: unzip `osci-vst3-linux` and put `osci.vst3` in `~/.vst3`. needs cairo and libepoxy, which most desktops already have, and zenity or kdialog to pick files
- vst(i): unzip `osci-vsti-linux` and put `oscivsti.vst3` in `~/.vst3`. needs cairo, libepoxy and fontconfig
- the aarch64 builds are new and nobody has used them on a real arm pc yet

**windows** (10 or 11, 64 bit)
- standalone: unzip and run `osci.exe`. windows might say it doesnt know the app: more info > run anyway
- vst3: put the `osci.vst3` folder in `C:\Program Files\Common Files\VST3`
- vst(i): unzip `osci-vsti-windows` and put the `oscivsti.vst3` folder in the same place

**mac** (11 or newer, intel and apple silicon)
- its not signed, so macos will block it at first. unzip it, then run this in terminal in that folder: `xattr -cr osci`
- standalone: `osci.app`
- vst3: put `osci.vst3` in `~/Library/Audio/Plug-Ins/VST3`
- vst(i): unzip `osci-vsti-macos`, run `xattr -cr osci-vsti` there, and put `oscivsti.vst3` in the same folder
- macs cant listen to whats playing on their own, that needs [blackhole](https://github.com/ExistentialAudio/BlackHole). opening files, the mic and the vst3 work without it

typing song names only works in the standalone, the vst3 shows whatever text you typed there

recording video needs `ffmpeg` installed on all of them
