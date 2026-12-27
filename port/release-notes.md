standalone and vst3 for linux, windows and mac. windows and mac are experimental, only the linux version is properly tested, so if something breaks dm `.shiny.umbreon.` on discord

**new in 0.4**
- quick render: drop in a song, get a video
- copies: fill the screen with your picture or 3d model
- linking: one osci can copy what another is playing
- just the model: your 3d model as a sound
- glb models
- pausing keeps the lines clean
- fixed songs that draw being way too loud or harsh

**linux** (x86_64, and aarch64 for arm)
- standalone: download the `.AppImage`, make it executable (`chmod +x`) and run it. needs pipewire and a system from about 2023 or newer
- vst3: unzip `osci-vst3-linux` and put `osci.vst3` in `~/.vst3`. needs cairo and libepoxy, which most desktops already have
- the aarch64 builds are new and nobody has used them on a real arm pc yet

**windows** (10 or 11, 64 bit)
- standalone: unzip and run `osci.exe`. windows might say it doesnt know the app: more info > run anyway
- vst3: put the `osci.vst3` folder in `C:\Program Files\Common Files\VST3`

**mac** (11 or newer, intel and apple silicon)
- its not signed, so macos will block it at first. unzip it, then run this in terminal in that folder: `xattr -cr osci`
- standalone: `osci.app`
- vst3: put `osci.vst3` in `~/Library/Audio/Plug-Ins/VST3`
- macs cant listen to whats playing on their own, that needs [blackhole](https://github.com/ExistentialAudio/BlackHole). opening files, the mic and the vst3 work without it

typing (song names, drawing names, hex codes) only works in the standalone, the vst3 shows whatever text you typed there

recording video needs `ffmpeg` installed on all of them
