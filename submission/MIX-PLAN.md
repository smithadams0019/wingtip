# Wingtip: narration mix plan

Input: `cut-silent.mp4`, 177.23 s (2:57.2), 1920x1080, 30 fps, H.264, no audio track.
Output: `wingtip-final.mp4`, under 178.0 s (2:58), the hackathon limit being 3:00.

Rules:
- The narration starts at 0 s, aligned to the first frame. Nothing is time-stretched.
- The video is never re-cut. Its tail may be extended by freezing the last frame (the scorecard)
  or trimmed, by at most 2 s, and the result must stay under 178.0 s.
- Loudness: EBU R128 loudnorm to -16 LUFS integrated, true peak -1.5 dBTP, LRA 11.
- Audio AAC 192 kbps, 44.1 kHz. Video stream copied when no tail change is needed.

## Case A: one take, `narration.mp3`

```bash
cd ./submission
V=cut-silent.mp4; A=narration.mp3; OUT=wingtip-final.mp4
VLEN=$(ffprobe -v error -show_entries format=duration -of csv=p=0 "$V")   # 177.23
ALEN=$(ffprobe -v error -show_entries format=duration -of csv=p=0 "$A")
# Target = the longer of the two, capped at VLEN+2 s and at 177.9 s; never below VLEN-2 s.
T=$(python3 -c "v,a=$VLEN,$ALEN; t=min(max(v,a+0.3),v+2,177.9); print(round(max(t,v-2),2))")
PAD=$(python3 -c "print(max(0,round($T-$VLEN,2)))")

# 1) measure loudness (first pass)
ffmpeg -hide_banner -i "$A" -af loudnorm=I=-16:TP=-1.5:LRA=11:print_format=json -f null - 2>&1 | tail -12
# copy input_i, input_tp, input_lra, input_thresh, target_offset into the second pass below

# 2) mix
ffmpeg -hide_banner -y -i "$V" -i "$A" \
  -filter_complex "[0:v]tpad=stop_mode=clone:stop_duration=${PAD}[v]; \
    [1:a]aresample=44100,loudnorm=I=-16:TP=-1.5:LRA=11:measured_I=<input_i>:measured_TP=<input_tp>:measured_LRA=<input_lra>:measured_thresh=<input_thresh>:offset=<target_offset>:linear=true,apad[a]" \
  -map "[v]" -map "[a]" -t "$T" \
  -c:v libx264 -preset slow -crf 18 -pix_fmt yuv420p -r 30 \
  -c:a aac -b:a 192k -ar 44100 -movflags +faststart "$OUT"

# 3) check
ffprobe -v error -show_entries format=duration -of csv=p=0 "$OUT"      # must print < 178.0
ffmpeg -hide_banner -i "$OUT" -af ebur128=peak=true -f null - 2>&1 | grep -A6 Summary   # I ~ -16 LUFS
```

If `PAD` is 0 the `tpad` step does nothing; `-t $T` then trims the tail (at most 2 s) when the
take is short, or ends exactly at the cut's length. If the take runs past 179.2 s (cut + 2 s),
do not mix: re-record the scene that ran long.

## Case B: one file per scene, `s00.mp3` ... `s09.mp3`

Each file starts on its first word and is placed at its scene's start. A scene file must end
before the next offset; if one runs over, re-record it rather than overlapping.

| File | Scene | Offset (s) | Must end by (s) |
|---|---|---|---|
| s00.mp3 | Cold open | 0.0 | 6.0 |
| s01.mp3 | The stakes | 6.0 | 17.1 |
| s02.mp3 | Title | 17.1 | 21.6 |
| s03.mp3 | Leg 1, power on | 21.6 | 42.2 |
| s04.mp3 | Leg 2, the DCA minute | 42.2 | 102.5 |
| s05.mp3 | Leg 3, break it | 102.5 | 119.9 |
| s06.mp3 | Leg 4, radio to alarm | 119.9 | 133.6 |
| s07.mp3 | Leg 5, who talks to whom | 133.6 | 150.2 |
| s08.mp3 | Leg 6, policy on and off | 150.2 | 170.2 |
| s09.mp3 | Scorecard | 170.2 | 177.2 |

Inside a scene file the reader keeps the cue gaps from the script (for example in s04, "Traffic"
lands about 16 s in, at 0:58.3 of the video). To place a single line exactly, split the scene
file at the pause and treat the cue time from `RECORDING-SCRIPT.md` as its offset.

```bash
cd ./submission
OFFS=(0.0 6.0 17.1 21.6 42.2 102.5 119.9 133.6 150.2 170.2)
IN=(); FC=""; MIX=""
for i in $(seq 0 9); do
  f=$(printf 's%02d.mp3' $i); ms=$(python3 -c "print(int(${OFFS[$i]}*1000))")
  IN+=(-i "$f")
  FC+="[$((i+1)):a]aresample=44100,adelay=${ms}:all=1[a$i];"
  MIX+="[a$i]"
done
# 1) build the narration bed
ffmpeg -hide_banner -y -f lavfi -t 0.1 -i anullsrc=r=44100:cl=stereo "${IN[@]}" \
  -filter_complex "${FC}${MIX}amix=inputs=10:normalize=0:dropout_transition=0[out]" \
  -map "[out]" -c:a pcm_s16le narration-bed.wav
# 2) then run Case A with A=narration-bed.wav
```

(Input 0 is a short silent placeholder, so the scene files are inputs 1 to 10.)

## Before upload

- Duration under 178.0 s; the scorecard frame is the last thing on screen.
- Integrated loudness -16 LUFS, plus or minus 1; no clipping.
- Spot-check five cues against the picture: 0:58.3 "Traffic", 1:08.7 "One chime", 1:30.7
  "Closest approach", 2:37.3 "Policy on", 2:50.2 scorecard. Each line must start on or after
  its picture, never before.
