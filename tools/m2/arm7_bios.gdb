set confirm off
set pagination off
set remotetimeout 900
target remote 127.0.0.1:3334
break *0x00002F0C
continue
printf "\n=== ARM7 in BIOS at 0x00002F0C ===\n"
info registers r0 r1 r2 r3 r4 r5 r6 r12 sp lr pc cpsr
printf "\nwords at 0x037F8000:\n"
x/9xw 0x037F8000
printf "\n0x0380FFFC / 0x03FFFFFC / WRAMCNT:\n"
x/1xw 0x0380FFFC
x/1xw 0x03FFFFFC
x/1xb 0x04000247
printf "\nfirst 256 bytes of the 03000000 window:\n"
x/64xw 0x03000000
kill
quit
