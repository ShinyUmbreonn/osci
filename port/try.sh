#!/bin/sh
# Uses the application like a person would, in a real window: try.sh OSCI NAME VIDEOS MUSIC
# Leaves pictures named shot-NAME-*.png. Fails if a drawing or, with ffmpeg, a video is missing.
set -e
osci=$1 n=$2 videos=$3 music=$4
"$osci" --source test --pattern 1 --size 1000x660 --script "wait 3
  ; click 970 618; type バッドアップル Bad Apple; key Return; shot shot-$n-text.png
  ; click 970 618; click 982 74; click 982 74; click 982 74; click 982 96; click 900 118; type ffaa33; key Return; click 982 141; shot shot-$n-style.png; click 900 74; shot shot-$n-fonts.png; key Escape; key Return
  ; key r; wait 4; key r; wait 6; shot shot-$n-rec.png
  ; click 982 54; click 980 73; click 900 107; type 402010; shot shot-$n-theme.png; key Return; click 982 174; shot shot-$n-vector.png; click 777 54
  ; click 790 143; drag 200 200 400 400; drag 400 200 200 400; click 820 167; type ねこ cat; shot shot-$n-name.png; key Return; wait 1
  ; click 930 167; shot shot-$n-load.png; click 800 190
  ; key 7; wait 1; drag 300 300 300 180; wait 1; shot shot-$n-pong.png
  ; click 970 618; click 909 235; type Bad Apple; shot shot-$n-latin.png; key Return; right 739 257; type 0.1; shot shot-$n-value.png; key Return; quit" &
pid=$!
i=0
while kill -0 $pid 2>/dev/null; do
  i=$((i + 1))  # software rendering can be as slow as one frame a second
  [ $i -gt 420 ] && { kill -9 $pid; echo "FAIL  it hangs"; exit 1; }
  sleep 1
done
wait $pid && echo "ok    ends by itself, after $i s" || { echo "FAIL  ended badly"; exit 1; }
ls -la "$music" "$videos" || true
[ -n "$(find "$music" -name '*cat.wav' -size +1000k)" ] && echo "ok    saves a named drawing" || { echo "FAIL  no drawing"; exit 1; }
if command -v ffprobe > /dev/null; then
  f=$(find "$videos" -name 'osci-*.mp4' | head -1)
  [ -n "$f" ] && ffprobe -v error -show_entries stream=codec_name,width,height,duration -of csv=p=0 "$f" && echo "ok    records" || { echo "FAIL  no video"; exit 1; }
else echo "      no ffmpeg here, recording not tried"; fi
# The playback strip. There may be no sound device; only Windows plays files without one.
"$osci" --fresh --size 1000x660 --script "wait 4; click 380 645; wait 1; shot shot-$n-strip.png; quit" "$(find "$music" -name '*cat.wav' | head -1)" 2> strip.log &
pid=$!
i=0
while kill -0 $pid 2>/dev/null && [ $i -lt 90 ]; do i=$((i + 1)); sleep 1; done
kill -9 $pid 2>/dev/null && echo "      the strip's picture took too long" || true
cat strip.log
if [ "$n" = windows ]; then
  grep -q "cannot open" strip.log && { echo "FAIL  files don't play"; exit 1; }
  [ -e shot-$n-strip.png ] && echo "ok    plays files" || { echo "FAIL  no picture of the strip"; exit 1; }
fi
# A song that draws a model: a pyramid, with the same drawing as its song.
printf 'v -1 0 -1\nv 1 0 -1\nv 1 0 1\nv -1 0 1\nv 0 1.5 0\nf 1 2 3 4\nf 1 5 2\nf 2 5 3\nf 3 5 4\nf 4 5 1\n' > pyramid.obj
"$osci" --fresh --size 1000x660 --script "wait 5; shot shot-$n-model.png; quit" pyramid.obj "$(find "$music" -name '*cat.wav' | head -1)" 2> model.log &
pid=$!
i=0
while kill -0 $pid 2>/dev/null && [ $i -lt 90 ]; do i=$((i + 1)); sleep 1; done
kill -9 $pid 2>/dev/null && echo "      the model's picture took too long" || true
cat model.log
if [ "$n" = windows ]; then
  grep -q "pyramid" model.log && { echo "FAIL  doesn't load a model"; exit 1; }
  [ -e shot-$n-model.png ] && echo "ok    draws a model" || { echo "FAIL  no picture of the model"; exit 1; }
fi
# Quick render: a second of the drawing, filmed without playing it.
if command -v ffprobe > /dev/null; then
  ffmpeg -v error -y -i "$(find "$music" -name '*cat.wav' | head -1)" -t 1 quick.wav
  "$osci" --fresh --render quick.wav > render.log 2>&1 &
  pid=$!
  i=0
  while kill -0 $pid 2>/dev/null && [ $i -lt 300 ]; do i=$((i + 1)); sleep 1; done
  kill -9 $pid 2>/dev/null && echo "      rendering took too long" || true
  tail -3 render.log
  frames=$(ffprobe -v error -count_frames -select_streams v -show_entries stream=nb_read_frames -of csv=p=0 "$videos/quick.mp4" | tr -dc 0-9)
  sound=$(ffprobe -v error -select_streams a -show_entries stream=codec_name -of csv=p=0 "$videos/quick.mp4" | tr -dc a-z)
  [ "$frames" = 60 ] && [ "$sound" = aac ] && echo "ok    quick render, after $i s" || { echo "FAIL  quick render: ${frames:-no} frames, sound ${sound:-none}"; exit 1; }
fi
# The browser view: the page, and a picture from it.
"$osci" --fresh --web pc --pattern 1 --size 1000x660 --script "wait 60; quit" 2> web.log &
pid=$!
i=0
while [ $i -lt 40 ] && ! curl -s --max-time 2 http://localhost:5103/ 2>/dev/null | grep -q "<title>osci"; do i=$((i + 1)); sleep 1; done
curl -s --max-time 15 http://localhost:5103/live > live.bin 2>/dev/null || true
kill -9 $pid 2>/dev/null || true
cat web.log
[ "$(head -c 7 live.bin | tail -c 3 | od -An -tx1 | tr -d ' \n')" = ffd8ff ] && echo "ok    shows in a browser" || { echo "FAIL  no picture for browsers ($(wc -c < live.bin) bytes)"; exit 1; }
