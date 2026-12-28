osci, the worst best oscilloscope, with like 5 options and thats it. linux is the only one tested btw. theres wave over time, xy, and this dumb 3d thing. go listen to music or something. its free, so dont expect it to be good lmao

theres also [windows and mac builds](https://github.com/ShinyUmbreonn/osci/releases) (standalone and vst3 for both) but theyre experimental, so if theres any issues with them dm `.shiny.umbreon.` on discord

also its better to use the source on linux, but appimage is optional if youre kinda lazy (trust me, i am lazy too.)

this thing's under gplv3, cos i decided to.

kinda inspired by sosci? but i dont even own sosci so you can trust me when i say that everything is written either by claude or maybe small edits by me. theres no proprietary code in this.

anyway, enough yapping, go enjoy osci you nerds

<img width="1742" height="1438" alt="image" src="https://github.com/user-attachments/assets/1cef5c0e-8d11-4193-9468-d5c957c3af58" />

yes theres a draw feature. its sick honestly

theres also osci vst(i), in the `vsti` folder. its osci but as an instrument, and you pick what makes the sound:

- **organ**: a pipe organ with 138 stops, from a 64' you mostly feel to a 1' only dogs like. click a stop to pull it, drag it to make it louder or softer. theres wind, a tremulant and a church too
- **noise drum**: the noise channel of a NES. 16 pitches, 16 volume steps, long or metallic, and it can play a whole drum kit
- **vital**: basically a fancy panel for [vital](https://vital.audio), with its knobs and graphs as little oscilloscopes

only the vital one NEEDS vital, and it has to be the clap version (`Vital.clap`), the vst alone wont do. on linux put it in `~/.clap` or `/usr/lib/clap`, on windows in `C:\Program Files\Common Files\CLAP`, on mac in `~/Library/Audio/Plug-Ins/CLAP`. also its not made by the vital people, dont bug them about it

its on the [releases page](https://github.com/ShinyUmbreonn/osci/releases) for linux, windows and mac. windows and mac are experimental here too

to build it yourself on linux you need steinberg's [vst3sdk](https://github.com/steinbergmedia/vst3sdk) (clone it with `--recursive`), nlohmann-json, libepoxy, cairo, freetype, fontconfig and libx11, then

```
make -C vsti install VST3_SDK=/path/to/vst3sdk
```

and it ends up in `~/.vst3`
