    .section .rodata
    .globl clip_mp3, clip_mp3_end, clip_flac, clip_flac_end
    .balign 4
clip_mp3:   .incbin MP3FILE
clip_mp3_end:
    .balign 4
clip_flac:  .incbin FLACFILE
clip_flac_end:
    .balign 4
