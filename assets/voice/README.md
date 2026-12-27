# Custom Voice Banks

`include/voice_bank.h` stores 53 offline voice clips compressed as `16 kHz` mono 4-bit IMA-ADPCM (~8 KB/s, `~242 KB` total flash). That lets any Charm speak run summaries on the chairlift immediately without phone headphones or internet.

## Rebuild with a different voice or language

On macOS with `ffmpeg` installed:

```bash
# Default English coach (Samantha)
python tools/generate_voice_bank.py

# Alternate voice or speed
python tools/generate_voice_bank.py --voice Daniel --rate 185

# Custom or localized phrase list (must keep the same enum IDs in order)
python tools/generate_voice_bank.py --voice Thomas --phrases my_fr_phrases.json
```

Keep `V_0..V_90`, `V_HUNDRED`, `V_POINT`, and action/cue IDs aligned with `src/audio_coach.h`.
