    .section .rodata.riser_blob, "a"
    .balign 4
    .global riser_blob_start
    .global riser_blob_end
riser_blob_start:
    .incbin RISER_BIN_PATH
riser_blob_end:
