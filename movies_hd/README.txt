Thousand Arms PC — External HD Cutscenes (movies_hd/)
=====================================================

Drop your 1080p / 4K AI-upscaled .mp4 / .mkv / .webm cutscenes here!
When the game plays a PS1 .STR cutscene, Thousand Arms PC automatically
checks this folder for a matching HD file:

  - English audio:  S00.mp4, S01.mp4, ..., S10.mp4, OP.mp4
  - Japanese undub: S00_jp.mp4, S01_jp.mp4, ..., S10_jp.mp4, OP_jp.mp4

Playback uses `ffplay.exe` (place `ffplay.exe` in this folder or in PATH).
If no matching HD file is found, the built-in OpenGL bicubic MDEC decoder
plays the original disc .STR movie automatically.
