    .section .rodata.updater_blob, "a"
    .balign 4
    .global updater_blob_start
    .global updater_blob_end
updater_blob_start:
    .incbin UPDATER_BIN_PATH
updater_blob_end:
